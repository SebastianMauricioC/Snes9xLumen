/****************************************************************************
 * Snes9x RX
 *
 * hidconfig.c
 *
 * USB HID controller configuration: ini parser, built-in table and report
 * decoding. See hidconfig.h. Based on Nintendont's HID code (GPLv2).
 ***************************************************************************/

#include <stdlib.h>
#include <string.h>
#include "hidconfig.h"
#include "hid_controllers.h"

#ifndef offsetof
#define offsetof(type, member) ((size_t)&(((type*)0)->member))
#endif

typedef struct
{
    size_t      offset;     // offset of the layout in struct Controller
    const char *wsKey;      // WiiStation key
    const char *ninKey;     // Nintendont key, used when wsKey is absent
} hidLayoutKey;

static const hidLayoutKey HIDLayoutKeys[] =
{
    { offsetof(controller, Power),  "Power",        "Power" },
    { offsetof(controller, A),      INI_KYY_A,      "B" },     // PSX Square
    { offsetof(controller, B),      INI_KYY_B,      "A" },     // PSX Cross
    { offsetof(controller, X),      INI_KYY_X,      "X" },     // PSX Circle
    { offsetof(controller, Y),      INI_KYY_Y,      "Y" },     // PSX Triangle
    { offsetof(controller, ZL),     INI_KYY_ZL,     "ZL" },
    { offsetof(controller, L),      INI_KYY_L2,     "L" },
    { offsetof(controller, R),      INI_KYY_R2,     "R" },
    { offsetof(controller, L1),     INI_KYY_L1,     NULL },
    { offsetof(controller, R1),     INI_KYY_R1,     "Z" },
    { offsetof(controller, S),      INI_KYY_START,  "S" },
    { offsetof(controller, Select), INI_KYY_SELECT, NULL },
    { offsetof(controller, Left),   INI_KYY_LEFT,   "Left" },
    { offsetof(controller, Down),   INI_KYY_DOWN,   "Down" },
    { offsetof(controller, Right),  INI_KYY_RIGHT,  "Right" },
    { offsetof(controller, Up),     INI_KYY_UP,     "Up" },
};

static const hidLayoutKey HIDDiagonalKeys[] =
{
    { offsetof(controller, RightUp),   INI_KYY_RIGHT_UP,   NULL },
    { offsetof(controller, DownRight), INI_KYY_DOWN_RIGHT, NULL },
    { offsetof(controller, DownLeft),  INI_KYY_DOWN_LEFT,  NULL },
    { offsetof(controller, UpLeft),    INI_KYY_UP_LEFT,    NULL },
};

static const hidLayoutKey HIDStickKeys[] =
{
    { offsetof(controller, StickX),  INI_KYY_STICKX,  NULL },
    { offsetof(controller, StickY),  INI_KYY_STICKY,  NULL },
    { offsetof(controller, CStickX), INI_KYY_CSTICKX, NULL },
    { offsetof(controller, CStickY), INI_KYY_CSTICKY, NULL },
};

#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))

// Find "<EntryName>=" at the start of a line and return the text after '='.
// Anchoring on the start of the line keeps "StickX" from matching "CStickX",
// "Rumble" from matching "RumbleType" and "A" from matching anything else.
static const char *ConfigFindEntry(const char *Data, const char *EntryName)
{
    size_t len = strlen(EntryName);
    const char *str = Data;
    while ((str = strstr(str, EntryName)) != NULL)
    {
        if ((str == Data || str[-1] == '\n') && str[len] == '=')
            return str + len + 1;
        str += len;
    }
    return NULL;
}

static const char *ConfigLineEnd(const char *str)
{
    const char *end = strchr(str, '\n');
    return end ? end : str + strlen(str);
}

// Read the Index-th comma separated number of an entry.
static u32 ConfigGetField(const char *Data, const char *EntryName, u32 Index, int Base)
{
    const char *str = ConfigFindEntry(Data, EntryName);
    if (str == NULL)
        return 0;

    const char *strEnd = ConfigLineEnd(str);
    while (Index--)
    {
        str = memchr(str, ',', strEnd - str);
        if (str == NULL)
            return 0;
        str++;
    }
    return strtoul(str, NULL, Base);
}

u32 HIDConfigGetHex(const char *Data, const char *EntryName, u32 Index)
{
    return ConfigGetField(Data, EntryName, Index, 16);
}

