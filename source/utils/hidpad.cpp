/****************************************************************************
 * Snes9x RX
 *
 * hidpad.cpp
 *
 * Generic USB HID controllers, the way Nintendont supports them.
 *
 * - A controller is recognised by its USB VID/PID. Its layout comes from an
 *   ini file (first match wins):
 *     {sd,usb}:/Snes9xRX/controllers/VID_PID.ini
 *     {sd,usb}:/controllers/VID_PID.ini         (Nintendont's folder)
 *     {sd,usb}:/controller.ini[.ini]            (Nintendont's single file)
 *   or from the built-in table (hid_controllers.h, Nintendont's list).
 * - Up to 4 pads: several controllers (one per USB port or through a hub)
 *   and multi-port adapters (Wii U GameCube adapter, PSX/PS2 splitters).
 *   Players are given in the order the pads are found.
 * - Controllers that already have their own driver in Snes9x RX are left
 *   to it (see ownDriver below).
 * - Everything (USB, ini files, decoding) runs in its own thread with a
 *   64 KB stack, so UpdatePads() (on the GUI thread) only copies the
 *   results: no file or USB work on the GUI thread's stack.
 *   The stack is a static array, like the video thread's: with a NULL
 *   stack, libogc 2.3.1 takes it from its small kernel heap and 64 KB
 *   breaks the app at boot (reproduced in Dolphin).
 ***************************************************************************/

#ifdef HW_RVL

#include <gccore.h>
#include <ogc/usb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hidpad.h"
#include "hidconfig.h"
#include "../snes9xrx.h"
#include "../fileop.h"

#define MAX_DEVICES      4
#define MAX_PLAYERS      4
#define PACKET_SIZE      128
#define CONFIG_MAX_SIZE  (32 * 1024)
#define POLL_US          2000    // thread interval: takes reports, queues reads, decodes (500 Hz)
#define SCAN_INTERVAL    1000    // polls between looks for new controllers (2 s)
#define MAX_REJECTED     16
#define THREAD_STACK     (64 * 1024)
#define THREAD_PRIORITY  50

// The decoder speaks libogc's GameCube button values.
static_assert(HID_GC_A == PAD_BUTTON_A && HID_GC_B == PAD_BUTTON_B && HID_GC_X == PAD_BUTTON_X &&
	HID_GC_Y == PAD_BUTTON_Y && HID_GC_Z == PAD_TRIGGER_Z && HID_GC_L == PAD_TRIGGER_L && HID_GC_R == PAD_TRIGGER_R &&
	HID_GC_START == PAD_BUTTON_START && HID_GC_UP == PAD_BUTTON_UP && HID_GC_DOWN == PAD_BUTTON_DOWN &&
	HID_GC_LEFT == PAD_BUTTON_LEFT && HID_GC_RIGHT == PAD_BUTTON_RIGHT, "GameCube button values");

enum { SLOT_FREE = 0, SLOT_OPEN, SLOT_REMOVED };

typedef struct
{
	volatile int state;
	volatile bool reading;      // a read is queued in IOS
	volatile bool readDone;     // set by the callback, handled by the thread
	volatile s32 readResult;
	s32 fd;
	s32 deviceId;
	u16 vid, pid;
	u8 epIn, epOut;
	u16 packetSize;
	bool fromFile;
	int removedFrames;
	controller cfg;
	u8 data[PACKET_SIZE];       // latest report(s), see HIDConfigPadOffset()
} HIDSlot;

static HIDSlot slots[MAX_DEVICES];
static u8 rxbuf[MAX_DEVICES][PACKET_SIZE] ATTRIBUTE_ALIGN(32);   // written by IOS
static u8 outbuf[32] ATTRIBUTE_ALIGN(32);

// Published state, read by UpdatePads() under the mutex.
static HIDPadGC players[MAX_PLAYERS];
static bool playerUsed[MAX_PLAYERS];

static lwp_t hidThread = LWP_THREAD_NULL;
static mutex_t hidMutex = LWP_MUTEX_NULL;
static volatile bool hidRunning = false;
static u8 hidStack[THREAD_STACK] ATTRIBUTE_ALIGN(32);

static s32 rejected[MAX_REJECTED];   // devices with no configuration
static int numRejected = 0;
static int scanCountdown = 0;
static bool replug = false;

/* ------------------------------------------------------------------------ */

