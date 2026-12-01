/****************************************************************************
 * Snes9x RX
 *
 * hidconfig.h
 *
 * USB HID controller configuration, the way Nintendont does it: a table of
 * known controllers built in (hid_controllers.h, generated from Nintendont's
 * own controller ini files), overridable with an ini file on SD/USB.
 *
 * A USB controller behaves like the GameCube controller Nintendont would
 * present for it, so it uses Snes9x RX's GameCube controller mapping.
 *
 * Ini files can use either dialect:
 *   Nintendont: A/B/X/Y/Z/L/R/S, Left/Down/Right/Up... (GameCube buttons)
 *   WiiStation: KeyA/KeyB/KeyX/KeyY = Square/Cross/Circle/Triangle,
 *               KeyL1/KeyR1/KeyL2/KeyR2, KeyStart, KeySelect, KeyLeft...
 *               (mapped like Nintendont maps a PlayStation pad:
 *               Cross=A Square=B Circle=X Triangle=Y, L1/L2=L, R1/R2=R,
 *               Select=Z)
 *
 * Parsing and decoding have no libogc dependencies so host_tests can build
 * them. Based on Nintendont's HID code (GPLv2).
 ***************************************************************************/

#ifndef __HID_CONFIG_H__
#define __HID_CONFIG_H__

