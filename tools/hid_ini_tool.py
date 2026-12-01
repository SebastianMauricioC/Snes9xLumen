#!/usr/bin/env python3
"""
HID controller ini tool (shared with WiiStation).

Two jobs:

  convert  Turn Nintendont-format controller ini files (A=, B=, Z=, L=, S= ...)
           into WiiStation-format files (KeyA=, KeyB=, KeyL1=, KeySelect= ...).

  header   Build source/utils/hid_controllers.h, the table of controllers that
           WiiStation recognises out of the box (no ini file on the SD/USB),
           from a directory of WiiStation-format ini files.

The parsing rules mirror HIDParseConfig() in HidController/KernelHID.c, so a file
behaves the same whether it is read from the SD card or compiled in.

Usage:
  python hid_ini_tool.py convert --out controllers NINTENDONT_DIR_OR_FILES...
  python hid_ini_tool.py header  --out source/utils/hid_controllers.h controllers
"""

import argparse
import os
import re
import sys

# ---------------------------------------------------------------------------
# Key mapping
#
# WiiStation key -> Nintendont key used as a fallback when the WiiStation key is
# absent. Nintendont describes a GameCube pad, so its face buttons are mapped by
# position, the same way WiiStation maps a real GameCube pad (controller-GC.c):
#   GC B -> Square, GC A -> Cross, GC X -> Circle, GC Y -> Triangle,
#   GC Z -> R1, GC L -> L2, GC R -> R2, GC Start -> Start.
# A GameCube pad has no L1 or Select, so those stay unset for converted files.
# ---------------------------------------------------------------------------
BUTTON_KEYS = [
    # (struct field, WiiStation key, Nintendont fallback key)
    ("Power",  "Power",     "Power"),
    ("A",      "KeyA",      "B"),      # PSX Square
    ("B",      "KeyB",      "A"),      # PSX Cross
    ("X",      "KeyX",      "X"),      # PSX Circle
    ("Y",      "KeyY",      "Y"),      # PSX Triangle
    ("ZL",     "KeyZL",     "ZL"),
    ("Z",      "KeyZ",      None),
    ("L",      "KeyL2",     "L"),
    ("R",      "KeyR2",     "R"),
    ("L1",     "KeyL1",     None),
    ("R1",     "KeyR1",     "Z"),
    ("S",      "KeyStart",  "S"),
    ("Select", "KeySelect", None),
    ("Left",   "KeyLeft",   "Left"),
    ("Down",   "KeyDown",   "Down"),
    ("Right",  "KeyRight",  "Right"),
    ("Up",     "KeyUp",     "Up"),
]
DIAGONAL_KEYS = ["RightUp", "DownRight", "DownLeft", "UpLeft"]
STICK_KEYS = ["StickX", "StickY", "CStickX", "CStickY"]


def read_ini(path):
    """Return (title, ordered dict of key -> raw value string)."""
    with open(path, "r", encoding="latin-1") as f:
        text = f.read()
    title = None
    values = {}
    for raw in text.splitlines():
        line = raw.strip()
        if not line:
            continue
        if line.startswith("["):
            if title is None:
                title = line.strip("[]").strip()
            continue
        if line[0] in "#;/":
            continue
        if "=" not in line:
            continue
        key, val = line.split("=", 1)
        key = key.strip()
        # Drop trailing comments, as strtoul() would stop there anyway.
        val = re.split(r"\s|#|;", val.strip(), maxsplit=1)[0]
        if key not in values:  # first occurrence wins, like strstr()
            values[key] = val
    return title, values


def is_wiistation_format(values):
    return any(k.startswith("Key") for k in values)


def field(values, idx, base=16):
    """Emulate ConfigGetValue(Data, key, idx): idx-th comma separated number."""
    if values is None:
        return 0
    parts = values.split(",")
    if idx >= len(parts) or parts[idx] == "":
        return 0
    m = re.match(r"\s*(0[xX])?([0-9A-Fa-f]+)" if base == 16 else r"\s*([0-9]+)", parts[idx])
    if not m:
        return 0
    return int(m.group(m.lastindex), base)


def lookup(values, ws_key, nin_key):
    if ws_key in values:
        return values[ws_key]
    if nin_key and nin_key in values:
        return values[nin_key]
    return None


def to_s8(v):
    v &= 0xFF
    return v - 256 if v >= 128 else v


