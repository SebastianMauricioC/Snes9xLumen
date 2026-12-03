/****************************************************************************
 * Snes9x Lumen
 *
 * retroachievements.cpp
 *
 * RetroAchievements, softcore (see retroachievements.h).
 *
 * - rcheevos (rc_client) does the achievement logic; it asks us for memory
 *   reads and HTTP requests.
 * - SNES memory is exposed as RetroAchievements expects:
 *     0x000000-0x01FFFF  work RAM (128 KB)
 *     0x020000-0x09FFFF  cartridge RAM (SRAM / SA-1 BW-RAM)
 *     0x0A0000-0x0A07FF  SA-1 I-RAM
 * - Games are identified by the MD5 RetroAchievements computes of the ROM.
 * - Hardcore mode is not implemented: it needs the emulator to be approved
 *   and to disable save states, cheats and fast-forward.
 ***************************************************************************/

#ifdef HW_RVL

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>

#include "rc_client.h"
#include "rc_hash.h"
#include "rc_consoles.h"
#include "rc_error.h"

#include "snes9xrx.h"
#include "retroachievements.h"
#include "menu.h"
#include "networkop.h"
#include "preferences.h"
#include "filebrowser.h"
#include "video.h"
#include "gui/gui.h"
#include "utils/https.h"
#include "utils/gettext.h"
#include "snes9x/memmap.h"

#define RA_THREAD_STACK   (64 * 1024)
#define RA_THREAD_PRIO    45            // below the emulation (64): runs in its idle time
#define RA_MAX_RESPONSE   (4 * 1024 * 1024)
#define RA_LOGIN_TIMEOUT  45000         // ms

static rc_client_t *client = NULL;
static bool started = false;
static char gameHash[33] = "";
static char userAgent[96];

/****************************************************************************
 * Network: a worker thread does the requests, the main thread runs callbacks
 ***************************************************************************/

struct NetJob
{
	char *host, *path, *post, *ctype;
	char *saveTo;      // badge download: file to write (no callback)
	rc_client_server_callback_t cb;
	void *cbdata;
	u8 *body;          // from https_request (https_free), or NULL
	u32 len;
	int status;
	char err[64];      // message when the request itself failed
	NetJob *next;
};

static u8 workerStack[RA_THREAD_STACK] ATTRIBUTE_ALIGN(32);
static lwp_t workerThread = LWP_THREAD_NULL;
static mutex_t queueLock = LWP_MUTEX_NULL;
static volatile bool workerRun = false;
static NetJob *pendingHead = NULL, *pendingTail = NULL;
static NetJob *doneHead = NULL, *doneTail = NULL;

static void Push(NetJob **head, NetJob **tail, NetJob *j)
{
	LWP_MutexLock(queueLock);
	j->next = NULL;
	if(*tail)
		(*tail)->next = j;
	else
		*head = j;
	*tail = j;
	LWP_MutexUnlock(queueLock);
}

static NetJob *Pop(NetJob **head, NetJob **tail)
{
	LWP_MutexLock(queueLock);
	NetJob *j = *head;
	if(j)
	{
		*head = j->next;
		if(!*head)
			*tail = NULL;
	}
	LWP_MutexUnlock(queueLock);
	return j;
}

static char *Dup(const char *s, size_t n)
{
	char *r = (char *)malloc(n + 1);
	if(r)
	{
		memcpy(r, s, n);
		r[n] = 0;
	}
	return r;
}