static u32 ConfigGetDec(const char *Data, const char *EntryName, u32 Index)
{
    return ConfigGetField(Data, EntryName, Index, 10);
}

static void ConfigGetLayout(const char *Data, const hidLayoutKey *key, controller *c)
{
    layout *l = (layout*)((u8*)c + key->offset);
    const char *name = key->wsKey;
    if (ConfigFindEntry(Data, name) == NULL && key->ninKey != NULL)
        name = key->ninKey;
    l->Offset = HIDConfigGetHex(Data, name, 0);
    l->Mask   = HIDConfigGetHex(Data, name, 1);
}

static void ConfigGetBytes(const char *Data, const char *EntryName, u8 *Out, u32 Len)
{
    const char *str = ConfigFindEntry(Data, EntryName);
    u32 i;
    if (str == NULL)
        return;
    const char *strEnd = ConfigLineEnd(str);
    for (i = 0; i < Len && str != NULL && str < strEnd; ++i)
    {
        Out[i] = strtoul(str, NULL, 16);
        str = memchr(str, ',', strEnd - str);
        if (str) str++;
    }
}

static void HIDComputeDPADMask(controller *c)
{
    if( c->DPAD &&    //DPAD == 1 and all offsets the same
        c->Left.Offset == c->Down.Offset &&
        c->Left.Offset == c->Right.Offset &&
        c->Left.Offset == c->Up.Offset &&
        c->Left.Offset == c->RightUp.Offset &&
        c->Left.Offset == c->DownRight.Offset &&
        c->Left.Offset == c->DownLeft.Offset &&
        c->Left.Offset == c->UpLeft.Offset )
    {
        c->DPADMask = c->Left.Mask | c->Down.Mask | c->Right.Mask | c->Up.Mask
            | c->RightUp.Mask | c->DownRight.Mask | c->DownLeft.Mask | c->UpLeft.Mask;    //mask is all the used bits ored togather
        if ((c->DPADMask & 0xF0) == 0)    //if hi nibble isnt used
            c->DPADMask = 0x0F;           //use all bits in low nibble
        if ((c->DPADMask & 0x0F) == 0)    //if low nibble isnt used
            c->DPADMask = 0xF0;           //use all bits in hi nibble
    }
    else
        c->DPADMask = 0xFFFF;    //check all the bits
}

static int RumbleValid(u32 DataLen, u32 Transfers, u32 TransferLen)
{
    return DataLen > 0 && DataLen <= HID_RUMBLE_DATA_MAX
        && Transfers > 0 && TransferLen > 0
        && Transfers * TransferLen <= DataLen;
}

