// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_pads.c
//      Purpose :   What is plugged in to its two ports : pads, a mouse, four more pads, or the Super Scope
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      A pad sends 16 bits, one each time that it is read : B first, then Y, Select, Start, up, down, left, right, A, X, L and R, and
//      four of 0. After them it sends 1s. The console can read them by itself, at the start of each vertical blank.
//
//      The multitap has four pads. The second port has two lines, so it is read two at a time, and 4201 says which two.
//

#include <string.h>
#include "common_module.h"
#include "hid_module.h"
#include "keyboard_module.h"
#include "usb_keycodes.h"
#include "display_module.h"
#include "ppu_module.h"
#include "snes_module.h"

static uint16_t buttons[PADS];                                                      // As PAD_xxx
static uint32_t held[PADS];                                                         // By control.py
static int ports[2] = { PORT_PAD,PORT_PAD };
static int keys = 1;
static uint32_t shifting[2][2];                                                     // By port, and line
static int strobe = 0,wrio = 0xFF;
static int mouseX = 0,mouseY = 0,mouseButtons = 0,mouseSpeed = 0;                   // Moved, since it was read
static int32_t mouseHeldX = 0,mouseHeldY = 0,mouseHeld = 0;
static int lightX = 128,lightY = 112;
static bool wasPaused = false;

typedef struct { uint8_t key;uint16_t button; } KEYBUTTON;
static const KEYBUTTON layouts[PAD_LAYOUTS][12] = {
    { { 0,0 } },
    { { KEY_UP,PAD_UP },{ KEY_DOWN,PAD_DOWN },{ KEY_LEFT,PAD_LEFT },{ KEY_RIGHT,PAD_RIGHT },{ KEY_Z,PAD_B },{ KEY_X,PAD_A },
      { KEY_A,PAD_Y },{ KEY_S,PAD_X },{ KEY_Q,PAD_L },{ KEY_W,PAD_R },{ KEY_ENTER,PAD_START },{ KEY_SPACE,PAD_SELECT } },
    { { KEY_I,PAD_UP },{ KEY_K,PAD_DOWN },{ KEY_J,PAD_LEFT },{ KEY_L,PAD_RIGHT },{ KEY_X,PAD_B },{ KEY_C,PAD_A },
      { KEY_S,PAD_Y },{ KEY_D,PAD_X },{ KEY_Q,PAD_L },{ KEY_E,PAD_R },{ KEY_ENTER,PAD_START },{ KEY_SPACE,PAD_SELECT } }
};

const char *PADKeysName(int n) { static const char *const names[] = { "none","arrows, ZXAS QW","IJKL, XCSD QE" };return names[n]; }
const char *PADPortName(int n) { static const char *const names[] = { "pad","mouse","4 pads","Super Scope","nothing" };return names[n]; }
void PADSetKeys(int n) { keys = (n < 0 || n >= PAD_LAYOUTS) ? 0 : n; }
int PADGetKeys(void) { return keys; }
void PADSetPort(int port,int kind) {
    if (kind < 0 || kind >= PORT_KINDS || (port == 0 && (kind == PORT_TAP || kind == PORT_SCOPE))) return;
    ports[port] = kind;
}
int PADGetPort(int port) { return ports[port]; }
void PADHold(int n,uint32_t b) { if (n < PADS) held[n] = b; }
void PADHoldMouse(int dx,int dy,int b) { mouseHeldX += dx;mouseHeldY += dy;mouseHeld = b; }
void PADReset(void) { strobe = 0;memset(shifting,0xFF,sizeof(shifting));mouseSpeed = 0; }

static uint16_t _FromPad(int n) {
    const HIDGAMEPAD *g = HIDReadGamepad(n);
    if (g == NULL || !g->connected) return 0;
    const uint16_t b = g->buttons;
    uint16_t v = 0;
    if (g->dy < 0 || g->ly < -64) v |= PAD_UP;
    if (g->dy > 0 || g->ly > 64) v |= PAD_DOWN;
    if (g->dx < 0 || g->lx < -64) v |= PAD_LEFT;
    if (g->dx > 0 || g->lx > 64) v |= PAD_RIGHT;
    if (g->a) v |= PAD_A;
    if (g->b) v |= PAD_B;
    if (g->x) v |= PAD_X;
    if (g->y) v |= PAD_Y;
    if (b & HIDPAD_LB) v |= PAD_L;
    if (b & HIDPAD_RB) v |= PAD_R;
    if (b & HIDPAD_VIEW) v |= PAD_SELECT;
    if (b & HIDPAD_MENU) v |= PAD_START;
    return v;
}