// rc_client wants an HTTP request done: queue it for the worker.
static void RC_CCONV ServerCall(const rc_api_request_t *request, rc_client_server_callback_t callback,
                                void *callback_data, rc_client_t *)
{
	NetJob *j = (NetJob *)calloc(1, sizeof(NetJob));
	if(!j)
		return;

	const char *u = request->url;   // RetroAchievements only speaks HTTPS
	if(strncmp(u, "https://", 8) == 0) u += 8;
	else if(strncmp(u, "http://", 7) == 0) u += 7;
	const char *slash = strchr(u, '/');

	j->host = Dup(u, slash ? (size_t)(slash - u) : strlen(u));
	j->path = Dup(slash ? slash : "/", strlen(slash ? slash : "/"));
	j->post = request->post_data ? Dup(request->post_data, strlen(request->post_data)) : NULL;
	j->ctype = request->content_type ? Dup(request->content_type, strlen(request->content_type)) : NULL;
	j->cb = callback;
	j->cbdata = callback_data;
	Push(&pendingHead, &pendingTail, j);
}

static void *WorkerMain(void *)
{
	while(workerRun)
	{
		NetJob *j = Pop(&pendingHead, &pendingTail);
		if(!j)
		{
			usleep(20 * 1000);
			continue;
		}

		u8 *body = NULL;
		u32 len = 0;
		int r = https_request(j->post ? "POST" : "GET", j->host, j->path, j->ctype, j->post, true,
			&body, &len, RA_MAX_RESPONSE, NULL, NULL);
			if(j->saveTo)
			{
				// a badge: straight to the SD card, nobody waits for the answer
				if(r == 200 && body && len)
				{
					char tmp[MAXPATHLEN];
					snprintf(tmp, sizeof(tmp), "%s.tmp", j->saveTo);
					FILE *bf = fopen(tmp, "wb");
					if(bf)
					{
						bool ok = fwrite(body, 1, len, bf) == len;
						fclose(bf);
						if(ok) rename(tmp, j->saveTo); else remove(tmp);
					}
				}
				if(body) https_free(body);
				free(j->host); free(j->path); free(j->saveTo); free(j);
				continue;
			}
		if(r > 0)
		{
			j->status = r;
			j->body = body;
			j->len = len;
		}
		else
		{
			// the request did not get an answer: rc_client retries these
			j->status = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
			snprintf(j->err, sizeof(j->err), "Network error %d (%s)", r, https_last_io_error());
		}
		free(j->host); free(j->path); free(j->post); free(j->ctype);
		j->host = j->path = j->post = j->ctype = NULL;
		Push(&doneHead, &doneTail, j);
	}
	return NULL;
}

static rc_client_t *browse = NULL;

void RA_Idle()
{
	if(!started)
		return;

	NetJob *j;
	while((j = Pop(&doneHead, &doneTail)) != NULL)
	{
		rc_api_server_response_t response;
		response.body = j->body ? (const char *)j->body : j->err;
		response.body_length = j->body ? j->len : strlen(j->err);
		response.http_status_code = j->status;
		j->cb(&response, j->cbdata);
		https_free(j->body);
		free(j);
	}
	if(browse)
		rc_client_idle(browse);
}

/****************************************************************************
 * Pop-ups
 ***************************************************************************/

#define TOAST_MS     5000
#define TOAST_QUEUE  8

struct Toast
{
	char head[64], title[96], desc[128];
};

static Toast toasts[TOAST_QUEUE];
static int toastCount = 0;
static u64 toastStart = 0;
static bool toastShown = false;

static void PushToast(const char *head, const char *title, const char *desc)
{
	if(toastCount == TOAST_QUEUE)   // full: drop the oldest
	{
		memmove(&toasts[0], &toasts[1], sizeof(Toast) * (TOAST_QUEUE - 1));
		toastCount--;
	}
	Toast &t = toasts[toastCount++];
	snprintf(t.head, sizeof(t.head), "%s", head ? head : "");
	snprintf(t.title, sizeof(t.title), "%s", title ? title : "");
	snprintf(t.desc, sizeof(t.desc), "%s", desc ? desc : "");
}