int HIDConfigParse(const char *Data, u32 DeviceVID, u32 DevicePID, controller *out, hidRumbleConfig *rumble)
{
    controller c;
    u32 i;
    memset(&c, 0, sizeof(c));
    if (rumble)
        memset(rumble, 0, sizeof(*rumble));

    c.VID = HIDConfigGetHex(Data, INI_KYY_VID, 0);
    c.PID = HIDConfigGetHex(Data, INI_KYY_PID, 0);
    if (c.VID != DeviceVID || c.PID != DevicePID)
        return 0;

    c.DPAD       = HIDConfigGetHex(Data, INI_KYY_DPAD, 0);
    c.DigitalLR  = HIDConfigGetHex(Data, INI_KYY_DIGITAl_LR, 0);
    c.Polltype   = HIDConfigGetHex(Data, INI_KYY_POLL_TYPE, 0);
    c.MultiIn    = HIDConfigGetHex(Data, INI_KYY_MULTI_IN, 0);
    if (c.MultiIn)
        c.MultiInValue = HIDConfigGetHex(Data, INI_KYY_MULTI_IN_VAL, 0);

    if (c.DPAD > 1)
        return 0;   // invalid DPAD value

    for (i = 0; i < ARRAY_COUNT(HIDLayoutKeys); ++i)
        ConfigGetLayout(Data, &HIDLayoutKeys[i], &c);

    if (c.DPAD)
    {
        for (i = 0; i < ARRAY_COUNT(HIDDiagonalKeys); ++i)
            ConfigGetLayout(Data, &HIDDiagonalKeys[i], &c);
    }
    HIDComputeDPADMask(&c);

    for (i = 0; i < ARRAY_COUNT(HIDStickKeys); ++i)
    {
        stickLayout *s = (stickLayout*)((u8*)&c + HIDStickKeys[i].offset);
        s->Offset   = HIDConfigGetHex(Data, HIDStickKeys[i].wsKey, 0);
        s->DeadZone = (s8)HIDConfigGetHex(Data, HIDStickKeys[i].wsKey, 1);
        s->Radius   = ConfigGetDec(Data, HIDStickKeys[i].wsKey, 2);
        if (s->Radius == 0)
            s->Radius = 80;
        s->Radius = (u64)s->Radius * 1280 / (128 - s->DeadZone);    //adjust for DeadZone
    }

    c.LAnalog = HIDConfigGetHex(Data, INI_KYY_LANALOG, 0);
    c.RAnalog = HIDConfigGetHex(Data, INI_KYY_RANALOG, 0);

    if (rumble && HIDConfigGetHex(Data, INI_KYY_RUMBLE, 0))
    {
        rumble->Type        = HIDConfigGetHex(Data, INI_KYY_RUMBLE_TYPE, 0);
        rumble->DataLen     = HIDConfigGetHex(Data, INI_KYY_RUMBLE_DATA_LEN, 0);
        rumble->Transfers   = HIDConfigGetHex(Data, INI_KYY_RUMBLE_TRANS, 0);
        rumble->TransferLen = HIDConfigGetHex(Data, INI_KYY_RUMBLE_TRANS_LEN, 0);
        if (RumbleValid(rumble->DataLen, rumble->Transfers, rumble->TransferLen))
        {
            ConfigGetBytes(Data, INI_KYY_RUMBLE_DATA_ON, rumble->On, rumble->DataLen);
            ConfigGetBytes(Data, INI_KYY_RUMBLE_DATA_OFF, rumble->Off, rumble->DataLen);
            rumble->Enabled = 1;
        }
    }

    memcpy(out, &c, sizeof(c));
    return 1;
}

/* Controllers with a dedicated Home/PS button, at a known place of their
 * report. Nintendont's files put the menu ("Power") on Share / Create, which
 * a SNES game uses as SELECT: for these pads the PS button opens the menu,
 * Share / Create becomes SELECT (so R1 is R) and L1 is L too. */
static const struct
{
    u16 vid, pid;
    u8 shareOffset, shareMask;   /* where Nintendont's Power key is */
    u8 homeOffset, homeMask;     /* the PS button */
    u8 l1Offset, l1Mask;
} homeButtons[] = {
    { 0x054C, 0x05C4, 6, 0x10,  7, 0x01, 6, 0x01 },   /* DualShock 4 v1 */
    { 0x054C, 0x09CC, 6, 0x10,  7, 0x01, 6, 0x01 },   /* DualShock 4 v2 */
    { 0x054C, 0x0CE6, 9, 0x10, 10, 0x01, 9, 0x01 },   /* DualSense */
    { 0x054C, 0x0DF2, 9, 0x10, 10, 0x01, 9, 0x01 },   /* DualSense Edge */
    { 0x2C22, 0x2000, 6, 0x10,  7, 0x01, 6, 0x01 },   /* Qanba Drone (PS4 mode) */
};

int HIDConfigUseHomeButton(controller *c)
{
    u32 i;
    if (c->Select.Mask)
        return 0;   /* the file has its own Select key */
    for (i = 0; i < sizeof(homeButtons) / sizeof(homeButtons[0]); i++)
    {
        if (homeButtons[i].vid != c->VID || homeButtons[i].pid != c->PID)
            continue;
        /* only when Power is still Share / Create (a custom file may differ) */
        if (c->Power.Offset != homeButtons[i].shareOffset || c->Power.Mask != homeButtons[i].shareMask)
            return 0;
        c->Select = c->Power;
        c->Power.Offset = homeButtons[i].homeOffset;
        c->Power.Mask = homeButtons[i].homeMask;
        if (!c->L1.Mask)
        {
            c->L1.Offset = homeButtons[i].l1Offset;
            c->L1.Mask = homeButtons[i].l1Mask;
        }
        return 1;
    }
    return 0;
}

