/*
 * Host test for the USB HID controller support (source/utils/hidconfig.c).
 *
 * From the repository root:
 *   gcc -DHID_CONFIG_HOST_TEST -Isource/utils -o test_hidconfig host_tests/test_hidconfig.c source/utils/hidconfig.c
 *   ./test_hidconfig controllers
 *
 * Checks that every shipped ini parses to exactly its built-in entry, and
 * decodes synthetic reports of real devices into GameCube buttons.
 */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hidconfig.h"

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(n + 1);
    if (fread(buf, 1, n, f) != (size_t)n) n = 0;
    buf[n] = 0;
    fclose(f);
    return buf;
}

static void test_shipped(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    int files = 0;
    CHECK(d != NULL, "cannot open %s", dir);
    if (!d) return;
    while ((e = readdir(d)) != NULL)
    {
        size_t n = strlen(e->d_name);
        if (n < 5 || strcmp(e->d_name + n - 4, ".ini")) continue;
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        char *data = read_file(path);
        unsigned vid = HIDConfigGetHex(data, "VID", 0), pid = HIDConfigGetHex(data, "PID", 0);
        char expect[16];
        snprintf(expect, sizeof(expect), "%04X_%04X.ini", vid, pid);
        CHECK(!strcmp(expect, e->d_name), "%s: name does not match VID/PID", e->d_name);
        controller a, b;
        CHECK(HIDConfigParse(data, vid, pid, &a, NULL), "%s: does not parse", e->d_name);
        CHECK(HIDConfigGetBuiltin(vid, pid, &b, NULL), "%s: not built in", e->d_name);
        CHECK(!memcmp(&a, &b, sizeof(a)), "%s: built-in entry differs from the ini", e->d_name);
        CHECK(a.B.Mask && a.S.Mask, "%s: no A (Cross) or Start", e->d_name);
        free(data);
        files++;
    }
    closedir(d);
    CHECK((unsigned)files == HIDConfigBuiltinCount(), "table has %u entries, %d files", HIDConfigBuiltinCount(), files);
    printf("shipped configs: %d\n", files);
}

static u16 decode(u32 vid, u32 pid, const u8 *pkt, u32 chan, hidPadState *st, int *present)
{
    controller c;
    hidPadState tmp;
    if (!st) st = &tmp;
    CHECK(HIDConfigGetBuiltin(vid, pid, &c, NULL), "%04X_%04X not built in", vid, pid);
    *present = HIDConfigDecode(&c, pkt, chan, st);
    return HIDConfigToGameCube(&c, st->buttons);
}

static void test_dualsense(void)
{
    /* DualSense USB report 0x01, Nintendont layout: A=8,40 B=8,20 X=8,80 Y=8,10 Z=9,02 L=9,04 R=9,08 S=9,20 */
    u8 p[128] = { 0x01, 0x80, 0x80, 0x80, 0x80, 0, 0, 0, 0x08 /* hat neutral */ };
    int present;
    hidPadState st;
    CHECK(decode(0x054C, 0x0CE6, p, 0, &st, &present) == 0 && present, "idle DualSense has no buttons");
    CHECK(st.stickX == 0 && st.stickY == 0, "centred sticks (%d,%d)", st.stickX, st.stickY);

    p[8] = 0x08 | 0x40;
    CHECK(decode(0x054C, 0x0CE6, p, 0, NULL, &present) == HID_GC_A, "Nintendont A (0x40) -> GameCube A");
    p[8] = 0x08 | 0x20;
    CHECK(decode(0x054C, 0x0CE6, p, 0, NULL, &present) == HID_GC_B, "Nintendont B (0x20) -> GameCube B");
    p[8] = 0x08; p[9] = 0x02;
    CHECK(decode(0x054C, 0x0CE6, p, 0, NULL, &present) == HID_GC_Z, "Z -> GameCube Z (Snes9x Select)");
    p[9] = 0x20;
    CHECK(decode(0x054C, 0x0CE6, p, 0, NULL, &present) == HID_GC_START, "S -> Start");
    p[9] = 0; p[8] = 0x02;   /* hat right */
    CHECK(decode(0x054C, 0x0CE6, p, 0, NULL, &present) == HID_GC_RIGHT, "hat 2 -> right");
    p[8] = 0x07;             /* hat up-left */
    CHECK(decode(0x054C, 0x0CE6, p, 0, NULL, &present) == (HID_GC_UP | HID_GC_LEFT), "hat 7 -> up+left");
    p[8] = 0x08; p[1] = 0xFF; p[2] = 0x00;   /* stick right and up */
    decode(0x054C, 0x0CE6, p, 0, &st, &present);
    CHECK(st.stickX > 90 && st.stickY > 90, "stick right/up gives positive GameCube values (%d,%d)", st.stickX, st.stickY);
    p[1] = p[2] = 0x80; p[6] = 0xFF;          /* R2 fully pressed */
    decode(0x054C, 0x0CE6, p, 0, &st, &present);
    CHECK(st.triggerR > 200 && st.triggerL == 0, "analog R trigger (%d)", st.triggerR);
}