bool RA_ToastActive()
{
	if(toastCount == 0)
		return false;
	if(toastShown && diff_msec(toastStart, gettime()) > TOAST_MS)
	{
		// the first one has been shown long enough: next
		memmove(&toasts[0], &toasts[1], sizeof(Toast) * (TOAST_QUEUE - 1));
		toastCount--;
		toastShown = false;
		if(toastCount == 0)
			return false;
	}
	return true;
}

static GuiText *toastTxt[3] = { NULL, NULL, NULL };

void RA_DrawToast(int w, int h)
{
	if(toastCount == 0)
		return;
	if(!toastShown)
	{
		toastShown = true;
		toastStart = gettime();
	}
	const Toast &t = toasts[0];

	// sizes in screen pixels: the 240p modes are half as tall as the 480 ones
	bool big = h >= 400;
	int bw = big ? 420 : 300, bh = big ? 70 : 52;
	if(bw > w - 24)
		bw = w - 24;
	int x = (w - bw) / 2;
	int y = h - bh - (big ? 30 : 14);
	int pad = big ? 12 : 8;

	if(!toastTxt[0])
	{
		toastTxt[0] = new GuiText(NULL, 14, (GXColor){120, 190, 255, 255});
		toastTxt[1] = new GuiText(NULL, 18, (GXColor){255, 255, 255, 255});
		toastTxt[2] = new GuiText(NULL, 14, (GXColor){200, 205, 215, 255});
		for(int i = 0; i < 3; i++)
			toastTxt[i]->SetAlignment(ALIGN_LEFT, ALIGN_TOP);
	}
	static int lastBig = -1;
	const char *now[3] = { t.head, t.title, t.desc };
	if(lastBig != (int)big)
	{
		toastTxt[0]->SetFontSize(big ? 14 : 12);
		toastTxt[1]->SetFontSize(big ? 18 : 14);
		toastTxt[2]->SetFontSize(big ? 14 : 12);
		lastBig = big;
	}
	static Toast shown;
	static bool haveShown = false;
	if(!haveShown || memcmp(&shown, &t, sizeof(Toast)) != 0)
	{
		shown = t;
		haveShown = true;
		for(int i = 0; i < 3; i++)
		{
			toastTxt[i]->SetText(now[i]);
			toastTxt[i]->SetMaxWidth(bw - 2 * pad - 6);
		}
	}

	int line1 = y + (big ? 8 : 5), line2 = y + (big ? 26 : 17), line3 = y + (big ? 48 : 34);
	Menu_DrawRectangle(x, y, bw, bh, (GXColor){20, 24, 32, 225}, 1);
	Menu_DrawRectangle(x, y, 5, bh, (GXColor){30, 136, 229, 255}, 1);
	for(int i = 0; i < 3; i++)
		toastTxt[i]->SetPosition(x + pad + 6, i == 0 ? line1 : i == 1 ? line2 : line3);
	for(int i = 0; i < 3; i++)
		toastTxt[i]->Draw();
}

/****************************************************************************
 * Memory
 ***************************************************************************/

static uint32_t RC_CCONV ReadMemory(uint32_t address, uint8_t *buffer, uint32_t num_bytes, rc_client_t *)
{
	const uint8 *base = NULL;
	uint32_t size = 0, offset = 0;

	if(address < 0x20000)
	{
		base = Memory.RAM;
		size = 0x20000;
		offset = address;
	}
	else if(address < 0xA0000)
	{
		base = Memory.SRAM;
		size = Memory.SRAMSize ? Memory.SRAMMask + 1 : 0;
		offset = address - 0x20000;
	}
	else if(address < 0xA0800 && Settings.SA1)
	{
		base = Memory.FillRAM ? Memory.FillRAM + 0x3000 : NULL;
		size = 0x800;
		offset = address - 0xA0000;
	}

	if(!base || offset >= size)
		return 0;
	if(num_bytes > size - offset)
		num_bytes = size - offset;
	memcpy(buffer, base + offset, num_bytes);
	return num_bytes;
}