static bool ownDriver(u16 vid, u16 pid)
{
	static const u16 ids[][2] =
	{
		{ 0x0403, 0x97C1 },     // Retrode (retrode.c)
		{ 0x045E, 0x028E },     // Xbox 360 controller (xbox360.c)
		{ 0x054C, 0x05C4 },     // Speedlink Hornet (hornet.c), same IDs as the first DualShock 4
		{ 0x054C, 0x0268 },     // DualShock 3 (SickSaxis)
		{ 0x0E8F, 0x3013 },     // Mayflash PC044 (mayflash.c)
		{ 0x2F24, 0x00F1 },     // Mayflash MF105 (mayflash.c)
	};
	for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
		if (ids[i][0] == vid && ids[i][1] == pid)
			return true;
	return false;
}

static bool loadConfigFile(u16 vid, u16 pid, controller *cfg)
{
	static const char *const patterns[] =
	{
		"%s:/" APPFOLDER "/controllers/%04X_%04X.ini",
		"%s:/controllers/%04X_%04X.ini",
		"%s:/controller.ini",
		"%s:/controller.ini.ini",
	};
	static const char *const devices[] = { "sd", "usb" };
	const int deviceIds[] = { DEVICE_SD, DEVICE_USB };
	bool found = false;

	char *buf = (char *)malloc(CONFIG_MAX_SIZE);
	if (!buf)
		return false;

	for (unsigned p = 0; p < sizeof(patterns) / sizeof(patterns[0]) && !found; p++)
	{
		for (int d = 0; d < 2 && !found; d++)
		{
			if (!isMounted[deviceIds[d]])
				continue;
			char path[64];
			snprintf(path, sizeof(path), patterns[p], devices[d], vid, pid);
			FILE *f = fopen(path, "rb");
			if (!f)
				continue;
			size_t len = fread(buf, 1, CONFIG_MAX_SIZE - 1, f);
			fclose(f);
			buf[len] = 0;
			// Only a file for this very controller is used.
			found = HIDConfigParse(buf, vid, pid, cfg, NULL);
		}
	}
	free(buf);
	return found;
}

static bool findEndpoints(s32 fd, HIDSlot *s)
{
	usb_devdesc desc;
	if (USB_GetDescriptors(fd, &desc) < 0)
		return false;

	s->epIn = 0;
	s->epOut = 0;
	s->packetSize = 0;
	for (int c = 0; c < desc.bNumConfigurations && !s->epIn; c++)
	{
		usb_configurationdesc *config = &desc.configurations[c];
		for (int i = 0; i < config->bNumInterfaces && !s->epIn; i++)
		{
			usb_interfacedesc *intf = &config->interfaces[i];
			if (intf->bInterfaceClass != USB_CLASS_HID)
				continue;
			for (int e = 0; e < intf->bNumEndpoints; e++)
			{
				usb_endpointdesc *ep = &intf->endpoints[e];
				if ((ep->bmAttributes & 0x03) != USB_ENDPOINT_INTERRUPT)
					continue;
				if (ep->bEndpointAddress & USB_ENDPOINT_IN)
				{
					if (!s->epIn)
					{
						s->epIn = ep->bEndpointAddress;
						s->packetSize = ep->wMaxPacketSize;
					}
				}
				else if (!s->epOut)
					s->epOut = ep->bEndpointAddress;
			}
		}
	}
	USB_FreeDescriptors(&desc);

	if (s->packetSize == 0 || s->packetSize > PACKET_SIZE)
		s->packetSize = PACKET_SIZE;
	return s->epIn != 0 || s->cfg.Polltype == 0;
}

/* ------------------------------------------------------------------------
 * Reading (callbacks run outside the main thread)
 * --------------------------------------------------------------------- */

static s32 readCallback(s32 result, void *usrdata);

static s32 startRead(HIDSlot *s)
{
	int idx = s - slots;
	if (s->cfg.Polltype == 0)    // reports by control transfer (PS3 style)
		return USB_ReadCtrlMsgAsync(s->fd, 0xA1, 0x01, (0x01 << 8) | 0x01, 0, 64, rxbuf[idx], readCallback, s);
	return USB_ReadIntrMsgAsync(s->fd, s->epIn, s->packetSize, rxbuf[idx], readCallback, s);
}

static void storeReport(HIDSlot *s, const u8 *rx, int len)
{
	const controller *c = &s->cfg;
	int n;

	if (len > PACKET_SIZE)
		len = PACKET_SIZE;

	switch (c->MultiIn)
	{
		case 1:     // only reports whose first byte is MultiInValue
			if (rx[0] != c->MultiInValue)
				return;
			memcpy(s->data, rx, len);
			break;
		case 2:     // first byte is the controller number
		case 4:     // one report per controller, first byte = number from 1
			n = rx[0];
			if (n < 1 || n > 4 || (c->MultiIn == 2 && n < (int)c->MultiInValue) ||
				(c->MultiIn == 4 && n > (int)c->MultiInValue))
				return;
			memcpy(s->data + 32 * (n - 1), rx, len > 32 ? 32 : len);
			break;
		default:    // 0, 3: the whole report
			memcpy(s->data, rx, len);
			break;
	}
}

