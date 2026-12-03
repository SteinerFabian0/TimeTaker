/*
 * Panel manager: what the box shows and what its buttons mean.
 *
 * LEDs are fault indicators, DARK when all is well (decided 2026-12-03).
 * After the boot lamp test, each LED plays the highest-priority blink code
 * of its area (panel_code.h has the table, ControlModule/LED_CODES.html the
 * printable sheet):
 *   D602 LED_ACT (left)     lanes
 *   D601 LED_STATUS         control board, links (USB/BLE/app), race
 *
 * Buttons: every classified press of BTN1..BTN3 becomes an EVT_BUTTON. What a
 * press MEANS is the web app's decision, for example "BTN1 = start sequence"
 * (SYSTEM_ARCHITECTURE §1). One local fallback works without a host:
 * BTN2 LONG (reported on release) while a start sequence runs aborts it (reason BUTTON,
 * SYSTEM_ARCHITECTURE §12.2 "Abort"). The EVT_BUTTON still goes out.
 *
 * Bench only (CTRL_ENABLE_FAULT_INJECT): BTN1 VERY_LONG = HardFault,
 * BTN3 VERY_LONG = hung loop (BENCH_TESTS.md F-1/F-2).
 *
 * Owns: the policy over indicator_led and button_handler.
 * Context: main loop only.
 */

#pragma once

#include <stdint.h>

#include "ctrl_status.h"

/* The nRF says hello within about a second of power-up; before this, an
 * absent bridge is not a fault yet. */
#define PANEL_MANAGER_BLE_GRACE_MS  5000U

/* ledsFreeAtMs: HAL_GetTick() value from which the panel may drive the LEDs,
 * so a boot flash started by ctrl_master plays out first. Buttons work at
 * once. Call after settingsStoreInit() and faultGuardInit(). */
ctrlStatus_e panelManagerInit(uint32_t ledsFreeAtMs);

ctrlStatus_e panelManagerRun(void);
