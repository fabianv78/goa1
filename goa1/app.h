/* SPDX-License-Identifier: MPL-2.0 */
/* GOA-1: a Goa trance groovebox for the M-VAVE FM-1, on fm1-base (on felucca-bsp).
 * This header is the app's half of the contract with the platform (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "GOA-1"
#define APP_TAGLINE "PSYCHEDELIC ACID GROOVEBOX"
#define APP_SPLASH_RGB RGB(120, 230, 90)
#define APP_PALETTE 0u                   /* gfx.c PALETTES: 0 green (THEME cycles them: GLO held + PRESET) */
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */

/* shown while an update starts: M-VAVE's update loader has a black screen, and an install cut off there waits in it */
#define APP_UPDATE_NOTE {"SCREEN MAY GO BLACK.", "KEEP USB PLUGGED IN.", "STUCK? INSTALL AGAIN"}

/* the store: the bank (16 grooves and the slot in use), the panel calibration and Bluetooth's address and pairing
 * (the platform's) */
enum { OBJ_BANK, OBJ_PANEL, OBJ_BLE, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u}
#define APP_BLE_AT_BOOT (!goa_ble_off())  /* Bluetooth at power-on: as the player left it (GLO + HOME) */
int goa_ble_off(void);

/* the contract: the platform calls these */
void app_init(void);                     /* boot: the engine, then the saved bank (or the factory grooves) */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);   /* audio interrupt: n stereo frames, 24-bit */
void app_panic(void);                    /* silence now (before an update rewrites the flash) */
void app_ui_init(void);                  /* the first screen, after the splash */
void app_frame(void);                    /* the UI: input and a redraw, about 60 times a second */
void app_input_only(void);               /* between frames: input only */
void app_say(const char *a, const char *b);   /* a short message on the screen and to a screen reader */

/* the host simulator's checks (host/plat_host.c "expect") */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
