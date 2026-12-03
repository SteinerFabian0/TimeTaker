/*
 * SWO / ITM trace (debug builds, CTRL_ENABLE_SWO_TRACE).
 *
 * Text lines out of ITM stimulus port 0 on PB3 (J201 pin SWO), async NRZ at
 * 2 Mbaud (144 MHz / 72). swoTraceInit() sets up DEMCR.TRCENA, DBGMCU trace
 * pins, TPIU and ITM itself, so the trace runs from boot after any reset with
 * no debugger session; a probe only has to listen:
 *
 *   STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -startswv freq=144 portnumber=0 <log>
 *
 * swoTraceEvent() is ISR-safe: it only queues {tag, a, b, ms}; swoTraceFlush()
 * (main loop) turns the queue into lines, so ISRs never wait on the SWO pin.
 * swoTraceLine() writes a line directly (main loop only).
 *
 * With CTRL_ENABLE_SWO_TRACE 0 every call compiles to nothing.
 */

#pragma once

#include <stdint.h>

#include "ctrl_behavior.h"

#if CTRL_ENABLE_SWO_TRACE

void swoTraceInit(void);
void swoTraceEvent(char tag, uint32_t a, uint32_t b);
void swoTraceFlush(void);
void swoTraceLine(const char *text);
void swoTraceReplayBoot(void);   /* the first events since reset, again */

#else

static inline void swoTraceInit(void) {}
static inline void swoTraceEvent(char tag, uint32_t a, uint32_t b) { (void)tag; (void)a; (void)b; }
static inline void swoTraceFlush(void) {}
static inline void swoTraceLine(const char *text) { (void)text; }
static inline void swoTraceReplayBoot(void) {}

#endif
