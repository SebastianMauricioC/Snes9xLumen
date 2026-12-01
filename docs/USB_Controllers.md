# Generic USB controllers (Nintendont style)

Snes9x Lumen supports the USB controllers and adapters that
[Nintendont](https://github.com/FIX94/Nintendont) supports, the same way:

- **No setup.** The 42 controllers of Nintendont's list are built in
  (`source/utils/hid_controllers.h`, generated from `controllers/`).
- **Each USB pad is a GameCube controller** for its player, with the layout
  Nintendont gives it. It works in the menus and in games, and uses the
  *GameCube Controller* button mapping (Settings > Controller). Wii Remotes
  and GameCube controllers keep working alongside it; a USB pad and another
  controller with the same player number both control that player.
- **Up to 4 players**: several controllers (USB ports or a hub) and
  multi-port adapters. Players are given in the order the controllers are
  found. On the Wii U GameCube adapter, port N stays player N, as on a
  GameCube.
- **Menu button**: the controller's `Power` key from Nintendont's config
  opens the menu, like Home on a Wii Remote (Wii U GameCube adapter:
  **L+R+Z+Start**). On pads with a PS button (DualShock 4, DualSense,
  DualSense Edge, Qanba Drone in PS4 mode) the **PS button** opens the menu
  instead, and Share / Create is the SNES **SELECT** button, with L1/R1 as
  L/R. The usual ways work too: right stick to the left, or Start+A+B.
- Plug and unplug at any time; new controllers are picked up within about
  two seconds.
- The status line in **Settings > Credits** shows `USB controllers: N pads`.

| VID_PID | Controller |
|---|---|
| 054C_09CC | DualShock 4 (second version, light bar on the touchpad) |
| 054C_0CE6 / 054C_0DF2 | DualSense / DualSense Edge |
| 054C_05C5 | CronusMax (Xbox 360 adapter) |
| 057E_0337 | Wii U GameCube adapter (4 pads) |
| 0079_1846 | Generic GameCube adapter |
| 0079_1800 | Mayflash Wii U Pro controller adapter |
| 0925_03E8, 1D79_0301 | Mayflash Classic Controller adapters |
| 0926_2526 | Mayflash 3-in-1 Magic Joy Box |
| 0925_8866 | PSX/PS2 to USB splitter (2 pads) |
| 0810_0001 | PS2 to USB adapter |
| 2006_0118, 7701_0003 | Trio Linker |
| 046D_C216 / C218 / C219 | Logitech F310 / RumblePad 2, F510 / Cordless RumblePad 2 |
| 2002_9000 | 8BitDo NES30 Pro |
| 0E6F_0185, 0079_181C | Switch wired pads |
| ... | the rest of `controllers/` |

Controllers that already have their own driver in Snes9x Lumen are left to it:
DualShock 3 (SickSaxis), Retrode, wired Xbox 360, Mayflash PC044/MF105 and
the Speedlink Hornet. The Hornet uses the same USB IDs as the first
DualShock 4 (054C_05C4), so that DualShock 4 is still handled by the
Hornet driver, as before.

## Adding or changing a controller

The first file whose `VID=`/`PID=` match the controller is used:

1. `sd:/Snes9xRX/controllers/VID_PID.ini`, then `usb:/...`
2. `sd:/controllers/VID_PID.ini`, then `usb:/...` (Nintendont's folder)
3. `sd:/controller.ini` (or `controller.ini.ini`), then `usb:/...`
4. the built-in table

So a `controllers` folder made for Nintendont works as is.

Files use Nintendont's format (`A=`, `B=`, `X=`, `Y=`, `Z=`, `L=`, `R=`,
`S=`, `Left=`... with `offset,mask` values, see
[Nintendont's guide](https://gbatemp.net/threads/nintendont-custom-controller-configuration-file.633068/)
and its `HID_Test.dol`). Nintendont's `Z` is the GameCube Z button, which
Snes9x Lumen uses as **Select** by default.

WiiStation's format is accepted too: `KeyA`/`KeyB`/`KeyX`/`KeyY` =
Square/Cross/Circle/Triangle become B/A/X/Y, `KeyL1`/`KeyL2` = L,
`KeyR1`/`KeyR2` = R, `KeySelect` = Z, `KeyStart` = Start.

## For developers

- `source/utils/hidconfig.c`: ini parser, built-in table, report decoding
  (a port of Nintendont's), GameCube button mapping. No libogc dependency.
- `source/utils/hidpad.cpp`: the USB driver (libogc's USB API, like the
  other drivers in `source/utils`).
- `source/input.cpp` (`UpdatePads`): merges each USB pad into that player's
  GameCube controller state.
- Regenerate the table after changing `controllers/`:

  ```
  python tools/hid_ini_tool.py header --out source/utils/hid_controllers.h controllers
  ```

- Host test:

  ```
  gcc -DHID_CONFIG_HOST_TEST -Isource/utils -o test_hidconfig host_tests/test_hidconfig.c source/utils/hidconfig.c
  ./test_hidconfig controllers
  ```

## Building

Build with the official devkitPro toolchain image `devkitpro/devkitppc:20220821`
(devkitPPC r41, libogc 2.3.1, libfat 1.1.5). Builds with the libogc2 3.x image
(`ghcr.io/extremscorner/libogc2`) and with devkitppc:20261102 (libogc 3.2.1)
crashed at random when opening files. That was before the GUI threads got
their own stacks (they overflowed libogc's 8 KB default into the kernel heap),
which may have been the cause; those toolchains have not been tried since.

With Docker, from the repository root (LF line endings):

```
docker run --rm -v "$PWD:/repo" devkitpro/devkitppc:20220821 sh /repo/tools/docker_build.sh
```

The result is `executables/snes9xrx-wii.dol`.