#ifdef __cplusplus
extern "C" {
#endif

#ifdef HID_CONFIG_HOST_TEST
#include <stdint.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef uint16_t u16;
#else
#include <gctypes.h>
#endif

#define INI_KYY_A                    "KeyA"
#define INI_KYY_B                    "KeyB"
#define INI_KYY_X                    "KeyX"
#define INI_KYY_Y                    "KeyY"
#define INI_KYY_L1                   "KeyL1"
#define INI_KYY_L2                   "KeyL2"
#define INI_KYY_R1                   "KeyR1"
#define INI_KYY_R2                   "KeyR2"
#define INI_KYY_START                "KeyStart"
#define INI_KYY_SELECT               "KeySelect"
#define INI_KYY_LEFT                 "KeyLeft"
#define INI_KYY_DOWN                 "KeyDown"
#define INI_KYY_RIGHT                "KeyRight"
#define INI_KYY_UP                   "KeyUp"
#define INI_KYY_STICKX               "StickX"
#define INI_KYY_STICKY               "StickY"
#define INI_KYY_CSTICKX              "CStickX"
#define INI_KYY_CSTICKY              "CStickY"
#define INI_KYY_LANALOG              "LAnalog"
#define INI_KYY_RANALOG              "RAnalog"

#define INI_KYY_RIGHT_UP             "RightUp"
#define INI_KYY_DOWN_RIGHT           "DownRight"
#define INI_KYY_DOWN_LEFT            "DownLeft"
#define INI_KYY_UP_LEFT              "UpLeft"

#define INI_KYY_ZL                   "KeyZL"

#define INI_KYY_VID                  "VID"
#define INI_KYY_PID                  "PID"
#define INI_KYY_POLL_TYPE            "Polltype"
#define INI_KYY_DPAD                 "DPAD"
#define INI_KYY_DIGITAl_LR           "DigitalLR"
#define INI_KYY_MULTI_IN             "MultiIn"
#define INI_KYY_MULTI_IN_VAL         "MultiInValue"

#define INI_KYY_RUMBLE               "Rumble"
#define INI_KYY_RUMBLE_DATA_LEN      "RumbleDataLen"
#define INI_KYY_RUMBLE_DATA_ON       "RumbleDataOn"
#define INI_KYY_RUMBLE_DATA_OFF      "RumbleDataOff"
#define INI_KYY_RUMBLE_TYPE          "RumbleType"
#define INI_KYY_RUMBLE_TRANS_LEN     "RumbleTransferLen"
#define INI_KYY_RUMBLE_TRANS         "RumbleTransfers"

typedef struct Layout
{
	u32 Offset;
	u32 Mask;
} layout;

typedef struct StickLayout
{
	u32 	Offset;
	s8		DeadZone;
	u32		Radius;
} stickLayout;

typedef struct Controller
{
	u32 VID;
	u32 PID;
	u32 Polltype;
	u32 DPAD;
	u32 DPADMask;
	u32 DigitalLR;
	u32 MultiIn;
	u32 MultiInValue;

	layout Power;

	layout A;
	layout B;
	layout X;
	layout Y;
	layout ZL;
	layout Z;

	layout L;
	layout R;
	layout L1; // L1 for WiiStation
	layout R1; // R1 for WiiStation
	layout S;
	layout Select; // Select for WiiStation

	layout Left;
	layout Down;
	layout Right;
	layout Up;

	layout RightUp;
	layout DownRight;
	layout DownLeft;
	layout UpLeft;

	stickLayout StickX;
	stickLayout StickY;
	stickLayout CStickX;
	stickLayout CStickY;
	u32 LAnalog;
	u32 RAnalog;

} controller;

typedef struct Rumble {
	u32 VID;
	u32 PID;

	u32 RumbleType;
	u32 RumbleDataLen;
	u32 RumbleTransfers;
	u32 RumbleTransferLen;
	u8 *RumbleDataOn;
	u8 *RumbleDataOff;
} kernelRumble;

#define HID_RUMBLE_DATA_MAX  64

typedef struct
{
	u32 Enabled;
	u32 Type;           // 1 = interrupt transfer, 0 = control transfer
	u32 DataLen;
	u32 Transfers;
	u32 TransferLen;
	u8  On[HID_RUMBLE_DATA_MAX];
	u8  Off[HID_RUMBLE_DATA_MAX];
} hidRumbleConfig;

// Value of "<EntryName>=" at the start of a line, Index-th comma separated
// field, hexadecimal. 0 when absent.
u32 HIDConfigGetHex(const char *Data, const char *EntryName, u32 Index);

// Parse an ini file (either dialect). Returns 0 if it is not for this
// VID/PID or is invalid. rumble may be NULL.
int HIDConfigParse(const char *Data, u32 DeviceVID, u32 DevicePID, controller *out, hidRumbleConfig *rumble);

// Built-in table lookups. Return 0 when the device is not in the table.
int HIDConfigGetBuiltin(u32 DeviceVID, u32 DevicePID, controller *out, hidRumbleConfig *rumble);

// For pads with a known Home/PS button (DualShock 4, DualSense...): the menu
// moves to that button and Nintendont's Power key (Share) becomes Select.
// Returns 1 when the config was changed.
int HIDConfigUseHomeButton(controller *c);

/* Decoded state of one pad, in the terms of the controller struct:
 * A/B/X/Y are the fields of that name (A=Square, B=Cross, X=Circle,
 * Y=Triangle in WiiStation terms; B, A, X, Y of a Nintendont file). */
#define HID_BTN_LEFT     0x0001
#define HID_BTN_RIGHT    0x0002
#define HID_BTN_DOWN     0x0004
#define HID_BTN_UP       0x0008
#define HID_BTN_A        0x0010
#define HID_BTN_B        0x0020
#define HID_BTN_X        0x0040
#define HID_BTN_Y        0x0080
#define HID_BTN_L        0x0100   /* L / L2 */
#define HID_BTN_R        0x0200   /* R / R2 */
#define HID_BTN_L1       0x0400
#define HID_BTN_R1       0x0800   /* R1, or Z of a Nintendont file */
#define HID_BTN_START    0x1000
#define HID_BTN_SELECT   0x2000
#define HID_BTN_HOME     0x4000   /* "Power" key: PS / Home button */

typedef struct
{
	u32 buttons;        /* HID_BTN_* */
	s8  stickX, stickY;         /* GameCube range, up is positive */
	s8  substickX, substickY;
	u8  triggerL, triggerR;
} hidPadState;

/* GameCube button bits (same values as libogc's PAD_BUTTON_* / PAD_TRIGGER_*) */
#define HID_GC_LEFT      0x0001
#define HID_GC_RIGHT     0x0002
#define HID_GC_DOWN      0x0004
#define HID_GC_UP        0x0008
#define HID_GC_Z         0x0010
#define HID_GC_R         0x0020
#define HID_GC_L         0x0040
#define HID_GC_A         0x0100
#define HID_GC_B         0x0200
#define HID_GC_X         0x0400
#define HID_GC_Y         0x0800
#define HID_GC_START     0x1000

/* Number of pads a device provides (1, or up to 4 for MultiIn adapters). */
u32 HIDConfigPadCount(const controller *c);

/* Byte offset of pad 'chan' in the merged report buffer, or -1. Reports of
 * MultiIn=2/4 devices are stored on 32 byte boundaries, one per pad. */
int HIDConfigPadOffset(const controller *c, u32 chan);

/* Decode pad 'chan' from 'packet' (the merged report buffer). Returns 0 if
 * that pad is not connected (e.g. empty port of a GameCube adapter). */
int HIDConfigDecode(const controller *c, const u8 *packet, u32 chan, hidPadState *out);

/* GameCube buttons for a decoded pad. */
u16 HIDConfigToGameCube(const controller *c, u32 buttons);

// Number of entries in the built-in table (for tests).
u32 HIDConfigBuiltinCount(void);

#ifdef __cplusplus
}
#endif
#endif