// Runs in IPC callback context: only plain stores here. No USB/IOS calls,
// no allocation, no locks: the thread copies the report and queues the
// next read (see pollDevices).
static s32 readCallback(s32 result, void *usrdata)
{
	HIDSlot *s = (HIDSlot *)usrdata;
	s->readResult = result;
	s->readDone = true;
	return 0;
}

static s32 removalCallback(s32 result, void *usrdata)
{
	HIDSlot *s = (HIDSlot *)usrdata;
	s->state = SLOT_REMOVED;
	return 0;
}

/* ------------------------------------------------------------------------ */

static bool isRejected(s32 deviceId)
{
	for (int i = 0; i < numRejected; i++)
		if (rejected[i] == deviceId)
			return true;
	return false;
}

static bool isOpen(s32 deviceId)
{
	for (int i = 0; i < MAX_DEVICES; i++)
		if (slots[i].state != SLOT_FREE && slots[i].deviceId == deviceId)
			return true;
	return false;
}

static void openDevice(const usb_device_entry *e)
{
	HIDSlot *s = NULL;
	for (int i = 0; i < MAX_DEVICES && !s; i++)
		if (slots[i].state == SLOT_FREE)
			s = &slots[i];
	if (!s)
		return;

	memset(s, 0, sizeof(*s));
	s->fromFile = loadConfigFile(e->vid, e->pid, &s->cfg);
	if (!s->fromFile && !HIDConfigGetBuiltin(e->vid, e->pid, &s->cfg, NULL))
	{
		if (numRejected < MAX_REJECTED)
			rejected[numRejected++] = e->device_id;
		return;
	}
	HIDConfigUseHomeButton(&s->cfg);   // PS button: menu, Share: Select

	s32 fd;
	if (USB_OpenDevice(e->device_id, e->vid, e->pid, &fd) < 0)
		return;
	if (!findEndpoints(fd, s))
	{
		// Same as the other drivers: the controller has to be plugged in again.
		replug = true;
		USB_CloseDevice(&fd);
		if (numRejected < MAX_REJECTED)
			rejected[numRejected++] = e->device_id;
		return;
	}
	replug = false;

	s->fd = fd;
	s->deviceId = e->device_id;
	s->vid = e->vid;
	s->pid = e->pid;

	if (e->vid == 0x057E && e->pid == 0x0337 && s->epOut)    // Wii U GameCube adapter: start polling
	{
		outbuf[0] = 0x13;
		USB_WriteIntrMsg(fd, s->epOut, 1, outbuf);
	}

	s->state = SLOT_OPEN;
	USB_DeviceRemovalNotifyAsync(fd, removalCallback, s);
	// the first read is queued by pollDevices()
}

static void scanDevices(void)
{
	usb_device_entry list[16];
	u8 count = 0;
	if (USB_GetDeviceList(list, 16, USB_CLASS_HID, &count) < 0)
		return;

	// Forget rejected devices that are gone, so they are tried again if replugged.
	int kept = 0;
	for (int r = 0; r < numRejected; r++)
		for (int i = 0; i < count; i++)
			if (list[i].device_id == rejected[r])
			{
				rejected[kept++] = rejected[r];
				break;
			}
	numRejected = kept;

	for (int i = 0; i < count; i++)
	{
		const usb_device_entry *e = &list[i];
		if (e->vid == 0 || ownDriver(e->vid, e->pid) || isOpen(e->device_id) || isRejected(e->device_id))
			continue;
		openDevice(e);
	}
}