int HIDConfigGetBuiltin(u32 DeviceVID, u32 DevicePID, controller *out, hidRumbleConfig *rumble)
{
    u32 i;
    const controller *c = NULL;

    for (i = 0; i < ARRAY_COUNT(DefControllers); ++i)
    {
        if (DefControllers[i].VID == DeviceVID && DefControllers[i].PID == DevicePID)
        {
            c = &DefControllers[i];
            break;
        }
    }
    if (c == NULL)
        return 0;

    if (out)
        memcpy(out, c, sizeof(controller));

    if (rumble)
    {
        memset(rumble, 0, sizeof(*rumble));
        for (i = 0; i < ARRAY_COUNT(DefRumble); ++i)
        {
            const kernelRumble *r = &DefRumble[i];
            if (r->VID == DeviceVID && r->PID == DevicePID
                && RumbleValid(r->RumbleDataLen, r->RumbleTransfers, r->RumbleTransferLen))
            {
                rumble->Enabled     = 1;
                rumble->Type        = r->RumbleType;
                rumble->DataLen     = r->RumbleDataLen;
                rumble->Transfers   = r->RumbleTransfers;
                rumble->TransferLen = r->RumbleTransferLen;
                memcpy(rumble->On, r->RumbleDataOn, r->RumbleDataLen);
                memcpy(rumble->Off, r->RumbleDataOff, r->RumbleDataLen);
                break;
            }
        }
    }
    return 1;
}

u32 HIDConfigBuiltinCount(void)
{
    return ARRAY_COUNT(DefControllers);
}

/* ------------------------------------------------------------------------
 * Report decoding (Nintendont's PADReadGC.c, one pad at a time)
 * --------------------------------------------------------------------- */

#define TRIGGER_DEADZONE 0x1A

u32 HIDConfigPadCount(const controller *c)
{
    switch (c->MultiIn)
    {
        case 2:
        case 3:
            return 4;
        case 4:
            return (c->MultiInValue >= 1 && c->MultiInValue <= 4) ? c->MultiInValue : 1;
        default:
            return 1;
    }
}

int HIDConfigPadOffset(const controller *c, u32 chan)
{
    if (chan >= HIDConfigPadCount(c))
        return -1;
    switch (c->MultiIn)
    {
        case 2:
        case 4:
            return chan * 32;
        case 3:
            return chan * c->MultiInValue;
        default:
            return 0;
    }
}

static int IsVidPid(const controller *c, u32 vid, u32 pid)
{
    return c->VID == vid && c->PID == pid;
}

static s8 ScaleStick(s8 value, const stickLayout *s)
{
    if (value > s->DeadZone && value > 0)
        return (s8)((double)(value - s->DeadZone) * s->Radius / 1000);
    if (value < -s->DeadZone && value < 0)
        return (s8)((double)(value + s->DeadZone) * s->Radius / 1000);
    return 0;
}

#define PRESSED(l) (p[c->l.Offset] & c->l.Mask)
#define HAT(l)     ((p[c->l.Offset] & c->DPADMask) == c->l.Mask)