def parse_controller(values):
    """Return a dict with every controller struct field, as KernelHID.c computes it."""
    c = {}
    c["VID"] = field(values.get("VID"), 0)
    c["PID"] = field(values.get("PID"), 0)
    c["Polltype"] = field(values.get("Polltype"), 0)
    c["DPAD"] = field(values.get("DPAD"), 0)
    c["DigitalLR"] = field(values.get("DigitalLR"), 0)
    c["MultiIn"] = field(values.get("MultiIn"), 0)
    c["MultiInValue"] = field(values.get("MultiInValue"), 0) if c["MultiIn"] else 0

    for name, ws, nin in BUTTON_KEYS:
        raw = lookup(values, ws, nin)
        c[name] = (field(raw, 0), field(raw, 1))

    for name in DIAGONAL_KEYS:
        if c["DPAD"]:
            raw = values.get(name)
            c[name] = (field(raw, 0), field(raw, 1))
        else:
            c[name] = (0, 0)

    dirs = ["Left", "Down", "Right", "Up"] + DIAGONAL_KEYS
    if c["DPAD"] and all(c[d][0] == c["Left"][0] for d in dirs):
        mask = 0
        for d in dirs:
            mask |= c[d][1]
        if (mask & 0xF0) == 0:
            mask = 0x0F
        if (mask & 0x0F) == 0:
            mask = 0xF0
        c["DPADMask"] = mask
    else:
        c["DPADMask"] = 0xFFFF

    for name in STICK_KEYS:
        raw = values.get(name)
        off = field(raw, 0)
        dz = to_s8(field(raw, 1))
        radius = field(raw, 2, base=10)
        if radius == 0:
            radius = 80
        radius = (radius * 1280) // (128 - dz)
        c[name] = (off, dz, radius)

    c["LAnalog"] = field(values.get("LAnalog"), 0)
    c["RAnalog"] = field(values.get("RAnalog"), 0)

    rumble = None
    if field(values.get("Rumble"), 0):
        length = field(values.get("RumbleDataLen"), 0)
        if length > 0:
            def data(key):
                raw = values.get(key, "")
                out = [field(raw, i) for i in range(length)]
                return out
            rumble = {
                "RumbleType": field(values.get("RumbleType"), 0),
                "RumbleDataLen": length,
                "RumbleTransfers": field(values.get("RumbleTransfers"), 0),
                "RumbleTransferLen": field(values.get("RumbleTransferLen"), 0),
                "On": data("RumbleDataOn"),
                "Off": data("RumbleDataOff"),
            }
    return c, rumble


