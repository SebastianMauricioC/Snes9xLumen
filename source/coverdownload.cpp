/****************************************************************************
 * Snes9x Lumen
 *
 * coverdownload.cpp
 *
 * Preview images from the libretro thumbnails (the ones RetroArch uses),
 * https://github.com/libretro-thumbnails/Nintendo_-_Super_Nintendo_Entertainment_System
 * for the current preview type: Screenshots (Named_Snaps), Covers
 * (Named_Boxarts) or Artwork (Named_Titles, the title screens).
 *
 * - The list of images of a type comes from GitHub's API and is kept in
 *   Snes9xRX/libretro_<type>.txt, refreshed after a week.
 * - A ROM is matched by its name: exactly, then without [...] tags (hacks,
 *   translations), then by title, preferring its region.
 * - Images are saved as <folder of the type>/<game name>.png, where the
 *   menus look for them.
 ***************************************************************************/

#ifdef HW_RVL

#include <gccore.h>
#include <string>
#include <vector>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "snes9xrx.h"
#include "coverdownload.h"
#include "filebrowser.h"
#include "menu.h"
#include "networkop.h"
#include "mem2.h"
#include "gui/gui.h"
#include "utils/https.h"
#include "utils/gettext.h"
#include "fileop.h"
#include <unistd.h>

#define API_HOST    "api.github.com"
#define RAW_HOST    "raw.githubusercontent.com"
#define REPO        "libretro-thumbnails/Nintendo_-_Super_Nintendo_Entertainment_System"
#define INDEX_DAYS  7
#define LIST_MAX    (16 * 1024 * 1024)
#define COVER_MAX   (4 * 1024 * 1024)

// by GCSettings.PreviewImage: 0 screenshots, 1 covers, 2 artwork
static const struct { const char *dir; const char *index; } kinds[3] = {
	{ "Named_Snaps",   "libretro_snaps.txt" },
	{ "Named_Boxarts", "libretro_boxarts.txt" },
	{ "Named_Titles",  "libretro_titles.txt" },
};
static int kind = 1;         // the type being downloaded
static int loadedKind = -1;  // the type of the list in memory

static std::vector<std::string> covers;   // image names, without ".png"
static std::vector<std::string> coversLower;

/****************************************************************************
 * Cover list
 ***************************************************************************/

static void IndexPath(char *path, size_t size)
{
	snprintf(path, size, "%s%s/%s", pathPrefix[GCSettings.SaveMethod], APPFOLDER, kinds[kind].index);
}

static std::string Lower(const std::string &s)
{
	std::string r(s);
	for(size_t i = 0; i < r.size(); i++)
		r[i] = tolower((unsigned char)r[i]);
	return r;
}

static void SetCovers(const std::vector<std::string> &list)
{
	covers = list;
	loadedKind = kind;
	coversLower.clear();
	for(size_t i = 0; i < covers.size(); i++)
		coversLower.push_back(Lower(covers[i]));
}

static bool LoadIndex(bool needFresh)
{
	char path[MAXPATHLEN];
	IndexPath(path, sizeof(path));
	struct stat st;
	if(stat(path, &st) != 0)
		return false;
	if(needFresh && time(NULL) - st.st_mtime > INDEX_DAYS * 86400)
		return false;

	FILE *f = fopen(path, "rb");
	if(!f)
		return false;
	std::vector<std::string> list;
	char line[MAXJOLIET + 8];
	while(fgets(line, sizeof(line), f))
	{
		size_t l = strlen(line);
		while(l && (line[l-1] == '\n' || line[l-1] == '\r'))
			line[--l] = 0;
		if(l)
			list.push_back(line);
	}
	fclose(f);
	if(list.size() < 100)
		return false;   // damaged
	SetCovers(list);
	return true;
}

