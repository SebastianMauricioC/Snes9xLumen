/****************************************************************************
 * Snes9x Lumen
 *
 * gamemeta.cpp
 *
 * The libretro database keeps one small .dat per field (developer,
 * publisher, ...), each listing games by CRC. The five are merged into one
 * file, one game per line, sorted by CRC:
 *   CRC <tab> developer <tab> publisher <tab> year <tab> genre <tab> players
 ***************************************************************************/

#include <gccore.h>
#include <zlib.h>
#include <map>
#include <string>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

#include "snes9xrx.h"
#include "gamemeta.h"
#include "menu.h"
#include "networkop.h"
#include "gui/gui.h"
#include "utils/https.h"
#include "utils/gettext.h"

#define DB_HOST  "raw.githubusercontent.com"
#define DB_PATH  "/libretro/libretro-database/master/metadat/%s/Nintendo%%20-%%20Super%%20Nintendo%%20Entertainment%%20System.dat"
#define DB_MAX   (2 * 1024 * 1024)

static const char *fields[] = { "developer", "publisher", "releaseyear", "genre", "maxusers" };   // folder names
static const char *keys[]   = { "developer", "publisher", "releaseyear", "genre", "users" };       // key inside each .dat
#define NUM_FIELDS 5

u32 Meta_CRC32(const u8 *data, u32 size)
{
	return (u32)crc32(0, data, size);
}

static void CachePath(char *path, size_t size)
{
	snprintf(path, size, "%s%s/snes_meta2.tsv", pathPrefix[GCSettings.SaveMethod], APPFOLDER);
}

bool Meta_HaveCache()
{
	char path[MAXPATHLEN];
	CachePath(path, sizeof(path));
	struct stat st;
	return stat(path, &st) == 0 && st.st_size > 1024;
}

static void Field(char *dst, size_t size, const char *s)
{
	snprintf(dst, size, "%s", s);
	for(char *c = dst; *c; c++)
		if(*c == '\t' || *c == '\n' || *c == '\r')
			*c = ' ';
}

bool Meta_Lookup(u32 crc, GameMeta &out)
{
	memset(&out, 0, sizeof(out));
	char path[MAXPATHLEN];
	CachePath(path, sizeof(path));
	FILE *f = fopen(path, "rb");
	if(!f)
		return false;

	char want[9], line[320];
	snprintf(want, sizeof(want), "%08X", (unsigned)crc);
	bool found = false;
	while(!found && fgets(line, sizeof(line), f))
	{
		if(strncmp(line, want, 8) != 0 || line[8] != '\t')
			continue;
		char *cols[6] = { line, 0, 0, 0, 0, 0 };
		int n = 1;
		for(char *p = line; *p && n < 6; p++)
		{
			if(*p == '\t')
			{
				*p = 0;
				cols[n++] = p + 1;
			}
		}
		if(n < 6)
			continue;
		for(char *p = cols[5]; *p; p++)
			if(*p == '\n' || *p == '\r')
				*p = 0;
		snprintf(out.developer, sizeof(out.developer), "%s", cols[1]);
		snprintf(out.publisher, sizeof(out.publisher), "%s", cols[2]);
		out.year = atoi(cols[3]);
		snprintf(out.genre, sizeof(out.genre), "%s", cols[4]);
		out.players = atoi(cols[5]);
		found = true;
	}
	fclose(f);
	return found;
}

struct Entry
{
	std::string values[NUM_FIELDS];
};

// Reads the games of one .dat: "game ( ... key "value" ... rom ( crc XXXXXXXX ) )"
static void ParseDat(const char *text, int field, std::map<u32, Entry> &db)
{
	const char *key = keys[field];
	const char *p = text;
	while((p = strstr(p, "game (")) != NULL)
	{
		const char *end = strstr(p + 6, "game (");
		size_t len = end ? (size_t)(end - p) : strlen(p);
		std::string block(p, len);
		p += 6;

		size_t c = block.find("crc ");
		if(c == std::string::npos || c + 12 > block.size())
			continue;
		u32 crc = (u32)strtoul(block.substr(c + 4, 8).c_str(), NULL, 16);

		std::string k = std::string("\t") + key + " ";
		size_t v = block.find(k);
		if(v == std::string::npos)
			continue;
		v += k.size();
		std::string val;
		if(v < block.size() && block[v] == '"')
		{
			size_t q = block.find('"', v + 1);
			if(q == std::string::npos)
				continue;
			val = block.substr(v + 1, q - v - 1);
		}
		else
			val = block.substr(v, block.find_first_of("\r\n", v) - v);
		if(db[crc].values[field].empty())
			db[crc].values[field] = val;
	}
}

static const char *DownloadError(int r)
{
	if(r == HTTPS_ERR_TLS)
		return gettext("Secure connection failed. Check the console's date and time.");
	return gettext("Unable to download the game information.");
}

static int Progress(u32 received, u32 total, void *arg)
{
	int *step = (int *)arg;
	char msg[96];
	snprintf(msg, sizeof(msg), gettext("Downloading game information (%d/%d)..."), *step + 1, NUM_FIELDS);
	ShowProgress(msg, received, total ? total : 400 * 1024);
	return 0;
}

static bool MakeFolder(const char *path)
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

bool Meta_Download()
{
	if(!InitializeNetwork(false))
		return false;

	std::map<u32, Entry> db;
	for(int i = 0; i < NUM_FIELDS; i++)
	{
		char path[400];
		snprintf(path, sizeof(path), DB_PATH, fields[i]);
		u8 *body = NULL;
		u32 len = 0;
		int step = i;
		ShowProgress(gettext("Downloading game information..."), 0, 400 * 1024);
		int r = https_get(DB_HOST, path, &body, &len, DB_MAX, Progress, &step);
		if(r != 200 || !body)
		{
			CancelAction();
			ErrorPrompt(DownloadError(r));
			return false;
		}
		// the bytes are a C string for the parser
		u8 *text = (u8 *)malloc(len + 1);
		if(text)
		{
			memcpy(text, body, len);
			text[len] = 0;
			ParseDat((const char *)text, i, db);
			free(text);
		}
		https_free(body);
	}
	CancelAction();

	if(db.size() < 100)
	{
		ErrorPrompt(gettext("Unable to download the game information."));
		return false;
	}

	char file[MAXPATHLEN], folder[MAXPATHLEN];
	snprintf(folder, sizeof(folder), "%s%s", pathPrefix[GCSettings.SaveMethod], APPFOLDER);
	MakeFolder(folder);
	CachePath(file, sizeof(file));
	FILE *f = fopen(file, "wb");
	if(!f)
	{
		ErrorPrompt(gettext("Unable to save the game information."));
		return false;
	}
	for(std::map<u32, Entry>::iterator it = db.begin(); it != db.end(); ++it)
	{
		char dev[48], pub[48], genre[32];
		Field(dev, sizeof(dev), it->second.values[0].c_str());
		Field(pub, sizeof(pub), it->second.values[1].c_str());
		Field(genre, sizeof(genre), it->second.values[3].c_str());
		fprintf(f, "%08X\t%s\t%s\t%d\t%s\t%d\n", (unsigned)it->first, dev, pub,
			atoi(it->second.values[2].c_str()), genre, atoi(it->second.values[4].c_str()));
	}
	fclose(f);
	return true;
}