static void test_gc_adapter(void)
{
    /* Wii U GameCube adapter: 0x21, then 9 bytes per port; status 0x10 = pad connected */
    u8 p[128];
    memset(p, 0, sizeof(p));
    p[0] = 0x21;
    for (int port = 0; port < 4; port++)
    {
        u8 *q = p + 9 * port;   /* offsets in the ini are relative to each block */
        q[4] = q[5] = q[6] = q[7] = 0x80;   /* sticks centred */
    }
    p[9 * 1 + 1] = 0x14;    /* port 2 connected and powered */
    p[9 * 1 + 2] = 0x01;    /* A */
    int present;
    decode(0x057E, 0x0337, p, 0, NULL, &present);
    CHECK(!present, "empty port 1 is not a pad");
    CHECK(decode(0x057E, 0x0337, p, 1, NULL, &present) == HID_GC_A && present, "port 2 A");
    p[9 * 3 + 1] = 0x22;    /* port 4: WaveBird */
    p[9 * 3 + 3] = 0x01;    /* Start */
    CHECK(decode(0x057E, 0x0337, p, 3, NULL, &present) == HID_GC_START && present, "port 4 WaveBird Start");
    controller c;
    HIDConfigGetBuiltin(0x057E, 0x0337, &c, NULL);
    CHECK(HIDConfigPadCount(&c) == 4, "adapter has 4 pads");
}

static void test_splitter(void)
{
    /* PSX/PS2 splitter, MultiIn=4: one report per pad, stored on 32 byte boundaries */
    u8 p[128];
    memset(p, 0, sizeof(p));
    int present;
    decode(0x0925, 0x8866, p, 1, NULL, &present);
    CHECK(!present, "no report from pad 2 yet");
    p[32] = 2;              /* report of pad 2 */
    p[32 + 3] = p[32 + 4] = p[32 + 5] = p[32 + 6] = 0x80;
    p[32 + 2] = 0x80;       /* hat neutral (high nibble) */
    p[32 + 1] = 0x04;       /* Nintendont A */
    CHECK(decode(0x0925, 0x8866, p, 1, NULL, &present) == HID_GC_A && present, "splitter pad 2 A");
    controller c;
    HIDConfigGetBuiltin(0x0925, 0x8866, &c, NULL);
    CHECK(HIDConfigPadCount(&c) == 2, "splitter has 2 pads");
}

static void test_wiistation_format(void)
{
    /* A WiiStation-format file maps like Nintendont maps a PlayStation pad */
    const char *ini = "VID=1234\nPID=5678\nPolltype=1\nDPAD=0\n"
                      "KeyA=1,01\nKeyB=1,02\nKeyX=1,04\nKeyY=1,08\nKeyL1=1,10\nKeyR1=1,20\nKeyL2=1,40\nKeyR2=1,80\n"
                      "KeySelect=2,01\nKeyStart=2,02\nKeyUp=3,01\nKeyDown=3,02\nKeyLeft=3,04\nKeyRight=3,08\n"
                      "StickX=4\nStickY=5\nCStickX=6\nCStickY=7\n";
    controller c;
    hidPadState st;
    u8 p[128] = { 0 };
    p[4] = p[5] = p[6] = p[7] = 0x80;
    CHECK(HIDConfigParse(ini, 0x1234, 0x5678, &c, NULL), "WiiStation-format file parses");
    p[1] = 0x02;    /* Cross */
    HIDConfigDecode(&c, p, 0, &st);
    CHECK(HIDConfigToGameCube(&c, st.buttons) == HID_GC_A, "Cross -> A");
    p[1] = 0x01;    /* Square */
    HIDConfigDecode(&c, p, 0, &st);
    CHECK(HIDConfigToGameCube(&c, st.buttons) == HID_GC_B, "Square -> B");
    p[1] = 0x10 | 0x20;   /* L1 + R1 */
    HIDConfigDecode(&c, p, 0, &st);
    CHECK(HIDConfigToGameCube(&c, st.buttons) == (HID_GC_L | HID_GC_R), "L1/R1 -> L/R when Select exists");
    p[1] = 0; p[2] = 0x01;   /* Select */
    HIDConfigDecode(&c, p, 0, &st);
    CHECK(HIDConfigToGameCube(&c, st.buttons) == HID_GC_Z, "Select -> Z");
}

int main(int argc, char **argv)
{
    test_dualsense();
    test_gc_adapter();
    test_splitter();
    test_wiistation_format();
    if (argc > 1) test_shipped(argv[1]);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