static void SaveIndex()
{
	char path[MAXPATHLEN];
	IndexPath(path, sizeof(path));
	FILE *f = fopen(path, "wb");
	if(!f)
		return;
	for(size_t i = 0; i < covers.size(); i++)
		fprintf(f, "%s\n", covers[i].c_str());
	fclose(f);
}

// Appends the UTF-8 form of a code point.
static void PutUtf8(std::string &out, u32 c)
{
	if(c < 0x80) out += (char)c;
	else if(c < 0x800) { out += (char)(0xC0 | (c >> 6)); out += (char)(0x80 | (c & 0x3F)); }
	else if(c < 0x10000) { out += (char)(0xE0 | (c >> 12)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
	else { out += (char)(0xF0 | (c >> 18)); out += (char)(0x80 | ((c >> 12) & 0x3F)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
}

// Reads the JSON string starting at p (just after its opening quote).
static const char *JsonString(const char *p, std::string &out)
{
	out.clear();
	while(*p && *p != '"')
	{
		if(*p != '\\')
		{
			out += *p++;
			continue;
		}
		p++;
		switch(*p)
		{
			case 'n': out += '\n'; p++; break;
			case 't': out += '\t'; p++; break;
			case 'u':
			{
				u32 c = strtoul(std::string(p + 1, 4).c_str(), NULL, 16);
				p += 5;
				if(c >= 0xD800 && c < 0xDC00 && p[0] == '\\' && p[1] == 'u')
				{
					u32 lo = strtoul(std::string(p + 2, 4).c_str(), NULL, 16);
					c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
					p += 6;
				}
				PutUtf8(out, c);
				break;
			}
			default: if(*p) out += *p++; break;
		}
	}
	return *p ? p + 1 : p;
}

// The value of the next "key": "..." after p.
static const char *JsonValue(const char *p, const char *key, std::string &out)
{
	char pat[32];
	snprintf(pat, sizeof(pat), "\"%s\"", key);
	p = strstr(p, pat);
	if(!p)
		return NULL;
	p = strchr(p + strlen(pat), '"');
	if(!p)
		return NULL;
	return JsonString(p + 1, out);
}

static const char *HttpsError(int r, bool list = true)
{
	if(r == HTTPS_ERR_DNS || r == HTTPS_ERR_CONNECT)
		return "Unable to connect to the image server.";
	if(r == HTTPS_ERR_TLS)
	{
		// with BearSSL's error code, for reports
		static char msg[160];
		snprintf(msg, sizeof(msg), "%s (TLS %d %s)", gettext("Secure connection failed. Check the console's date and time."), https_last_tls_error(), https_last_io_error());
		return msg;
	}
	if(r == 403 || r == 429)
		return "The image list is not available right now. Try again later.";
	static char msg[160];   // with the HTTP status or error, for reports
	snprintf(msg, sizeof(msg), "%s (%d %s)", gettext(list ? "Unable to download the image list." : "Unable to download the image."), r, https_last_io_error());
	return msg;
}

static int ListProgress(u32 received, u32 total, void *arg)
{
	ShowProgress("Downloading the image list...", received, total ? total : 1024 * 1024);
	return 0;
}

// Gets the list of images of the type from GitHub: its folder's tree.
static bool FetchIndex()
{
	u8 *body;
	u32 len;
	ShowAction("Downloading the image list...");
	int r = https_get(API_HOST, "/repos/" REPO "/git/trees/master", &body, &len, LIST_MAX, NULL, NULL);
	if(r != 200)
	{
		CancelAction();
		ErrorPrompt(HttpsError(r));
		return false;
	}

	std::string sha;
	std::string key = std::string("\"") + kinds[kind].dir + "\"";
	const char *p = strstr((char *)body, key.c_str());
	if(p)
		JsonValue(p, "sha", sha);
	https_free(body);
	if(sha.empty())
	{
		CancelAction();
		ErrorPrompt(HttpsError(-100));   // no such folder in the answer
		return false;
	}

	std::string path = "/repos/" REPO "/git/trees/" + sha;
	r = https_get(API_HOST, path.c_str(), &body, &len, LIST_MAX, ListProgress, NULL);
	CancelAction();
	if(r != 200)
	{
		ErrorPrompt(HttpsError(r));
		return false;
	}

	std::vector<std::string> list;
	std::string name;
	p = (const char *)body;
	while((p = JsonValue(p, "path", name)) != NULL)
	{
		if(name.size() > 4 && Lower(name.substr(name.size() - 4)) == ".png")
			list.push_back(name.substr(0, name.size() - 4));
	}
	https_free(body);

	if(list.size() < 100)
	{
		ErrorPrompt(HttpsError(-101));   // too few images in the answer
		return false;
	}
	SetCovers(list);
	SaveIndex();
	return true;
}

static bool EnsureIndex(bool needFresh)
{
	if(!covers.empty() && loadedKind == kind && !needFresh)
		return true;
	if(LoadIndex(needFresh))
		return true;
	return FetchIndex();
}

/****************************************************************************
 * Matching
 ***************************************************************************/

// libretro file names replace these characters with '_'
static std::string Sanitize(const char *name)
{
	std::string s(name);
	for(size_t i = 0; i < s.size(); i++)
		if(strchr("&*/:`<>?\\|", s[i]))
			s[i] = '_';
	return s;
}

static std::string Trim(const std::string &s)
{
	size_t a = s.find_first_not_of(' ');
	size_t b = s.find_last_not_of(' ');
	return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// Removes the [...] groups: "Game (Japan) [En by X]" -> "Game (Japan)"
static std::string StripBrackets(const std::string &s)
{
	std::string r;
	int depth = 0;
	for(size_t i = 0; i < s.size(); i++)
	{
		if(s[i] == '[') depth++;
		else if(s[i] == ']') { if(depth) depth--; }
		else if(!depth) r += s[i];
	}
	// collapse double spaces left behind
	std::string c;
	for(size_t i = 0; i < r.size(); i++)
		if(!(r[i] == ' ' && !c.empty() && c[c.size() - 1] == ' '))
			c += r[i];
	return Trim(c);
}

// "Game - Sub (USA) (Rev 1)" -> title "game - sub", groups {"usa", "rev 1"}
static void SplitName(const std::string &lower, std::string &title, std::vector<std::string> &groups)
{
	size_t p = lower.find(" (");
	title = Trim(lower.substr(0, p));
	groups.clear();
	while(p != std::string::npos)
	{
		size_t a = lower.find('(', p);
		size_t b = lower.find(')', a);
		if(a == std::string::npos || b == std::string::npos)
			break;
		groups.push_back(lower.substr(a + 1, b - a - 1));
		p = b + 1;
	}
}

static std::string AlnumKey(const std::string &s)
{
	std::string r;
	for(size_t i = 0; i < s.size(); i++)
		if(isalnum((unsigned char)s[i]))
			r += s[i];
	return r;
}

static bool IsRegion(const std::string &g)
{
	static const char *regions[] = { "usa", "japan", "europe", "world", "germany", "france", "spain",
		"italy", "korea", "australia", "brazil", "asia", "canada", "china", "netherlands", "sweden", NULL };
	for(int i = 0; regions[i]; i++)
		if(g.find(regions[i]) != std::string::npos)
			return true;
	return false;
}

// Returns the index of the best image for a game, or -1.
static int MatchCover(const char *displayname)
{
	std::string name = Lower(Sanitize(displayname));
	for(size_t i = 0; i < coversLower.size(); i++)
		if(coversLower[i] == name)
			return i;

	std::string stripped = StripBrackets(name);
	for(size_t i = 0; i < coversLower.size(); i++)
		if(coversLower[i] == stripped)
			return i;

	std::string title, region;
	std::vector<std::string> groups;
	SplitName(stripped, title, groups);
	for(size_t g = 0; g < groups.size() && region.empty(); g++)
	{
		if(IsRegion(groups[g])) region = groups[g];
		// GoodTools codes: "Aladdin (U) [!]"
		else if(groups[g] == "u" || groups[g] == "ue" || groups[g] == "us") region = "usa";
		else if(groups[g] == "e") region = "europe";
		else if(groups[g] == "j") region = "japan";
		else if(groups[g] == "w") region = "world";
	}

	int best = -1, bestScore = -1000;
	std::string t;
	std::vector<std::string> gr;
	std::string titleKey = AlnumKey(title);
	// pass 0: same title; pass 1: same letters and digits ("Super Ghouls'n
	// Ghosts" and "Super Ghouls 'N Ghosts")
	for(int pass = 0; pass < 2 && best < 0; pass++)
	for(size_t i = 0; i < coversLower.size(); i++)
	{
		if(pass == 0 && coversLower[i].compare(0, title.size(), title) != 0)
			continue;   // quick reject
		SplitName(coversLower[i], t, gr);
		if(pass == 0 ? t != title : (titleKey.empty() || AlnumKey(t) != titleKey))
			continue;
		int score = 0;
		std::string r;
		for(size_t g = 0; g < gr.size(); g++)
		{
			if(r.empty() && IsRegion(gr[g])) { r = gr[g]; continue; }
			score -= 5;   // revisions, languages...
			if(gr[g].find("beta") != std::string::npos || gr[g].find("proto") != std::string::npos ||
			   gr[g].find("sample") != std::string::npos || gr[g].find("demo") != std::string::npos)
				score -= 30;
		}
		if(!region.empty() && r == region) score += 100;
		else if(r.find("usa") != std::string::npos || r.find("world") != std::string::npos) score += 50;
		else if(r.find("europe") != std::string::npos) score += 40;
		else if(r.find("japan") != std::string::npos) score += 30;
		if(score > bestScore) { bestScore = score; best = i; }
	}
	return best;
}

/****************************************************************************
 * Download
 ***************************************************************************/

static std::string UrlEncode(const std::string &s)
{
	static const char hex[] = "0123456789ABCDEF";
	std::string r;
	for(size_t i = 0; i < s.size(); i++)
	{
		unsigned char c = s[i];
		if(isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
			r += c;
		else { r += '%'; r += hex[c >> 4]; r += hex[c & 15]; }
	}
	return r;
}

static void CoverFolder(char *path, size_t size)
{
	const char *folder = kind == 0 ? GCSettings.ScreenshotsFolder : kind == 2 ? GCSettings.ArtworkFolder : GCSettings.CoverFolder;
	snprintf(path, size, "%s%s", pathPrefix[GCSettings.LoadMethod], folder);
}

// mkdir -p for the images folder
static bool MakeFolders(const char *path)
{
	char p[MAXPATHLEN];
	snprintf(p, sizeof(p), "%s", path);
	char *s = strstr(p, ":/");
	s = s ? s + 2 : p;
	while((s = strchr(s, '/')) != NULL)
	{
		*s = 0;
		mkdir(p, 0777);
		*s++ = '/';
	}
	mkdir(p, 0777);
	struct stat st;
	return stat(path, &st) == 0;
}

static bool HasCover(const char *folder, const char *displayname)
{
	char path[MAXPATHLEN];
	snprintf(path, sizeof(path), "%s/%s.png", folder, displayname);
	struct stat st;
	return stat(path, &st) == 0 && st.st_size > 0;
}

enum { COVER_SAVED, COVER_NOT_FOUND, COVER_FAILED };

// Downloads and saves one cover. *httpsError gets the error, if any.
static int DownloadCover(const char *folder, const char *displayname, int *httpsError)
{
	int idx = MatchCover(displayname);
	if(idx < 0)
		return COVER_NOT_FOUND;

	static const u8 sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
	std::string file = std::string(kinds[kind].dir) + "/" + covers[idx] + ".png";
	u8 *body = NULL;
	u32 len = 0;
	// Duplicate covers are symlinks in the repository: GitHub then serves the
	// name of the target file instead of an image. Follow up to two links.
	for(int hop = 0; hop < 3; hop++)
	{
		std::string path = "/" REPO "/master/";
		size_t slash = 0, next;
		while((next = file.find('/', slash)) != std::string::npos)
		{
			path += UrlEncode(file.substr(slash, next - slash)) + "/";
			slash = next + 1;
		}
		path += UrlEncode(file.substr(slash));

		int r = https_get(RAW_HOST, path.c_str(), &body, &len, COVER_MAX, NULL, NULL);
		if(r == 404)
			return COVER_NOT_FOUND;
		if(r != 200)
		{
			*httpsError = r;
			return COVER_FAILED;
		}
		if(len > 8 && memcmp(body, sig, 8) == 0)
			break;   // an image
		if(len > 255 || hop == 2)
			break;   // not a link either
		// the link's target, relative to the folder of the link
		std::string target((const char *)body, len);
		https_free(body);
		body = NULL;
		while(!target.empty() && (target[target.size() - 1] == '\n' || target[target.size() - 1] == '\r' || target[target.size() - 1] == ' '))
			target.erase(target.size() - 1);
		std::string dir = file.substr(0, file.rfind('/') + 1);
		while(target.compare(0, 3, "../") == 0)
		{
			target.erase(0, 3);
			size_t p = dir.rfind('/', dir.size() >= 2 ? dir.size() - 2 : 0);
			dir = (p == std::string::npos || dir.size() < 2) ? "" : dir.substr(0, p + 1);
		}
		file = dir + target;
	}
	if(!body)
		return COVER_NOT_FOUND;

	// a PNG the menus can show (they scale it down to 640x480)
	int result = COVER_NOT_FOUND;
	if(len > 24 && memcmp(body, sig, 8) == 0)
	{
		u32 w = (body[16] << 24) | (body[17] << 16) | (body[18] << 8) | body[19];
		u32 h = (body[20] << 24) | (body[21] << 16) | (body[22] << 8) | body[23];
		if(w > 0 && h > 0 && w <= 1024 && h <= 1024)
		{
			char file[MAXPATHLEN];
			snprintf(file, sizeof(file), "%s/%s.png", folder, displayname);
			FILE *f = fopen(file, "wb");
			result = COVER_FAILED;
			if(f)
			{
				if(fwrite(body, 1, len, f) == len)
					result = COVER_SAVED;
				fclose(f);
				if(result != COVER_SAVED)
					remove(file);
			}
		}
	}
	https_free(body);
	return result;
}

static bool StopRequested()
{
	for(int i = 0; i < 4; i++)
	{
		if(userInput[i].wpad && (userInput[i].wpad->btns_h & (WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B)))
			return true;
		if(userInput[i].pad.btns_h & PAD_BUTTON_B)
			return true;
	}
	return false;
}

static bool IsGame(int i)
{
	return !browserList[i].isdir && browserList[i].displayname[0];
}

struct DlTotals
{
	int saved, notFound, failed, error;
	bool stopped, abort;     // stopped: B pressed or connection gone; abort: nothing could start
	int kindsDone, kindsNothingToDo;
};

// One image type (kind) for the selected game or the whole folder. Counts go
// to t; no messages here (DownloadCovers shows one for all three).
static void DownloadKind(bool wholeFolder, int k, DlTotals &t)
{
	kind = k;
	char folder[MAXPATHLEN];
	CoverFolder(folder, sizeof(folder));

	// the games that need this image (names copied: the list can change)
	std::vector<std::string> games;
	if(wholeFolder)
	{
		for(int i = 0; i < browser.numEntries; i++)
			if(IsGame(i) && !HasCover(folder, browserList[i].displayname))
				games.push_back(browserList[i].displayname);
		if(games.empty())
		{
			t.kindsNothingToDo++;
			return;
		}
	}
	else
		games.push_back(browserList[browser.selIndex].displayname);

	if(!InitializeNetwork(false) || !EnsureIndex(wholeFolder))
	{
		t.abort = true;
		return;
	}
	if(!MakeFolders(folder))
	{
		t.abort = true;
		return;
	}
	t.kindsDone++;

	int failedInARow = 0;
	char msg[256];
	const int scale = 256 * 1024;   // ShowProgress ignores totals under 256 KB
	for(size_t n = 0; n < games.size(); n++)
	{
		if(wholeFolder)
		{
			if(StopRequested())
			{
				t.stopped = true;
				break;
			}
			// the progress window keeps its first text: no counter, the bar shows it
			snprintf(msg, sizeof(msg), "%s - B: %s", gettext("Downloading images..."), gettext("stop"));
			ShowProgress(msg, n * scale, games.size() * scale);
		}
		else
			ShowAction("Downloading image...");

		// a connection can fail now and then (Wi-Fi, a slow handshake): retry
		int r = COVER_FAILED;
		for(int attempt = 0; attempt < 3 && r == COVER_FAILED; attempt++)
		{
			if(attempt)
				usleep(500 * 1000);
			r = DownloadCover(folder, games[n].c_str(), &t.error);
		}

		if(r == COVER_SAVED) { t.saved++; failedInARow = 0; }
		else if(r == COVER_NOT_FOUND) { t.notFound++; failedInARow = 0; }
		else
		{
			t.failed++;
			if(++failedInARow >= 3)
			{
				t.stopped = true;   // the connection is gone: the next ones would fail too
				break;
			}
		}
	}
	CancelAction();
}

// Covers, screenshots and artwork together, for the selected game or the whole
// folder; one message at the end.
bool DownloadCovers(bool wholeFolder)
{
	// the folder is listed by a background thread: wait for all its entries
	WaitParseThread();

	if(browser.numEntries <= 0)
		return false;
	if(!wholeFolder && !IsGame(browser.selIndex))
		return false;

	if(wholeFolder)
	{
		int count = 0;
		for(int i = 0; i < browser.numEntries; i++)
			if(IsGame(i))
				count++;
		if(!count)
		{
			InfoPrompt("There are no games in this folder.");
			return false;
		}
	}

	DlTotals t;
	memset(&t, 0, sizeof(t));
	static const int order[3] = { 1, 0, 2 };   // covers, screenshots, artwork
	for(int i = 0; i < 3 && !t.stopped && !t.abort; i++)
		DownloadKind(wholeFolder, order[i], t);

	if(t.abort && !t.saved && !t.kindsDone)
		return false;   // the network or folder messages came from the failing step
	if(t.failed && !t.saved && !t.notFound)
		ErrorPrompt(HttpsError(t.error, false));
	else if(wholeFolder && t.kindsNothingToDo == 3)
		InfoPrompt("All games in this folder already have one.");
	else if(!wholeFolder)
	{
		if(!t.saved)
			InfoPrompt("Nothing found for this game.");
	}
	else
	{
		char msg[256];
		snprintf(msg, sizeof(msg), gettext("Downloaded: %d. Not found: %d."), t.saved, t.notFound);
		if(t.failed)
		{
			size_t l = strlen(msg);
			snprintf(msg + l, sizeof(msg) - l, " %s", gettext("Failed: %d."));
			char tmp[256];
			snprintf(tmp, sizeof(tmp), msg, t.failed);
			snprintf(msg, sizeof(msg), "%s (%d %s)", tmp, t.error, https_last_io_error());
		}
		if(t.stopped)
		{
			size_t l = strlen(msg);
			snprintf(msg + l, sizeof(msg) - l, " %s", gettext("Stopped."));
		}
		InfoPrompt(msg);
	}
	return t.saved > 0;
}

#endif