void PADUpdate(void) {
    for (int i = 0;i < PADS;i++) buttons[i] = ((i < HID_MAX_GAMEPADS) ? _FromPad(i) : 0) | held[i];
    for (int i = 0;i < 12;i++) if (layouts[keys][i].button != 0 && KBDIsUSBKeyDown(layouts[keys][i].key)) buttons[0] |= layouts[keys][i].button;
    for (int i = 0;i < PADS;i++) {                                                  // A real one can't be pressed both ways.
        if ((buttons[i] & (PAD_UP | PAD_DOWN)) == (PAD_UP | PAD_DOWN)) buttons[i] &= ~(PAD_UP | PAD_DOWN);
        if ((buttons[i] & (PAD_LEFT | PAD_RIGHT)) == (PAD_LEFT | PAD_RIGHT)) buttons[i] &= ~(PAD_LEFT | PAD_RIGHT);
    }
    static int32_t lastX,lastY;
    static bool isKnown = false;
    int32_t x = 0,y = 0,b = 0,px,py;
    const bool isThere = HIDGetMouseMovement(&x,&y);
    if (isThere && isKnown) { mouseX += x - lastX;mouseY += y - lastY;lightX += (x - lastX) / 2;lightY += (y - lastY) / 2; }
    lastX = x;lastY = y;isKnown = isThere;
    HIDGetMouseStatus(&px,&py,&b);
    mouseX += mouseHeldX;mouseY += mouseHeldY;lightX += mouseHeldX;lightY += mouseHeldY;mouseHeldX = mouseHeldY = 0;
    mouseButtons = (b | mouseHeld) & 7;
    int at,row;
    if (HIDGetPointer(&at,&row)) { lightX = (at - (DSP_WIDTH - PPU_WIDTH * 3) / 2) / 3;lightY = (row - (DSP_HEIGHT - PPURows() * 3) / 2) / 3; }
    lightX = (lightX < 0) ? 0 : (lightX > 255) ? 255 : lightX;
    lightY = (lightY < 0) ? 0 : (lightY > 223) ? 223 : lightY;
}

/**
 * @brief      How far the mouse has moved, as it says it : a sign, and 7 bits. What doesn't fit is kept for the next time.
 */
static int _Moved(int *by) {
    const int most = 127,scale = (mouseSpeed == 0) ? 2 : 1;
    int v = *by / scale;
    v = (v > most) ? most : (v < -most) ? -most : v;
    *by -= v * scale;
    if (mouseSpeed == 2) { v *= 2;v = (v > most) ? most : (v < -most) ? -most : v; }
    return (v < 0) ? 0x80 | -v : v;
}

/**
 * @brief      What a port will send, the first bit at the top. The rest are 1s, if there is something there.
 */
static void _Fill(int port) {
    uint32_t *s = shifting[port];
    s[0] = s[1] = 0;
    switch (ports[port]) {
        case PORT_PAD: s[0] = ((uint32_t)buttons[port] << 16) | 0xFFFF;break;
        case PORT_MOUSE: {
            const int y = _Moved(&mouseY),x = _Moved(&mouseX);
            s[0] = (((mouseButtons & 2) ? 0x80 : 0) | ((mouseButtons & 1) ? 0x40 : 0) | (mouseSpeed << 4) | 1) << 16 | (y << 8) | x;
            break;
        }
        case PORT_TAP: {
            const int first = (wrio & 0x80) ? 1 : 3;
            s[0] = ((uint32_t)buttons[first] << 16) | 0xFFFF;s[1] = ((uint32_t)buttons[first + 1] << 16) | 0xFFFF;
            break;
        }
        case PORT_SCOPE: {                                                          // Fire, cursor, turbo, pause
            const bool isPaused = KBDIsUSBKeyDown(KEY_P) || (held[1] & PAD_START);
            const int v = ((mouseButtons & 1) ? 0x80 : 0) | ((mouseButtons & 2) ? 0x40 : 0) | (KBDIsUSBKeyDown(KEY_T) ? 0x20 : 0) | ((isPaused && !wasPaused) ? 0x10 : 0);
            wasPaused = isPaused;
            s[0] = ((uint32_t)(v | 0) << 24) | 0xFFFFFF;
            break;
        }
    }
}

void PADStrobe(int on) {
    if (strobe && !on) { _Fill(0);_Fill(1); }
    strobe = on;
}

void PADSetOut(uint8_t d) {
    if (((wrio ^ d) & 0x80) && ports[1] == PORT_TAP) { wrio = d;if (!strobe) _Fill(1); }
    wrio = d;
}

uint8_t PADRead(int port) {
    uint32_t *s = shifting[port];
    if (strobe) {
        if (ports[port] == PORT_MOUSE) { mouseSpeed = (mouseSpeed + 1) % 3;return 0; } // How its speed is changed
        if (ports[port] == PORT_TAP) return 2;                                      // How it is known to be there
        return (ports[port] == PORT_PAD) ? (buttons[port] >> 15) & 1 : 0;
    }
    const int v = (s[0] >> 31) | ((s[1] >> 31) << 1);
    s[0] = (s[0] << 1) | (ports[port] != PORT_NOTHING);s[1] = (s[1] << 1) | (ports[port] == PORT_TAP);
    return v;
}

void PADAutomatic(uint16_t words[4]) {
    PADStrobe(1);PADStrobe(0);
    for (int i = 0;i < 4;i++) words[i] = 0;
    for (int b = 0;b < 16;b++) {
        const int first = PADRead(0),second = PADRead(1);
        words[0] = (words[0] << 1) | (first & 1);words[1] = (words[1] << 1) | (second & 1);
        words[2] = (words[2] << 1) | (first >> 1);words[3] = (words[3] << 1) | (second >> 1);
    }
}

bool PADGetLight(int *x,int *y) {
    if (ports[1] != PORT_SCOPE) return false;
    *x = lightX;*y = lightY;
    return true;
}
