/*
 * panel_code.c
 *
 * @brief  Panel blink codes. See panel_code.h.
 */

#include "panel_code.h"

uint8_t panelCodeLanes(const panelLaneIn_t *in)
{
    if (!in->railOn) {
        return PANEL_CODE_OFF;          /* lanes off on purpose: nothing to report */
    }
    if (in->present < in->mostSeen) {
        return PANEL_LANE_DROPPED;
    }
    if (in->faultMask != 0U) {
        return PANEL_LANE_FAULT;
    }
    if (in->syncLostMask != 0U) {
        return PANEL_LANE_SYNC_LOST;
    }
    if (in->searchDone && in->present == 0U) {
        return PANEL_LANE_NONE_FOUND;
    }
    return PANEL_CODE_OFF;
}

uint8_t panelCodeCtrl(const panelCtrlIn_t *in)
{
    if (in->parked) {
        return PANEL_CODE_STEADY;
    }
    if (in->powerFault) {
        return PANEL_CTRL_POWER;
    }
    if (in->crashReboot) {
        return PANEL_CTRL_CRASHED;
    }
    if (in->bleFault) {
        return PANEL_CTRL_BLE;
    }
    if (in->setupError) {
        return PANEL_CTRL_SETUP;
    }
    if (in->startAborted) {
        return PANEL_CTRL_START_ABORTED;
    }
    if (!in->appConnected) {
        return PANEL_CTRL_NO_APP;
    }
    return PANEL_CODE_OFF;
}

uint32_t panelCodeCycleMs(uint8_t code)
{
    if (code == PANEL_CODE_OFF || code == PANEL_CODE_STEADY) {
        return 0U;
    }
    return (uint32_t)code * (PANEL_FLASH_ON_MS + PANEL_FLASH_OFF_MS) - PANEL_FLASH_OFF_MS + PANEL_PAUSE_MS;
}

bool panelCodeIsOn(uint8_t code, uint32_t msIntoCode)
{
    if (code == PANEL_CODE_OFF) {
        return false;
    }
    if (code == PANEL_CODE_STEADY) {
        return true;
    }
    const uint32_t t     = msIntoCode % panelCodeCycleMs(code);
    const uint32_t slot  = PANEL_FLASH_ON_MS + PANEL_FLASH_OFF_MS;
    const uint32_t flash = t / slot;
    return flash < code && (t % slot) < PANEL_FLASH_ON_MS;
}
