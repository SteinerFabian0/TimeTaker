/**
 * @file ctrl_master.h
 * @brief Top-level coordinator: the control module firmware's main(), kept out
 *        of the CubeMX-owned main.c.
 *
 * Brings every module up in a fixed order and runs the super-loop that ticks
 * the other coordinators. Owns the error policy. Same shape as the Yuhka hub's
 * hub_master and the lane's lane_master.
 *
 * Init order matters in two places: fault_guard reads the reset cause and the
 * breadcrumb before anything can change them, and lane_chain parks the lane
 * bus pins right after, so the unpowered lanes are back-powered for as short
 * a time as possible after mx_system_init() configured them.
 *
 * It also owns the fault inputs (USB_FAULT, EXT_PWR_FAULT): the EXTI latches
 * them, the loop publishes EVT_FAULT (at most one per source per
 * CTRL_MASTER_FAULT_HOLDOFF_MS) and counts them for STATUS.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "ctrl_status.h"

/**
 * @brief One-time boot sequence, called from main() once mx_system_init() has
 *        brought up the HAL and the clocks.
 */
void ctrlInit(void);

/**
 * @brief One super-loop iteration, called from main()'s while (1).
 */
void ctrlRun(void);

/* Last error the policy saw and how many there were (diagnostics). */
ctrlStatus_e ctrlMasterGetLastError(void);
uint32_t     ctrlMasterGetErrorCount(void);

/* Longest super-loop iteration since boot, in ms (target: < 1 ms). */
uint32_t ctrlMasterGetLoopMaxMs(void);

/* USB_FAULT trips since boot (STATUS.usbFaults). */
uint32_t ctrlMasterGetUsbFaults(void);

/* How long the panel shows a power fault after its last edge (panel_code.h). */
#define CTRL_MASTER_POWER_FAULT_SHOW_MS 30000U

/* A USB_FAULT or EXT_PWR_FAULT edge was seen less than
 * CTRL_MASTER_POWER_FAULT_SHOW_MS before nowMs (HAL_GetTick()). */
bool ctrlMasterPowerFaultRecent(uint32_t nowMs);

