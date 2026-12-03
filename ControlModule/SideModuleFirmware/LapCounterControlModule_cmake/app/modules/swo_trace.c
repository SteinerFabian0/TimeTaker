/*
 * SWO / ITM trace. See swo_trace.h.
 */

#include "swo_trace.h"

#if CTRL_ENABLE_SWO_TRACE

#include <stdbool.h>

#include "stm32_hal.h"
#include "irq_guard.h"
#include "log_line.h"

#define SWO_TRACE_BAUD      2000000UL
#define SWO_TRACE_DEPTH     64U

typedef struct {
    uint32_t ms;
    uint32_t a;
    uint32_t b;
    char     tag;
} swoTraceEv_t;

static swoTraceEv_t swoTraceQ[SWO_TRACE_DEPTH];
static uint8_t      swoTraceHead;
static uint8_t      swoTraceCount;
static uint32_t     swoTraceLost;

/* The first events after reset are kept and replayed: the probe is often not
 * listening yet when they happen (Tag-Connect still being seated). */
#define SWO_TRACE_BOOT_DEPTH 24U
static swoTraceEv_t swoTraceBoot[SWO_TRACE_BOOT_DEPTH];
static uint8_t      swoTraceBootCount;

static bool swoTraceOn(void)
{
    return ((CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) != 0U)
        && ((ITM->TCR & ITM_TCR_ITMENA_Msk) != 0U)
        && ((ITM->TER & 1UL) != 0U);
}

static void swoTracePutc(char c)
{
    uint32_t spin = 2000U;               /* ~5 us per byte at 2 Mbaud: never hang */
    while (ITM->PORT[0U].u32 == 0UL) {
        if (--spin == 0U) {
            return;
        }
    }
    ITM->PORT[0U].u8 = (uint8_t)c;
}

void swoTraceInit(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DBGMCU->CR |= DBGMCU_CR_TRACE_IOEN_Msk | DBGMCU_CR_TRACE_EN_Msk;   /* TRACE_MODE 00: async SWO */
    TPIU->SPPR = 2UL;                                                  /* NRZ (UART) */
    TPIU->ACPR = (SystemCoreClock / SWO_TRACE_BAUD) - 1UL;
    TPIU->FFCR = 0x100UL;                                              /* formatter off */
    *(volatile uint32_t *)(ITM_BASE + 0xFB0UL) = 0xC5ACCE55UL;   /* LAR (absent on some cores: ignored) */
    ITM->TCR  = (1UL << ITM_TCR_TRACEBUSID_Pos) | ITM_TCR_SYNCENA_Msk | ITM_TCR_ITMENA_Msk;
    ITM->TPR  = 0UL;                                                  /* unprivileged writes ok */
    ITM->TER  = 1UL;
    swoTraceLine("\r\nSWO trace up");
}

void swoTraceLine(const char *text)
{
    if (!swoTraceOn()) {
        return;
    }
    for (const char *p = text; *p != '\0'; p++) {
        swoTracePutc(*p);
    }
    swoTracePutc('\n');
}

void swoTraceEvent(char tag, uint32_t a, uint32_t b)
{
    const uint32_t pm = irqGuardEnter();
    if (swoTraceCount >= SWO_TRACE_DEPTH) {
        swoTraceLost++;
    } else {
        swoTraceEv_t *e = &swoTraceQ[(swoTraceHead + swoTraceCount) % SWO_TRACE_DEPTH];
        e->ms  = HAL_GetTick();
        e->a   = a;
        e->b   = b;
        e->tag = tag;
        swoTraceCount++;
        if (swoTraceBootCount < SWO_TRACE_BOOT_DEPTH) {
            swoTraceBoot[swoTraceBootCount++] = *e;
        }
    }
    irqGuardExit(pm);
}

static void swoTracePrint(const char *head, const swoTraceEv_t *e, uint32_t lost)
{
    logLine_t l;
    logLineInit(&l, head);
    logLineU32(&l, e->ms);
    logLineStr(&l, " ");
    char tag[2] = { e->tag, '\0' };
    logLineStr(&l, tag);
    logLineKx(&l, "a", e->a, 8U);
    logLineKx(&l, "b", e->b, 8U);
    if (lost != 0U) {
        logLineKv(&l, "lost", (int32_t)lost);
    }
    l.text[(l.len < LOG_LINE_MAX) ? l.len : (LOG_LINE_MAX - 1U)] = '\0';
    swoTraceLine(l.text);
}

void swoTraceReplayBoot(void)
{
    for (uint8_t i = 0U; i < swoTraceBootCount; i++) {
        swoTracePrint("BOOT ", &swoTraceBoot[i], 0U);
    }
}

void swoTraceFlush(void)
{
    for (;;) {
        swoTraceEv_t e;
        uint32_t     lost;
        const uint32_t pm = irqGuardEnter();
        if (swoTraceCount == 0U) {
            irqGuardExit(pm);
            return;
        }
        e = swoTraceQ[swoTraceHead];
        swoTraceHead = (uint8_t)((swoTraceHead + 1U) % SWO_TRACE_DEPTH);
        swoTraceCount--;
        lost = swoTraceLost;
        swoTraceLost = 0U;
        irqGuardExit(pm);

        swoTracePrint("T ", &e, lost);
    }
}

#endif /* CTRL_ENABLE_SWO_TRACE */