static rc_clock_t RC_CCONV GetMillis(const rc_client_t *)
{
	return (rc_clock_t)ticks_to_millisecs(gettime());
}

/****************************************************************************
 * Events
 ***************************************************************************/

static void RC_CCONV EventHandler(const rc_client_event_t *e, rc_client_t *)
{
	char head[64];

	switch(e->type)
	{
		case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
			snprintf(head, sizeof(head), "%s - %u %s", gettext("Achievement unlocked"), (unsigned)e->achievement->points,
				e->achievement->points == 1 ? gettext("point") : gettext("points"));
			PushToast(head, e->achievement->title, e->achievement->description);
			break;

		case RC_CLIENT_EVENT_GAME_COMPLETED:
			PushToast("RetroAchievements", gettext("Game completed!"), gettext("You unlocked every achievement."));
			break;

		case RC_CLIENT_EVENT_SERVER_ERROR:
			PushToast("RetroAchievements", gettext("Server error"), e->server_error ? e->server_error->error_message : "");
			break;

		case RC_CLIENT_EVENT_DISCONNECTED:
			PushToast("RetroAchievements", gettext("Connection lost"), gettext("Unlocks will be sent when it is back."));
			break;

		case RC_CLIENT_EVENT_RECONNECTED:
			PushToast("RetroAchievements", gettext("Connection restored"), gettext("Pending unlocks were sent."));
			break;

		default:
			break;
	}
}

/****************************************************************************
 * Start
 ***************************************************************************/

static void Start()
{
	if(started)
		return;

	https_init();
	LWP_MutexInit(&queueLock, false);

	client = rc_client_create(ReadMemory, ServerCall);
	rc_client_set_hardcore_enabled(client, 0);   // softcore only
	rc_client_set_event_handler(client, EventHandler);
	rc_client_set_get_time_millisecs_function(client, GetMillis);

	char clause[48];
	rc_client_get_user_agent_clause(client, clause, sizeof(clause));
	snprintf(userAgent, sizeof(userAgent), "Snes9xLumen/%s %s", LUMEN_VERSION, clause);
	https_set_user_agent(userAgent);

	workerRun = true;
	LWP_CreateThread(&workerThread, WorkerMain, NULL, workerStack, sizeof(workerStack), RA_THREAD_PRIO);
	started = true;
}

void RA_HashROM(const u8 *rom, u32 size)
{
	gameHash[0] = 0;
	if(!GCSettings.RAEnabled || !rom || size == 0)
		return;
	if(!rc_hash_generate_from_buffer(gameHash, RC_CONSOLE_SUPER_NINTENDO, rom, size))
		gameHash[0] = 0;
}

// Snes9x applies <rom>.bps / .ips / .ups next to the ROM: such a game is not
// the one RetroAchievements knows.
static bool ROMIsPatched()
{
	if(Settings.NoPatch)
		return false;
	static const char *exts[] = { "bps", "ips", "ups" };
	char path[1100];
	struct stat st;
	for(int i = 0; i < 3; i++)
	{
		snprintf(path, sizeof(path), "%s%s.%s", browser.dir, Memory.ROMFilename, exts[i]);
		if(stat(path, &st) == 0)
			return true;
	}
	return false;
}

static void RC_CCONV LoginTokenCb(int result, const char *error, rc_client_t *, void *)
{
	if(result != RC_OK)
		PushToast("RetroAchievements", gettext("Login failed"), error ? error : "");
}

static void RC_CCONV LoadGameCb(int result, const char *error, rc_client_t *c, void *)
{
	if(result != RC_OK)
	{
		PushToast("RetroAchievements", gettext("Game not loaded"), error ? error : "");
		return;
	}

	const rc_client_game_t *game = rc_client_get_game_info(c);
	rc_client_user_game_summary_t summary;
	rc_client_get_user_game_summary(c, &summary);

	char line[128];
	if(summary.num_core_achievements == 0)
		snprintf(line, sizeof(line), "%s", gettext("No achievements for this game."));
	else
		snprintf(line, sizeof(line), gettext("%u of %u achievements, %u points"),
			(unsigned)summary.num_unlocked_achievements, (unsigned)summary.num_core_achievements,
			(unsigned)summary.points_unlocked);
	PushToast("RetroAchievements", game ? game->title : "", line);
}

