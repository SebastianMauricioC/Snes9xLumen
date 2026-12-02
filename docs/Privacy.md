# Privacy

Snes9x Lumen has no telemetry, no analytics, no accounts of its own and no
servers. The project collects nothing. The only network traffic is what you
start yourself, listed here in full.

## What leaves the console

| Feature | When | Sent to | What is sent |
|---|---|---|---|
| RetroAchievements | RetroAchievements is On and you load a game | retroachievements.org | Your username, your login token, the hash of the ROM, the achievements you unlock, and the app's name and version (User-Agent) |
| RetroAchievements login | You type your password in **Settings > Network** | retroachievements.org | Your username and password, once, over HTTPS. Only the returned token is kept |
| Cover, screenshot and title downloads | You press a download button | api.github.com, raw.githubusercontent.com | The game's file name (to find the matching image in the public libretro-thumbnails repository) |

Everything else (game loading, saves, settings, music, controllers) stays on
the console and the SD card. Connections use HTTPS (BearSSL) with certificates
checked against the roots built into the app. SMB shares, if you set one up,
are your own local network.

## What is stored

On your SD card, in `Snes9xRX/settingsRX.xml`: your settings and, if you use
RetroAchievements, your username and token in plain text. The password is
never saved. If the file leaks, change your password on retroachievements.org.

Downloaded images are stored on the card next to your games and can be
deleted at any time.

## What the project keeps

Nothing. There is no server or database run by this project. RetroAchievements
and GitHub have their own privacy policies for the requests that reach them.
