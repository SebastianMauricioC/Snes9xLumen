# RetroAchievements

Snes9x Lumen can unlock [RetroAchievements](https://retroachievements.org)
while you play, in **softcore** mode. Hardcore mode is not implemented (it
needs the emulator to be approved by RetroAchievements and to disable save
states, cheats and fast-forward).

## Setup

1. Have a RetroAchievements account (free, on retroachievements.org).
2. **Settings > Network**: set **RetroAchievements** to On.
3. Open **RetroAchievements Account**, type your username, then your
   password (shown as asterisks). The console needs its network up (Wi-Fi or
   a USB adapter) and the right date and time.
4. Load a game. A pop-up at the bottom of the screen says whether it was
   recognised and how many achievements you have: `3 of 24 achievements, 150
   points`. When you unlock one, another pop-up shows its title, description
   and points.

To log out, open the account row again and choose **Log out**.

## What is stored

Only your username and the login **token** RetroAchievements returns are
saved, in `Snes9xRX/settingsRX.xml` on the card (plain text, like the SMB
password). The password is used once and never saved. Do not post that file
publicly; if it leaks, change your password on retroachievements.org.

The Credits screen shows a status line: off, not logged in, or the user and
the game that is loaded.

## Which games work

A game is identified by the hash RetroAchievements computes of the ROM file
(the copier header, if any, is ignored). So:

- Normal dumps of released games work. In a test with 42 ROMs, 36 were
  recognised.
- Translations, hacks, homebrew and overdumps usually are not.
- A ROM with a `.bps`, `.ips` or `.ups` patch next to it is not the original
  game: achievements are not started for it.

## Notes

- The Wii has no TLS, so the app includes BearSSL and the root certificates
  for retroachievements.org (Google Trust Services); see `source/utils/https_roots.h`.
- Requests run on their own low-priority thread, so a slow network does not
  slow the game. Unlocks made while offline are sent when the connection is
  back (the pop-up says so).
- Leaving the game for the menu pauses achievements; they continue when you
  come back.
- Source: `source/retroachievements.cpp`. The achievement logic is
  [rcheevos](https://github.com/RetroAchievements/rcheevos) 12.5.0 (MIT),
  vendored in `source/utils/rcheevos`.
