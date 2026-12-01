/****************************************************************************
 * Snes9x RX
 *
 * hidpad.h
 *
 * Generic USB HID controllers, the way Nintendont supports them: every
 * controller in Nintendont's list works with no setup, and an ini file can
 * add or override one. Each USB pad behaves like a GameCube controller for
 * its player. See docs/USB_Controllers.md.
 ***************************************************************************/

#ifndef _HIDPAD_H_
#define _HIDPAD_H_

#include <gctypes.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
	u16 buttons;                /* PAD_BUTTON_* / PAD_TRIGGER_* */
	s8  stickX, stickY;
	s8  substickX, substickY;
	u8  triggerL, triggerR;
	bool home;                  /* PS / Home button: opens the menu */
} HIDPadGC;

/* Starts the USB controller thread on the first call. The thread looks for
 * controllers and decodes their reports; this call does no USB or file I/O,
 * so it is safe from any thread (the GUI thread has only 8 KB of stack). */
void HIDPad_ScanPads(void);

/* Stops the thread and closes the controllers (before unmounting SD/USB). */
void HIDPad_Shutdown(void);

/* State of player 'chan' (0-3). Returns false when no USB pad is assigned. */
bool HIDPad_Read(int chan, HIDPadGC *out);

/* Short text for the controller status line. */
const char *HIDPad_Status(void);

#ifdef __cplusplus
}
#endif

#endif
