/****************************************************************************
 * Snes9x Lumen
 *
 * retroachievements.h
 *
 * RetroAchievements (https://retroachievements.org) in softcore mode, with
 * the rcheevos library (source/utils/rcheevos).
 *
 * Threads: rcheevos is only ever called from the main (emulation/menu)
 * thread. A low priority worker thread does the HTTPS requests and hands the
 * answers back through a queue that RA_Idle() / RA_Frame() empty.
 ***************************************************************************/

#ifndef _RETROACHIEVEMENTS_H_
#define _RETROACHIEVEMENTS_H_

#include <gctypes.h>

#ifdef HW_RVL

// Hashes the ROM the way RetroAchievements identifies SNES games (right
// after the file is loaded and its header removed, before any patching).
void RA_HashROM(const u8 *rom, u32 size);

// Starts the achievements of the ROM just loaded: network, login with the
// saved token, game identification. Asynchronous: the answer arrives while
// the game runs. Called from the menu thread, with the GUI up. A ROM with a
// .bps/.ips/.ups patch next to it is not the original game: no achievements.
void RA_LoadGame();

// Once per emulated frame (main thread): network answers, achievements.
void RA_Frame();

// The emulated console was reset.
void RA_Reset();

// Network answers waiting for the main thread (also called while logging in).
void RA_Idle();

// Account. RA_LoginPassword shows its own progress and result messages.
bool RA_LoginPassword(const char *user, const char *password);
void RA_Logout();
bool RA_LoggedIn();

// One line for the Credits screen.
const char *RA_Status();

// Pop-ups drawn over the game (video.cpp sets the 2D state first).
bool RA_ToastActive();
void RA_DrawToast(int screenWidth, int screenHeight);

// The achievements of a game that is not running (game details screen). A
// second rcheevos client, independent of the running game. RA_BrowseOpen
// hashes the ROM (header already removed) and loads the list asynchronously;
// RA_Idle() (call it from the menu loop) delivers the answer.
struct RA_Ach
{
	char title[72];
	char desc[112];
	char badge[96];       // URL of its badge picture
	bool badgeAsked;      // download already queued
	u32 points;
	bool unlocked;
};

struct RA_BrowseSummary
{
	u32 total, unlocked, pointsTotal, pointsUnlocked;
};

enum { RA_BROWSE_NONE = 0, RA_BROWSE_LOADING, RA_BROWSE_READY, RA_BROWSE_FAILED };

// The hash RetroAchievements knows a ROM by (header removed). False if none.
bool RA_HashBuffer(const u8 *rom, u32 size, char hash[33]);
void RA_BrowseOpen(const char *hash);
void RA_BrowseClose();
void RA_BrowseAbort(const char *msg);       // gives up waiting: state becomes FAILED
int RA_BrowseState();
const char *RA_BrowseMessage();               // why it failed
const char *RA_BrowseTitle();                 // the game's name on the site
const RA_BrowseSummary *RA_BrowseGetSummary();
int RA_BrowseCount();                         // unlocked ones first
const RA_Ach *RA_BrowseGet(int i);
// Badge picture of achievement i: true (and its file in path) when it is on the
// SD card. Otherwise the download is queued once, for the background thread.
bool RA_BrowseBadge(int i, char *path, unsigned size);

#else

static inline void RA_HashROM(const u8 *, u32) {}
static inline void RA_LoadGame() {}
static inline void RA_Frame() {}
static inline void RA_Reset() {}

#endif

#endif
