/*
 * Panel blink codes: which fault each panel LED shows, and the flash pattern
 * of a code. Pure logic, host-tested (test/host_panel_code). The panel
 * manager gathers the inputs and drives the LEDs.
 *
 * Both LEDs are DARK when everything is fine. A fault shows as N flashes,
 * a pause, repeat; when several are active, the lowest number wins (they are
 * numbered by priority). Steady on = the box needs a reflash.
 *
 * D602 (LED_ACT, left) - lanes. Only while the lane rail is on:
 *   1  a lane dropped off the chain (fewer lanes than were there this power-up)
 *   2  a lane reports a fault (lane error / parked, its setup failed, wrong
 *      lane firmware)
 *   3  a lane lost SYNC
 *   4  lane power on, but no lane answers
 *
 * D601 (LED_STATUS) - control board, links, race:
 *   steady  crash loop: the boot-loop guard parked the box (reflash)
 *   1  power fault: USB protection (TPD4S201) or the external power board
 *   2  the box restarted after a crash or a watchdog reset (until an app connects)
 *   3  BLE module not answering, or wrong BLE firmware
 *   4  setup: option bytes not programmed, or the settings were lost (the
 *      latter until an app connects)
 *   5  a start sequence was aborted by a lane (for a while after)
 *   6  no app connected (USB or BLE)
 *
 * The printable sheet is ControlModule/LED_CODES.html. Keep both in step.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PANEL_CODE_OFF      0U
#define PANEL_CODE_STEADY   0xFFU

#define PANEL_FLASH_ON_MS   250U
#define PANEL_FLASH_OFF_MS  350U
#define PANEL_PAUSE_MS      1600U   /* dark gap after a group (replaces the last OFF) */

/* D602, lanes. */
enum {
    PANEL_LANE_DROPPED    = 1,
    PANEL_LANE_FAULT      = 2,
    PANEL_LANE_SYNC_LOST  = 3,
    PANEL_LANE_NONE_FOUND = 4,
};

typedef struct {
    bool    railOn;         /* lane power on (settled or not) */
    bool    searchDone;     /* rail on long enough that lane 1 should have joined */
    uint8_t present;        /* lanes on the bus, contiguous from lane 1 */
    uint8_t mostSeen;       /* most lanes present since this power-up / scan */
    uint8_t faultMask;      /* bit n-1: lane n faulted, setup failed or wrong protocol */
    uint8_t syncLostMask;   /* bit n-1: lane n reports SYNC lost */
} panelLaneIn_t;

uint8_t panelCodeLanes(const panelLaneIn_t *in);

/* D601, control. */
enum {
    PANEL_CTRL_POWER         = 1,
    PANEL_CTRL_CRASHED       = 2,
    PANEL_CTRL_BLE           = 3,
    PANEL_CTRL_SETUP         = 4,
    PANEL_CTRL_START_ABORTED = 5,
    PANEL_CTRL_NO_APP        = 6,
};

typedef struct {
    bool parked;            /* boot-loop guard tripped: steady */
    bool powerFault;        /* a USB / external power fault edge recently */
    bool crashReboot;       /* this boot follows a fault or watchdog reset, not yet seen by an app */
    bool bleFault;          /* the nRF bridge is not OK (after its boot grace) */
    bool setupError;        /* option bytes wrong, or settings lost and not yet seen by an app */
    bool startAborted;      /* a lane aborted a start sequence recently */
    bool appConnected;      /* an app session is open, USB or BLE */
} panelCtrlIn_t;

uint8_t panelCodeCtrl(const panelCtrlIn_t *in);

/* Length of one repeat of a code; 0 for OFF and STEADY. */
uint32_t panelCodeCycleMs(uint8_t code);

/* Whether the LED is lit msIntoCode after the code started showing. Wraps by
 * itself, so any elapsed time works. */
bool panelCodeIsOn(uint8_t code, uint32_t msIntoCode);