int HIDConfigDecode(const controller *c, const u8 *packet, u32 chan, hidPadState *out)
{
    int offset = HIDConfigPadOffset(c, chan);
    const u8 *p;
    u32 button = 0;
    s8 stickX, stickY, substickX, substickY;

    memset(out, 0, sizeof(*out));
    if (offset < 0)
        return 0;
    p = packet + offset;

    if (c->MultiIn == 3 && IsVidPid(c, 0x057E, 0x0337))    // Wii U GameCube adapter
    {
        // 0x04=port powered 0x10=normal controller 0x22=wavebird communicating
        if (((p[1] & 0x10) == 0) && ((p[1] & 0x22) != 0x22))
            return 0;
    }
    if ((c->MultiIn == 2 || c->MultiIn == 4) && p[0] != chan + 1)
        return 0;   // no report from this pad yet

    /* buttons */
    if (c->DPAD == 0)
    {
        if (PRESSED(Left))  button |= HID_BTN_LEFT;
        if (PRESSED(Right)) button |= HID_BTN_RIGHT;
        if (PRESSED(Down))  button |= HID_BTN_DOWN;
        if (PRESSED(Up))    button |= HID_BTN_UP;
    }
    else
    {
        if (HAT(Up)    || HAT(UpLeft)    || HAT(RightUp))   button |= HID_BTN_UP;
        if (HAT(Right) || HAT(DownRight) || HAT(RightUp))   button |= HID_BTN_RIGHT;
        if (HAT(Down)  || HAT(DownRight) || HAT(DownLeft))  button |= HID_BTN_DOWN;
        if (HAT(Left)  || HAT(DownLeft)  || HAT(UpLeft))    button |= HID_BTN_LEFT;
    }
    if (PRESSED(A)) button |= HID_BTN_A;
    if (PRESSED(B)) button |= HID_BTN_B;
    if (PRESSED(X)) button |= HID_BTN_X;
    if (PRESSED(Y)) button |= HID_BTN_Y;

    if (c->DigitalLR == 1)    // digital trigger buttons only
    {
        if (!PRESSED(ZL))     // ZL acts as shift for half pressed
        {
            if (PRESSED(L))  button |= HID_BTN_L;
            if (PRESSED(R))  button |= HID_BTN_R;
            if (PRESSED(L1)) button |= HID_BTN_L1;
            if (PRESSED(R1)) button |= HID_BTN_R1;
        }
    }
    else if (c->DigitalLR == 2 && IsVidPid(c, 0x0925, 0x03E8))    // Mayflash Classic Controller Pro adapter
    {
        if ((p[c->L.Offset] & 0x7C) >= c->L.Mask)   button |= HID_BTN_L;
        if ((p[c->R.Offset] & 0x0F) >= c->R.Mask)   button |= HID_BTN_R;
        if (c->L1.Mask && (p[c->L1.Offset] & 0x7C) >= c->L1.Mask) button |= HID_BTN_L1;
        if (c->R1.Mask && (p[c->R1.Offset] & 0x0F) >= c->R1.Mask) button |= HID_BTN_R1;
    }
    else
    {
        if (PRESSED(L))  button |= HID_BTN_L;
        if (PRESSED(R))  button |= HID_BTN_R;
        if (PRESSED(L1)) button |= HID_BTN_L1;
        if (PRESSED(R1)) button |= HID_BTN_R1;
    }
    if (PRESSED(S))      button |= HID_BTN_START;
    if (PRESSED(Select)) button |= HID_BTN_SELECT;
    if (c->Power.Mask && (p[c->Power.Offset] & c->Power.Mask) == c->Power.Mask)
        button |= HID_BTN_HOME;   /* all Power bits, as Nintendont */
    out->buttons = button;

    /* sticks */
    if (IsVidPid(c, 0x044F, 0xB303) || IsVidPid(c, 0x044F, 0xB315))    // Thrustmaster Firestorm Dual Analog 2 / Dual Analog 4
    {
        stickX    = p[c->StickX.Offset];
        stickY    = -1 - p[c->StickY.Offset];
        substickX = p[c->CStickX.Offset];
        substickY = 127 - p[c->CStickY.Offset];
    }
    else if (IsVidPid(c, 0x0926, 0x2526))    // Mayflash 3 in 1 Magic Joy Box
    {
        stickX = p[c->StickX.Offset] - 128;
        stickY = 127 - p[c->StickY.Offset];
        if (p[c->CStickX.Offset] < 0x80)
            substickX = (p[c->CStickX.Offset] * 2) - 128;
        else if (p[c->CStickX.Offset] < 0xD0)
            substickX = (s8)0xFE;
        else
            substickX = 0;
        substickY = 127 - ((p[c->CStickY.Offset] - 128) * 4);
    }
    else if (IsVidPid(c, 0x045E, 0x001B))    // Microsoft Sidewinder Force Feedback 2
    {
        stickX    = ((p[c->StickX.Offset] & 0xFC) >> 2) | ((p[2] & 0x03) << 6);
        stickY    = -1 - (((p[c->StickY.Offset] & 0xFC) >> 2) | ((p[4] & 0x03) << 6));
        substickX = p[c->CStickX.Offset] * 4;
        substickY = 127 - (p[c->CStickY.Offset] * 2);
    }
    else if (IsVidPid(c, 0x0925, 0x03E8))    // Mayflash Classic Controller Pro adapter
    {
        stickX    = ((p[c->StickX.Offset] & 0x3F) << 2) - 128;
        stickY    = 127 - ((((p[c->StickY.Offset] & 0x0F) << 2) | ((p[3] & 0xC0) >> 6)) << 2);
        substickX = ((p[c->CStickX.Offset] & 0x1F) << 3) - 128;
        substickY = 127 - ((((p[c->CStickY.Offset] & 0x03) << 3) | ((p[5] & 0xE0) >> 5)) << 3);
    }
    else if (IsVidPid(c, 0x057E, 0x0337))    // Wii U GameCube adapter: Y already points up
    {
        stickX    = p[c->StickX.Offset] - 128;
        stickY    = p[c->StickY.Offset] - 128;
        substickX = p[c->CStickX.Offset] - 128;
        substickY = p[c->CStickY.Offset] - 128;
    }
    else    // standard sticks
    {
        stickX    = p[c->StickX.Offset] - 128;
        stickY    = 127 - p[c->StickY.Offset];
        substickX = p[c->CStickX.Offset] - 128;
        substickY = 127 - p[c->CStickY.Offset];
    }
    out->stickX    = ScaleStick(stickX, &c->StickX);
    out->stickY    = ScaleStick(stickY, &c->StickY);
    out->substickX = ScaleStick(substickX, &c->CStickX);
    out->substickY = ScaleStick(substickY, &c->CStickY);

    /* triggers */
    if (c->DigitalLR == 1)
    {
        u8 level = PRESSED(ZL) ? 0x7F : 0xFF;
        out->triggerL = PRESSED(L) ? level : 0;
        out->triggerR = PRESSED(R) ? level : 0;
    }
    else
    {
        u8 l, r;
        if (IsVidPid(c, 0x0926, 0x2526) || IsVidPid(c, 0x2006, 0x0118))    // Mayflash 3 in 1 / Trio Linker Plus
        {
            l = p[c->LAnalog] & 0xF0;
            r = (p[c->RAnalog] & 0x0F) * 16;
            if (button & HID_BTN_L) l = 255;
            if (button & HID_BTN_R) r = 255;
        }
        else if (IsVidPid(c, 0x0925, 0x03E8))    // Mayflash Classic Controller Pro adapter
        {
            l = ((p[c->LAnalog] & 0x7C) >> 2) << 3;
            r = (((p[c->RAnalog] & 0x0F) << 1) | ((p[6] & 0x80) >> 7)) << 3;
        }
        else if (c->LAnalog == 0 && c->RAnalog == 0)    // no analog triggers in the config
        {
            l = (button & HID_BTN_L) ? 255 : 0;
            r = (button & HID_BTN_R) ? 255 : 0;
        }
        else
        {
            l = p[c->LAnalog];
            r = p[c->RAnalog];
        }
        out->triggerL = (l > TRIGGER_DEADZONE) ? (u8)((l - TRIGGER_DEADZONE) * 1.11f) : 0;
        out->triggerR = (r > TRIGGER_DEADZONE) ? (u8)((r - TRIGGER_DEADZONE) * 1.11f) : 0;
    }
    return 1;
}