# ---------------------------------------------------------------------------
# convert
# ---------------------------------------------------------------------------
def convert_file(src, out_dir, force):
    title, values = read_ini(src)
    if is_wiistation_format(values):
        print(f"skip (already WiiStation format): {src}")
        return None
    vid = field(values.get("VID"), 0)
    pid = field(values.get("PID"), 0)
    if not vid and not pid:
        print(f"skip (no VID/PID): {src}")
        return None
    dst = os.path.join(out_dir, f"{vid:04X}_{pid:04X}.ini")
    if os.path.exists(dst) and not force:
        print(f"skip (exists): {dst}")
        return None

    lines = [f"[{title or os.path.splitext(os.path.basename(src))[0]} For WiiStation]"]
    lines.append(f"# Converted from Nintendont's {os.path.basename(src)}")
    lines.append("# GameCube layout mapped by position: B=Square A=Cross X=Circle Y=Triangle Z=R1 L=L2 R=R2.")
    lines.append("# Add KeyL1= and KeySelect= lines if your pad has those buttons.")
    for k in ("VID", "PID", "Polltype", "DPAD", "DigitalLR", "MultiIn", "MultiInValue", "Power"):
        if k in values:
            lines.append(f"{k}={values[k]}")
    for name, ws, nin in BUTTON_KEYS:
        if name == "Power":
            continue
        raw = lookup(values, ws, nin)
        if raw is not None:
            lines.append(f"{ws}={raw}")
    for k in DIAGONAL_KEYS + STICK_KEYS + ["LAnalog", "RAnalog", "Rumble", "RumbleType", "RumbleDataLen",
                                           "RumbleDataOn", "RumbleDataOff", "RumbleTransferLen", "RumbleTransfers"]:
        if k in values:
            lines.append(f"{k}={values[k]}")
    with open(dst, "w", newline="\r\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"wrote {dst}")
    return dst


def cmd_convert(args):
    files = []
    for p in args.inputs:
        if os.path.isdir(p):
            files += [os.path.join(p, n) for n in sorted(os.listdir(p)) if n.lower().endswith(".ini")]
        else:
            files.append(p)
    for f in files:
        convert_file(f, args.out, args.force)


# ---------------------------------------------------------------------------
# header
# ---------------------------------------------------------------------------
def fmt_layout(t):
    return "{0x%X, 0x%X}" % t


def fmt_stick(t):
    return "{0x%X, %d, %d}" % t


def cmd_header(args):
    entries = []
    rumbles = []
    seen = set()
    for d in args.inputs:
        for n in sorted(os.listdir(d)):
            if not n.lower().endswith(".ini"):
                continue
            path = os.path.join(d, n)
            title, values = read_ini(path)
            c, rumble = parse_controller(values)
            key = (c["VID"], c["PID"])
            if key in seen or key == (0, 0):
                continue
            seen.add(key)
            entries.append((title or n, n, c))
            if rumble:
                rumbles.append((c, rumble))

    out = []
    out.append("/* Generated by tools/hid_ini_tool.py - do not edit by hand.")
    out.append(" * Source: controller ini files (Nintendont or WiiStation format) in controllers.")
    out.append(" * Regenerate with:")
    out.append(" *   python tools/hid_ini_tool.py header --out source/utils/hid_controllers.h controllers")
    out.append(" */")
    out.append("")
    out.append("#ifndef __HID_CONTROLLERS_H__")
    out.append("#define __HID_CONTROLLERS_H__")
    out.append("")
    out.append("static const controller DefControllers[] = {")
    for title, fname, c in entries:
        out.append(f"\t/* {title} ({fname}) */")
        out.append("\t{ .VID = 0x%04X, .PID = 0x%04X, .Polltype = %d, .DPAD = %d, .DPADMask = 0x%X, .DigitalLR = %d, .MultiIn = %d, .MultiInValue = %d,"
                   % (c["VID"], c["PID"], c["Polltype"], c["DPAD"], c["DPADMask"], c["DigitalLR"], c["MultiIn"], c["MultiInValue"]))
        btns = ", ".join(f".{name} = {fmt_layout(c[name])}" for name, _, _ in BUTTON_KEYS)
        out.append(f"\t  {btns},")
        diag = ", ".join(f".{name} = {fmt_layout(c[name])}" for name in DIAGONAL_KEYS)
        out.append(f"\t  {diag},")
        sticks = ", ".join(f".{name} = {fmt_stick(c[name])}" for name in STICK_KEYS)
        out.append(f"\t  {sticks},")
        out.append("\t  .LAnalog = 0x%X, .RAnalog = 0x%X }," % (c["LAnalog"], c["RAnalog"]))
    out.append("};")
    out.append("")
    for c, r in rumbles:
        tag = "%04X_%04X" % (c["VID"], c["PID"])
        out.append("static const u8 RumbleDataOn_%s[%d] = { %s };" % (tag, r["RumbleDataLen"], ", ".join("0x%02X" % b for b in r["On"])))
        out.append("static const u8 RumbleDataOff_%s[%d] = { %s };" % (tag, r["RumbleDataLen"], ", ".join("0x%02X" % b for b in r["Off"])))
    out.append("")
    out.append("static const kernelRumble DefRumble[] = {")
    for c, r in rumbles:
        tag = "%04X_%04X" % (c["VID"], c["PID"])
        out.append("\t{ .VID = 0x%04X, .PID = 0x%04X, .RumbleType = %d, .RumbleDataLen = %d, .RumbleTransfers = %d, .RumbleTransferLen = %d,"
                   % (c["VID"], c["PID"], r["RumbleType"], r["RumbleDataLen"], r["RumbleTransfers"], r["RumbleTransferLen"]))
        out.append("\t  .RumbleDataOn = (u8*)RumbleDataOn_%s, .RumbleDataOff = (u8*)RumbleDataOff_%s }," % (tag, tag))
    if not rumbles:
        out.append("\t{ 0 },")
    out.append("};")
    out.append("")
    out.append("#endif")
    with open(args.out, "w", newline="\n") as f:
        f.write("\n".join(out) + "\n")
    print(f"wrote {args.out}: {len(entries)} controllers, {len(rumbles)} rumble profiles")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("convert", help="convert Nintendont ini files to WiiStation format")
    p.add_argument("--out", required=True, help="output directory")
    p.add_argument("--force", action="store_true", help="overwrite existing files")
    p.add_argument("inputs", nargs="+")
    p.set_defaults(func=cmd_convert)
    p = sub.add_parser("header", help="generate HID_controllers.h")
    p.add_argument("--out", required=True)
    p.add_argument("inputs", nargs="+", help="directories of WiiStation-format ini files")
    p.set_defaults(func=cmd_header)
    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    sys.exit(main())