void RA_LoadGame()
{
	if(!GCSettings.RAEnabled || !gameHash[0])
		return;

	Start();
	rc_client_unload_game(client);

	if(ROMIsPatched())
	{
		PushToast("RetroAchievements", gettext("Game not loaded"), gettext("A patched ROM is not the original game."));
		return;
	}
	if(!GCSettings.RAUser[0] || !GCSettings.RAToken[0])
	{
		PushToast("RetroAchievements", gettext("Not logged in"), gettext("Log in from Settings > Network."));
		return;
	}
	if(!InitializeNetwork(true))
	{
		PushToast("RetroAchievements", gettext("No network"), gettext("Achievements are off for this session."));
		return;
	}

	if(!rc_client_get_user_info(client))
		rc_client_begin_login_with_token(client, GCSettings.RAUser, GCSettings.RAToken, LoginTokenCb, NULL);
	rc_client_begin_load_game(client, gameHash, LoadGameCb, NULL);
}

void RA_Frame()
{
	if(!client || !GCSettings.RAEnabled)
		return;
	RA_Idle();
	rc_client_do_frame(client);
}

void RA_Reset()
{
	if(client)
		rc_client_reset(client);
}

/****************************************************************************
 * Account
 ***************************************************************************/

struct LoginState
{
	bool done;
	int result;
	char error[160];
};

static void RC_CCONV LoginPasswordCb(int result, const char *error, rc_client_t *, void *userdata)
{
	LoginState *s = (LoginState *)userdata;
	s->result = result;
	snprintf(s->error, sizeof(s->error), "%s", error ? error : "");
	s->done = true;
}

bool RA_LoginPassword(const char *user, const char *password)
{
	Start();
	if(!InitializeNetwork(false))
		return false;

	LoginState state;
	state.done = false;
	state.result = RC_OK;
	state.error[0] = 0;

	ShowAction("Logging in...");
	rc_client_begin_login_with_password(client, user, password, LoginPasswordCb, &state);

	u64 begin = gettime();
	while(!state.done && diff_msec(begin, gettime()) < RA_LOGIN_TIMEOUT)
	{
		RA_Idle();
		usleep(10 * 1000);
	}
	CancelAction();

	if(!state.done)
	{
		ErrorPrompt("The login timed out.");
		return false;
	}
	if(state.result != RC_OK)
	{
		ErrorPrompt(state.error[0] ? state.error : "Login failed.");
		return false;
	}

	const rc_client_user_t *info = rc_client_get_user_info(client);
	if(!info || !info->token)
	{
		ErrorPrompt("Login failed.");
		return false;
	}
	snprintf(GCSettings.RAUser, sizeof(GCSettings.RAUser), "%s", info->username);
	snprintf(GCSettings.RAToken, sizeof(GCSettings.RAToken), "%s", info->token);
	SavePrefs(SILENT);

	char msg[128];
	snprintf(msg, sizeof(msg), gettext("Logged in as %s."), info->display_name ? info->display_name : info->username);
	InfoPrompt(msg);
	return true;
}

void RA_Logout()
{
	if(client)
		rc_client_logout(client);
	GCSettings.RAUser[0] = 0;
	GCSettings.RAToken[0] = 0;
	SavePrefs(SILENT);
}

bool RA_LoggedIn()
{
	return GCSettings.RAUser[0] && GCSettings.RAToken[0];
}

