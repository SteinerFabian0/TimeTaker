/*
 * panel_manager.c
 *
 * @brief  Panel LEDs and buttons. See panel_manager.h.
 */

#include "panel_manager.h"

#include <stdbool.h>
#include <stdint.h>

#include "stm32_hal.h"
#include "ctrl_status.h"
#include "host_protocol.h"
#include "indicator_led.h"
#include "button_handler.h"
#include "sys_time.h"
#include "host_manager.h"
#include "lane_manager.h"
#include "sequence_manager.h"
#include "ctrl_master.h"
#include "ctrl_behavior.h"
#include "fault_guard.h"
#include "settings_store.h"
#include "nrf_link.h"
#include "ctrl_policy.h"
#include "panel_code.h"

typedef struct {
    uint8_t  code;          /* panel_code.h; what the LED shows */
    uint32_t startMs;       /* when that code started (pattern phase) */
    bool     lit;           /* what the LED was last set to */
    bool     known;         /* lit is valid (false until the first set succeeds) */
} panelLed_t;

static panelLed_t panelLeds[INDICATOR_LED_COUNT];
static uint32_t   panelLedsFreeAtMs;

/* Latched at boot; an app session acknowledges the one-shot ones. */
static bool panelCrashReboot;
static bool panelSettingsLost;
static bool panelOptionBytesBad;

static ctrlStatus_e panelPublishButtons(void)
{
    ctrlStatus_e result = CTRL_OK;

    for (int id = (int)BUTTON_BTN1; id <= (int)BUTTON_COUNT; id++) {
        buttonPress_e press = buttonHandlerTakePress((buttonId_e)id);
        if (press == BUTTON_PRESS_NONE) {
            continue;
        }
        /* buttonId_e/buttonPress_e values equal hpButtonId_e/hpPressKind_e. */
        const hpEvtButton_t evt = {
            .button = (uint8_t)id,
            .press  = (uint8_t)press,
            .sysUs  = sysTimeNowUs(),
        };
        ctrlStatus_e status = hostManagerPublishEvent(HP_MSG_EVT_BUTTON, &evt, sizeof(evt));
        if (status != CTRL_OK) {
            result = status;
        }

        /* Local fallback: abort the start without a host. */
        if (ctrlPolicyButtonAborts((uint8_t)id, (uint8_t)press, sequenceManagerIsRunning())) {
            status = sequenceManagerAbort(HP_ABORT_BUTTON);
            if (status != CTRL_OK) {
                result = status;
            }
        }
#if CTRL_ENABLE_FAULT_INJECT
        if (press == BUTTON_PRESS_VERY_LONG && id == (int)BUTTON_BTN1) {
            faultGuardInjectHardFault();
        }
        if (press == BUTTON_PRESS_VERY_LONG && id == (int)BUTTON_BTN3) {
            faultGuardInjectHang();
        }
#endif
    }
    return result;
}

static uint8_t panelCtrlCode(uint32_t now)
{
    const bool app = hostManagerAnySessionOpen();
    if (app) {
        panelCrashReboot  = false;   /* the app has the log now */
        panelSettingsLost = false;
    }
    const panelCtrlIn_t in = {
        .parked       = faultGuardIsParked(),
        .powerFault   = ctrlMasterPowerFaultRecent(now),
        .crashReboot  = panelCrashReboot,
        .bleFault     = now >= PANEL_MANAGER_BLE_GRACE_MS
                        && nrfLinkBridgeState() != (uint8_t)HP_BLE_BRIDGE_OK,
        .setupError   = panelOptionBytesBad || panelSettingsLost,
        .startAborted = sequenceManagerLaneAbortRecent(now),
        .appConnected = app,
    };
    return panelCodeCtrl(&in);
}

static uint8_t panelLaneCode(void)
{
    panelLaneIn_t in;
    laneManagerPanelView(&in);
    return panelCodeLanes(&in);
}

/* Plays code on led; a refused switch is retried next pass. */
static ctrlStatus_e panelShow(indicatorLed_e led, uint8_t code, uint32_t now)
{
    panelLed_t *p = &panelLeds[led];
    if (code != p->code) {
        p->code    = code;
        p->startMs = now;
    }
    const bool on = panelCodeIsOn(code, now - p->startMs);
    if (p->known && on == p->lit) {
        return CTRL_OK;
    }
    ctrlStatus_e status = indicatorLedSet(led, on);
    if (status == CTRL_OK) {
        p->lit   = on;
        p->known = true;
    }
    return status;
}

ctrlStatus_e panelManagerInit(uint32_t ledsFreeAtMs)
{
    panelLedsFreeAtMs = ledsFreeAtMs;
    for (int i = 0; i < (int)INDICATOR_LED_COUNT; i++) {
        panelLeds[i] = (panelLed_t){ .code = PANEL_CODE_OFF };
    }

    faultGuardBootInfo_t boot;
    faultGuardGetBootInfo(&boot);
    panelCrashReboot    = boot.faultReboot || boot.watchdogReboot;
    panelSettingsLost   = settingsStoreLostAtBoot();
    panelOptionBytesBad = faultGuardCheckOptionBytes() != CTRL_OK;   /* reload only at power-on */
    return CTRL_OK;
}

ctrlStatus_e panelManagerRun(void)
{
    ctrlStatus_e result = panelPublishButtons();

    const uint32_t now = HAL_GetTick();
    if ((int32_t)(now - panelLedsFreeAtMs) < 0) {
        return result;                   /* boot lamp test still playing */
    }

    ctrlStatus_e status = panelShow(INDICATOR_LED_STATUS, panelCtrlCode(now), now);
    if (status != CTRL_OK) {
        result = status;
    }
    status = panelShow(INDICATOR_LED_ACT, panelLaneCode(), now);
    if (status != CTRL_OK) {
        result = status;
    }
    return result;
}
