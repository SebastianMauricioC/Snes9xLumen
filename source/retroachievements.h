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

#else

static inline void RA_HashROM(const u8 *, u32) {}
static inline void RA_LoadGame() {}
static inline void RA_Frame() {}
static inline void RA_Reset() {}

#endif

#endif
