/*
 * Host test for panel_code.c: which code each panel LED shows (priorities)
 * and the flash pattern of a code.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "panel_code.h"
#include "../test_check.h"

/* Counts the lit flashes in one cycle, sampled every 10 ms. */
static uint32_t flashesInCycle(uint8_t code)
{
    uint32_t flashes = 0U;
    bool     prev    = false;
    for (uint32_t t = 0U; t < panelCodeCycleMs(code); t += 10U) {
        const bool on = panelCodeIsOn(code, t);
        if (on && !prev) {
            flashes++;
        }
        prev = on;
    }
    return flashes;
}

static void testLanes(void)
{
    panelLaneIn_t in = { .railOn = true, .searchDone = true, .present = 6, .mostSeen = 6 };
    check("lanes: all six fine -> off", panelCodeLanes(&in) == PANEL_CODE_OFF);

    panelLaneIn_t off = { .railOn = false, .present = 0, .mostSeen = 0, .faultMask = 0x3F };
    check("lanes: rail off -> off, whatever else", panelCodeLanes(&off) == PANEL_CODE_OFF);

    panelLaneIn_t search = { .railOn = true, .searchDone = false };
    check("lanes: still searching -> off", panelCodeLanes(&search) == PANEL_CODE_OFF);
    search.searchDone = true;
    check("lanes: searched, none -> 4", panelCodeLanes(&search) == PANEL_LANE_NONE_FOUND);

    panelLaneIn_t lost = in;
    lost.syncLostMask = 0x04;
    check("lanes: sync lost -> 3", panelCodeLanes(&lost) == PANEL_LANE_SYNC_LOST);

    panelLaneIn_t fault = lost;
    fault.faultMask = 0x01;
    check("lanes: fault beats sync lost -> 2", panelCodeLanes(&fault) == PANEL_LANE_FAULT);

    panelLaneIn_t dropped = fault;
    dropped.present = 3;
    check("lanes: dropped beats fault -> 1", panelCodeLanes(&dropped) == PANEL_LANE_DROPPED);

    panelLaneIn_t allGone = { .railOn = true, .searchDone = true, .present = 0, .mostSeen = 2 };
    check("lanes: all dropped -> 1, not 4", panelCodeLanes(&allGone) == PANEL_LANE_DROPPED);
}

static void testCtrl(void)
{
    panelCtrlIn_t ok = { .appConnected = true };
    check("ctrl: all fine, app connected -> off", panelCodeCtrl(&ok) == PANEL_CODE_OFF);

    panelCtrlIn_t in = { .appConnected = false };
    check("ctrl: no app -> 6", panelCodeCtrl(&in) == PANEL_CTRL_NO_APP);
    in.startAborted = true;
    check("ctrl: start aborted -> 5", panelCodeCtrl(&in) == PANEL_CTRL_START_ABORTED);
    in.setupError = true;
    check("ctrl: setup -> 4", panelCodeCtrl(&in) == PANEL_CTRL_SETUP);
    in.bleFault = true;
    check("ctrl: BLE -> 3", panelCodeCtrl(&in) == PANEL_CTRL_BLE);
    in.crashReboot = true;
    check("ctrl: crash reboot -> 2", panelCodeCtrl(&in) == PANEL_CTRL_CRASHED);
    in.powerFault = true;
    check("ctrl: power fault -> 1", panelCodeCtrl(&in) == PANEL_CTRL_POWER);
    in.parked = true;
    check("ctrl: parked -> steady", panelCodeCtrl(&in) == PANEL_CODE_STEADY);

    panelCtrlIn_t setupWithApp = { .appConnected = true, .setupError = true };
    check("ctrl: a fault shows with the app connected too", panelCodeCtrl(&setupWithApp) == PANEL_CTRL_SETUP);
}

static void testPattern(void)
{
    check("pattern: off is dark", !panelCodeIsOn(PANEL_CODE_OFF, 0) && !panelCodeIsOn(PANEL_CODE_OFF, 12345));
    check("pattern: steady is lit", panelCodeIsOn(PANEL_CODE_STEADY, 0) && panelCodeIsOn(PANEL_CODE_STEADY, 12345));
    check("pattern: off/steady have no cycle", panelCodeCycleMs(PANEL_CODE_OFF) == 0 && panelCodeCycleMs(PANEL_CODE_STEADY) == 0);

    bool counts = true;
    for (uint8_t code = 1U; code <= 6U; code++) {
        if (flashesInCycle(code) != code) {
            counts = false;
            printf("   code %u: %u flashes\n", code, (unsigned)flashesInCycle(code));
        }
    }
    check("pattern: code N flashes N times per cycle (1..6)", counts);

    check("pattern: starts lit", panelCodeIsOn(3, 0));
    check("pattern: first flash ends at ON_MS", panelCodeIsOn(3, PANEL_FLASH_ON_MS - 1) && !panelCodeIsOn(3, PANEL_FLASH_ON_MS));
    const uint32_t c2 = panelCodeCycleMs(2);
    check("pattern: cycle 2 = 2 flashes + pause", c2 == 2U * PANEL_FLASH_ON_MS + PANEL_FLASH_OFF_MS + PANEL_PAUSE_MS);
    check("pattern: dark just before the cycle ends", !panelCodeIsOn(2, c2 - 1U));
    check("pattern: repeats", panelCodeIsOn(2, c2) && panelCodeIsOn(2, 7U * c2 + 10U));
    check("pattern: pause is at least 2 gaps long", PANEL_PAUSE_MS >= 2U * PANEL_FLASH_OFF_MS);
}

int main(void)
{
    testLanes();
    testCtrl();
    testPattern();
    return finish();
}