#undef PRESSED
#undef HAT

u16 HIDConfigToGameCube(const controller *c, u32 b)
{
    u16 gc = 0;
    /* A Nintendont file has no Select: its Z (kept in R1) is the GameCube Z
     * button, which Snes9x RX uses as Select. With a Select key, R1 is R. */
    int hasSelect = c->Select.Mask != 0;

    if (b & HID_BTN_LEFT)  gc |= HID_GC_LEFT;
    if (b & HID_BTN_RIGHT) gc |= HID_GC_RIGHT;
    if (b & HID_BTN_DOWN)  gc |= HID_GC_DOWN;
    if (b & HID_BTN_UP)    gc |= HID_GC_UP;
    if (b & HID_BTN_B)     gc |= HID_GC_A;     /* Nintendont A / Cross */
    if (b & HID_BTN_A)     gc |= HID_GC_B;     /* Nintendont B / Square */
    if (b & HID_BTN_X)     gc |= HID_GC_X;
    if (b & HID_BTN_Y)     gc |= HID_GC_Y;
    if (b & (HID_BTN_L | HID_BTN_L1)) gc |= HID_GC_L;
    if (b & HID_BTN_R)     gc |= HID_GC_R;
    if (b & HID_BTN_START) gc |= HID_GC_START;
    if (hasSelect)
    {
        if (b & HID_BTN_R1)     gc |= HID_GC_R;
        if (b & HID_BTN_SELECT) gc |= HID_GC_Z;
    }
    else if (b & HID_BTN_R1)
        gc |= HID_GC_Z;
    return gc;
}