// One poll of the thread: device housekeeping, new devices, decoding.
static void pollDevices(void)
{
	for (int i = 0; i < MAX_DEVICES; i++)
	{
		HIDSlot *s = &slots[i];

		// A read finished: IOS no longer writes rxbuf, take the report.
		if (s->reading && s->readDone)
		{
			s->readDone = false;
			s->reading = false;
			if (s->state == SLOT_OPEN && s->readResult > 0)
				storeReport(s, rxbuf[i], s->readResult);
		}

		if (s->state == SLOT_REMOVED)
		{
			// Release unplugged controllers once their last read has finished.
			if (!s->reading || ++s->removedFrames > 2000)
			{
				s->state = SLOT_FREE;
				scanCountdown = 0;
			}
		}
		else if (s->state == SLOT_OPEN && !s->reading)
		{
			// queue the next read
			s->readDone = false;
			s->reading = true;
			if (startRead(s) < 0)
				s->reading = false;
		}
	}

	if (--scanCountdown <= 0)
	{
		scanCountdown = SCAN_INTERVAL;
		scanDevices();
	}

	// Players in the order the pads were found.
	HIDPadGC newPlayers[MAX_PLAYERS];
	bool newUsed[MAX_PLAYERS];
	memset(newPlayers, 0, sizeof(newPlayers));
	memset(newUsed, 0, sizeof(newUsed));
	int player = 0;
	for (int i = 0; i < MAX_DEVICES && player < MAX_PLAYERS; i++)
	{
		HIDSlot *s = &slots[i];
		if (s->state != SLOT_OPEN)
			continue;
		u8 data[PACKET_SIZE];
		memcpy(data, s->data, sizeof(data));
		u32 pads = HIDConfigPadCount(&s->cfg);
		for (u32 chan = 0; chan < pads && player < MAX_PLAYERS; chan++)
		{
			hidPadState st;
			if (!HIDConfigDecode(&s->cfg, data, chan, &st))
			{
				// Empty port of an adapter: it keeps its player, like on
				// a GameCube (port 2 is always player 2).
				player++;
				continue;
			}
			HIDPadGC *p = &newPlayers[player];
			p->buttons = HIDConfigToGameCube(&s->cfg, st.buttons);
			p->stickX = st.stickX;
			p->stickY = st.stickY;
			p->substickX = st.substickX;
			p->substickY = st.substickY;
			p->triggerL = st.triggerL;
			p->triggerR = st.triggerR;
			p->home = (st.buttons & HID_BTN_HOME) != 0;
			newUsed[player] = true;
			player++;
		}
	}

	LWP_MutexLock(hidMutex);
	memcpy(players, newPlayers, sizeof(players));
	memcpy(playerUsed, newUsed, sizeof(playerUsed));
	LWP_MutexUnlock(hidMutex);
}

static void *hidThreadMain(void *arg)
{
	while (hidRunning)
	{
		pollDevices();
		usleep(POLL_US);
	}
	return NULL;
}

void HIDPad_ScanPads(void)
{
	if (hidThread != LWP_THREAD_NULL)
		return;
	if (LWP_MutexInit(&hidMutex, false) < 0)
		return;
	hidRunning = true;
	if (LWP_CreateThread(&hidThread, hidThreadMain, NULL, hidStack, THREAD_STACK, THREAD_PRIORITY) < 0)
	{
		hidRunning = false;
		hidThread = LWP_THREAD_NULL;
		LWP_MutexDestroy(hidMutex);
		hidMutex = LWP_MUTEX_NULL;
	}
}

void HIDPad_Shutdown(void)
{
	if (hidThread == LWP_THREAD_NULL)
		return;
	hidRunning = false;
	LWP_JoinThread(hidThread, NULL);
	hidThread = LWP_THREAD_NULL;

	for (int i = 0; i < MAX_DEVICES; i++)
	{
		HIDSlot *s = &slots[i];
		if (s->state == SLOT_OPEN)
		{
			s->state = SLOT_REMOVED;    // pending reads stop in their callback
			USB_CloseDevice(&s->fd);
		}
		s->state = SLOT_FREE;
	}

	LWP_MutexLock(hidMutex);
	memset(playerUsed, 0, sizeof(playerUsed));
	LWP_MutexUnlock(hidMutex);
}

bool HIDPad_Read(int chan, HIDPadGC *out)
{
	bool used;
	if (chan < 0 || chan >= MAX_PLAYERS || hidMutex == LWP_MUTEX_NULL)
		return false;
	LWP_MutexLock(hidMutex);
	used = playerUsed[chan];
	if (used)
		*out = players[chan];
	LWP_MutexUnlock(hidMutex);
	return used;
}

const char *HIDPad_Status(void)
{
	static char status[32];
	int devices = 0, pads = 0;
	for (int i = 0; i < MAX_DEVICES; i++)
		if (slots[i].state == SLOT_OPEN)
			devices++;
	if (hidMutex != LWP_MUTEX_NULL)
	{
		LWP_MutexLock(hidMutex);
		for (int i = 0; i < MAX_PLAYERS; i++)
			if (playerUsed[i])
				pads++;
		LWP_MutexUnlock(hidMutex);
	}
	if (replug && devices == 0)
		snprintf(status, sizeof(status), "please replug");
	else if (devices == 0)
		snprintf(status, sizeof(status), "not found");
	else
		snprintf(status, sizeof(status), "%d pad%s", pads, pads == 1 ? "" : "s");
	return status;
}

#endif
