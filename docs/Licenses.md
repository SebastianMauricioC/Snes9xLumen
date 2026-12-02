# Licenses

Snes9x Lumen is a fork of [Snes9x RX](https://github.com/niuus/Snes9xRX), which
descends from Snes9x GX (Tantric) and Snes9x (the Snes9x Team). It is
**non-commercial**: the Snes9x License in `LICENSE` allows personal use only
and forbids commercial rights. Lumen has no ads, donations, paywall or any
other monetization, and none of its parts are sold.

Other parts keep their own licenses, listed below. Where a file carries its
own notice, that notice applies to it.

## Emulator and application code

| Component | License | Upstream |
|---|---|---|
| Snes9x core (`source/snes9x`) | Snes9x License (`LICENSE`), non-commercial | https://github.com/snes9xgit/snes9x |
| Snes9x GX / RX Wii port and GUI | Snes9x License / GPL lineage, see `README.md` | https://github.com/niuus/Snes9xRX |
| libwiigui (`source/gui`) | see file headers | https://github.com/dborth/libwiigui |
| FreeTypeGX (`source/utils/FreeTypeGX.*`) | GPL/LGPL, see file headers | |
| snes_spc 0.9.0 (`source/snes9x/apu`) | LGPL 2.1 (`GNUlicense`) | http://www.slack.net/~ant/ |
| pngu | see file headers | |
| oggplayer, wiidrc | MIT, see file headers | |
| fileop | zlib, see file header | |
| Lumen changes (menus, covers, USB controllers, RetroAchievements glue) | same terms as the rest of the app | this repository |

## Libraries added by Lumen

| Component | License | Upstream |
|---|---|---|
| rcheevos 12.5.0 (`source/utils/rcheevos`, `LICENSE` there) | MIT | https://github.com/RetroAchievements/rcheevos |
| BearSSL 0.6 (built by `tools/build_bearssl.sh`) | MIT | https://bearssl.org |
| Root certificates (`source/utils/https_roots.h`) | Mozilla CA list, MPL 2.0 data | https://curl.se/ca/cacert.pem |

## Toolchain libraries linked in

devkitPro / libogc, libfat, libwiiuse, libbte, FreeType, libpng, zlib,
libvorbisidec and others come with devkitPPC and keep their own licenses
(mostly permissive, some LGPL). See https://devkitpro.org.

## Fonts

| File | Font | License |
|---|---|---|
| `source/fonts/font.ttf` | FreeSans | GNU GPL with font exception (GNU FreeFont) |
| `hbc/jp.ttf` | Systema | not verified |
| `hbc/ko.ttf` | LexiGulim | not verified |

The origin and terms of the two CJK fonts are inherited from upstream and
have not been checked; they are not Lumen's own work.

## Sounds and images

- `bg_music.ogg` and the Lumen logo and menu artwork were made for Lumen.
- `button_click.pcm`, `button_over.pcm`, `enter.ogg`, `exit.ogg` are
  inherited from Snes9x RX.
- Box art, screenshots and title screens are **not** shipped. They are
  downloaded on request from the public
  [libretro-thumbnails](https://github.com/libretro-thumbnails) repository and
  belong to their respective rights holders.
- No ROMs or copyrighted game data are distributed.

## Trademarks

Nintendo, Super Nintendo, Super Famicom and Wii are trademarks of Nintendo.
RetroAchievements is a trademark of its owners. This project is not
affiliated with or endorsed by them.