const char *RA_Status()
{
	static char line[96];
	if(!GCSettings.RAEnabled)
		snprintf(line, sizeof(line), "RetroAchievements: %s", gettext("Off"));
	else if(!RA_LoggedIn())
		snprintf(line, sizeof(line), "RetroAchievements: %s", gettext("not logged in"));
	else
	{
		const rc_client_game_t *game = client ? rc_client_get_game_info(client) : NULL;
		snprintf(line, sizeof(line), "RetroAchievements: %s%s%s", GCSettings.RAUser,
			game && game->title ? " - " : "", game && game->title ? game->title : "");
	}
	return line;
}

#endif

/****************************************************************************
 * Browsing: the achievements of a game that is not running
 *
 * A second client, so a game being played is never touched. It never runs a
 * frame; it only logs in, identifies the game by its hash and keeps a plain
 * copy of the list for the menu. (Loading a game makes the server register a
 * session for it, as in the real game.)
 ***************************************************************************/

static int browseState = RA_BROWSE_NONE;
static char browseMsg[128] = "";
static char browseTitle[96] = "";
static RA_Ach *browseList = NULL;
static int browseCount = 0;
static RA_BrowseSummary browseSum;

static uint32_t RC_CCONV NoMemory(uint32_t, uint8_t *, uint32_t, rc_client_t *)
{
	return 0;
}

static void BrowseClear()
{
	free(browseList);
	browseList = NULL;
	browseCount = 0;
	browseTitle[0] = 0;
	memset(&browseSum, 0, sizeof(browseSum));
}

static void RC_CCONV BrowseLoadCb(int result, const char *error, rc_client_t *c, void *)
{
	if(result != RC_OK)
	{
		snprintf(browseMsg, sizeof(browseMsg), "%s", result == RC_NO_GAME_LOADED ? gettext("No achievements for this game.") : (error ? error : ""));
		browseState = RA_BROWSE_FAILED;
		return;
	}

	const rc_client_game_t *game = rc_client_get_game_info(c);
	snprintf(browseTitle, sizeof(browseTitle), "%s", game ? game->title : "");

	rc_client_user_game_summary_t summary;
	rc_client_get_user_game_summary(c, &summary);
	browseSum.total = summary.num_core_achievements;
	browseSum.unlocked = summary.num_unlocked_achievements;
	browseSum.pointsTotal = summary.points_core;
	browseSum.pointsUnlocked = summary.points_unlocked;

	rc_client_achievement_list_t *list = rc_client_create_achievement_list(c,
		RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
	if(list)
	{
		uint32_t n = 0;
		for(uint32_t b = 0; b < list->num_buckets; b++)
			n += list->buckets[b].num_achievements;
		browseList = n ? (RA_Ach *)calloc(n, sizeof(RA_Ach)) : NULL;
		// unlocked first, then the locked ones, each in the site's order
		for(int pass = 0; browseList && pass < 2; pass++)
		{
			for(uint32_t b = 0; b < list->num_buckets; b++)
			{
				const rc_client_achievement_bucket_t *bk = &list->buckets[b];
				for(uint32_t i = 0; i < bk->num_achievements; i++)
				{
					const rc_client_achievement_t *a = bk->achievements[i];
					bool un = a->unlocked != 0;
					if(un != (pass == 0))
						continue;
					RA_Ach *o = &browseList[browseCount++];
					snprintf(o->title, sizeof(o->title), "%s", a->title ? a->title : "");
					snprintf(o->desc, sizeof(o->desc), "%s", a->description ? a->description : "");
					o->points = a->points;
					rc_client_achievement_get_image_url(a, un ? RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED : RC_CLIENT_ACHIEVEMENT_STATE_ACTIVE, o->badge, sizeof(o->badge));
					o->unlocked = un;
				}
			}
		}
		rc_client_destroy_achievement_list(list);
	}
	browseMsg[0] = 0;
	browseState = RA_BROWSE_READY;
}

static void RC_CCONV BrowseLoginCb(int result, const char *error, rc_client_t *, void *)
{
	// a failed login also fails the game load waiting for it
	if(result != RC_OK)
		snprintf(browseMsg, sizeof(browseMsg), "%s", error ? error : gettext("Login failed"));
}

void RA_BrowseClose()
{
	if(browse)
		rc_client_unload_game(browse);
	BrowseClear();
	browseState = RA_BROWSE_NONE;
	browseMsg[0] = 0;
}

static void BrowseFail(const char *msg)
{
	snprintf(browseMsg, sizeof(browseMsg), "%s", msg);
	browseState = RA_BROWSE_FAILED;
}

void RA_BrowseOpen(const char *hash)
{
	RA_BrowseClose();
	if(!GCSettings.RAEnabled)
		return BrowseFail(gettext("RetroAchievements is off (Settings > Network)."));
	if(!GCSettings.RAUser[0] || !GCSettings.RAToken[0])
		return BrowseFail(gettext("Log in from Settings > Network."));
	if(!InitializeNetwork(true))
		return BrowseFail(gettext("No network"));

	Start();
	if(!browse)
	{
		browse = rc_client_create(NoMemory, ServerCall);
		rc_client_set_hardcore_enabled(browse, 0);
		rc_client_set_get_time_millisecs_function(browse, GetMillis);
	}
	if(!rc_client_get_user_info(browse))
		rc_client_begin_login_with_token(browse, GCSettings.RAUser, GCSettings.RAToken, BrowseLoginCb, NULL);
	browseState = RA_BROWSE_LOADING;
	rc_client_begin_load_game(browse, hash, BrowseLoadCb, NULL);
}

int RA_BrowseState() { return browseState; }
const char *RA_BrowseMessage() { return browseMsg; }
const char *RA_BrowseTitle() { return browseTitle; }
const RA_BrowseSummary *RA_BrowseGetSummary() { return &browseSum; }
int RA_BrowseCount() { return browseCount; }
const RA_Ach *RA_BrowseGet(int i) { return (i >= 0 && i < browseCount) ? &browseList[i] : NULL; }

bool RA_HashBuffer(const u8 *rom, u32 size, char hash[33])
{
	hash[0] = 0;
	return rom && size && rc_hash_generate_from_buffer(hash, RC_CONSOLE_SUPER_NINTENDO, rom, size);
}

void RA_BrowseAbort(const char *msg)
{
	if(browse)
		rc_client_unload_game(browse);
	BrowseFail(msg);
}

static void MakeDirs(const char *path)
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
}

bool RA_BrowseBadge(int i, char *path, unsigned size)
{
	if(i < 0 || i >= browseCount || !browseList[i].badge[0])
		return false;
	RA_Ach *a = &browseList[i];

	const char *name = strrchr(a->badge, '/');
	if(!name || !name[1])
		return false;
	char folder[MAXPATHLEN];
	snprintf(folder, sizeof(folder), "%s%s/badges", pathPrefix[GCSettings.SaveMethod], APPFOLDER);
	snprintf(path, size, "%s%s", folder, name);

	struct stat st;
	if(stat(path, &st) == 0 && st.st_size > 0)
		return true;
	if(a->badgeAsked || !started)
		return false;
	a->badgeAsked = true;

	NetJob *j = (NetJob *)calloc(1, sizeof(NetJob));
	if(!j)
		return false;
	const char *u = a->badge;
	if(strncmp(u, "https://", 8) == 0) u += 8;
	else if(strncmp(u, "http://", 7) == 0) u += 7;
	const char *slash = strchr(u, '/');
	if(!slash)
	{
		free(j);
		return false;
	}
	MakeDirs(folder);
	j->host = Dup(u, (size_t)(slash - u));
	j->path = Dup(slash, strlen(slash));
	j->saveTo = Dup(path, strlen(path));
	Push(&pendingHead, &pendingTail, j);
	return false;
}
