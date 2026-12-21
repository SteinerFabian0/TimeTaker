/*
 * RGB start light on TIM8 CH2/CH3/CH4. See indicator_led.h for the ownership
 * rules.
 */

#include "indicator_led.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "stm32_hal.h"
#include "mx_tim8.h"
#include "lane_status.h"
#include "led_pattern.h"
#include "irq_guard.h"

#define INDICATOR_LED_CHANNELS  3U

/* Red, green, blue, in colour-array order. */
static const hal_tim_channel_t indicatorLedChannels[INDICATOR_LED_CHANNELS] = {
    HAL_TIM_CHANNEL_2,   /* PB4 LED_R */
    HAL_TIM_CHANNEL_3,   /* PB5 LED_G */
    HAL_TIM_CHANNEL_4,   /* PB6 LED_B */
};

/* Counts in one PWM period (ARR + 1), read back from MX at init. */
static uint32_t indicatorLedPeriodCounts;

/* Kept so a level or colour set while dark still applies on the next
 * enable. */
static uint16_t indicatorLedLevel;
static uint8_t  indicatorLedColor[INDICATOR_LED_CHANNELS];

/* Gate the start/stop calls: the new HAL traps on starting a running unit or
 * stopping an idle one. Tracked apart, so a switch that failed halfway (channel
 * done, counter refused) is finished by the retry instead of trapping on it. */
static bool indicatorLedChannelOn[INDICATOR_LED_CHANNELS];
static bool indicatorLedCounterOn;

static ledBlink_t indicatorLedBlinkState;

/* Breathing pulse: while active, the compare value is the pulse's, not the
 * stored level's. */
static bool     indicatorLedPulseOn;
static uint32_t indicatorLedPulseRiseMs;

/* Writes the perceptual level, scaled by the colour, to all three compare
 * units. Tries every unit and reports the first failure, so one refused write
 * does not leave the other colours stale. */
static laneStatus_e indicatorLedWritePulse(uint16_t level)
{
    laneStatus_e status = LANE_OK;

    for (uint32_t i = 0U; i < INDICATOR_LED_CHANNELS; i++) {
        /* Rounded, so level 1 at full colour is still level 1. Fits easily:
         * 1000 x 255. */
        uint16_t channelLevel = (uint16_t)(((uint32_t)level * indicatorLedColor[i]
                                            + (INDICATOR_LED_COLOR_MAX / 2U))
                                           / INDICATOR_LED_COLOR_MAX);
        uint32_t pulse = ledPatternDutyCounts(channelLevel, indicatorLedPeriodCounts);

        /* Compare preload (enabled in mx_tim8_init) makes this glitch-free
         * while the PWM runs. */
        if (HAL_TIM_OC_SetCompareUnitPulse(mx_tim8_gethandle(),
                                           hal_tim_oc_channel_to_compare_unit(indicatorLedChannels[i]),
                                           pulse) != HAL_OK
            && status == LANE_OK) {
            status = LANE_ERR_TIMER;
        }
    }

    return status;
}

/* Caller holds the irq guard. Ends a running pulse and puts the stored level
 * back on the compare unit, so a following ON continues from where the pulse
 * was (a peak is the stored level) and OFF parks the pin without a step. */
static laneStatus_e indicatorLedEndPulse(void)
{
    if (!indicatorLedPulseOn) {
        return LANE_OK;
    }
    indicatorLedPulseOn = false;
    return indicatorLedWritePulse(indicatorLedLevel);
}

/* Caller holds the irq guard. Each unit's flag only follows a HAL call that
 * took, so the next call retries exactly what is missing. */
static laneStatus_e indicatorLedOutput(bool on)
{
    hal_tim_handle_t *htim = mx_tim8_gethandle();

    if (on) {
        /* The channel start also sets MOE on TIM8; without it the pins stay
         * dark. */
        for (uint32_t i = 0U; i < INDICATOR_LED_CHANNELS; i++) {
            if (!indicatorLedChannelOn[i]) {
                if (HAL_TIM_OC_StartChannel(htim, indicatorLedChannels[i]) != HAL_OK) {
                    return LANE_ERR_TIMER;
                }
                indicatorLedChannelOn[i] = true;
            }
        }
        if (!indicatorLedCounterOn) {
            if (HAL_TIM_Start(htim) != HAL_OK) {
                return LANE_ERR_TIMER;
            }
            indicatorLedCounterOn = true;
        }
    } else {
        /* Channels first: a disabled channel releases its pin to the
         * pull-up (dark) at once, and the last one also drops the main
         * output, instead of freezing the pins wherever the counter happened
         * to stop. */
        for (uint32_t i = 0U; i < INDICATOR_LED_CHANNELS; i++) {
            if (indicatorLedChannelOn[i]) {
                if (HAL_TIM_OC_StopChannel(htim, indicatorLedChannels[i]) != HAL_OK) {
                    return LANE_ERR_TIMER;
                }
                indicatorLedChannelOn[i] = false;
            }
        }
        if (indicatorLedCounterOn) {
            if (HAL_TIM_Stop(htim) != HAL_OK) {
                return LANE_ERR_TIMER;
            }
            indicatorLedCounterOn = false;
        }
    }

    return LANE_OK;
}

/* Caller holds the irq guard. Switches on/off and ends any pulse. Off goes
 * dark first and only then restores the compare value, so a pulse trough
 * followed by OFF cannot flash a PWM period at the stored level. */
static laneStatus_e indicatorLedApply(bool on)
{
    laneStatus_e status;

    if (on) {
        status = indicatorLedEndPulse();
        if (status == LANE_OK) {
            status = indicatorLedOutput(true);
        }
    } else {
        status = indicatorLedOutput(false);
        if (status == LANE_OK) {
            status = indicatorLedEndPulse();
        }
    }
    return status;
}

laneStatus_e indicatorLedInit(void)
{
    hal_tim_handle_t *htim = mx_tim8_gethandle();

    /* MX2 owns the period: adopt it, so the duty math follows any CubeMX
     * change of the PWM frequency. */
    indicatorLedPeriodCounts = HAL_TIM_GetPeriod(htim) + 1U;
    indicatorLedLevel        = INDICATOR_LED_DEFAULT_LEVEL;
    indicatorLedColor[0]     = INDICATOR_LED_DEFAULT_R;
    indicatorLedColor[1]     = INDICATOR_LED_DEFAULT_G;
    indicatorLedColor[2]     = INDICATOR_LED_DEFAULT_B;

    /* MX leaves the timer stopped, so the pins are already dark. */
    for (uint32_t i = 0U; i < INDICATOR_LED_CHANNELS; i++) {
        indicatorLedChannelOn[i] = false;
    }
    indicatorLedCounterOn = false;
    ledBlinkStop(&indicatorLedBlinkState);
    indicatorLedPulseOn = false;

    return indicatorLedWritePulse(indicatorLedLevel);
}

laneStatus_e indicatorLedSetLevel(uint16_t level)
{
    if (level > LED_LEVEL_MAX) {
        level = LED_LEVEL_MAX;
    }

    uint32_t guard = irqGuardEnter();
    indicatorLedLevel = level;
    /* A running pulse peaks at the new level from its next render on. */
    laneStatus_e status = indicatorLedPulseOn ? LANE_OK : indicatorLedWritePulse(level);
    irqGuardExit(guard);

    return status;
}

laneStatus_e indicatorLedSetColor(uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t guard = irqGuardEnter();
    indicatorLedColor[0] = r;
    indicatorLedColor[1] = g;
    indicatorLedColor[2] = b;
    /* A running pulse renders the new colour from its next frame on. */
    laneStatus_e status = indicatorLedPulseOn ? LANE_OK : indicatorLedWritePulse(indicatorLedLevel);
    irqGuardExit(guard);

    return status;
}

void indicatorLedGetColor(uint8_t *r, uint8_t *g, uint8_t *b)
{
    uint32_t guard = irqGuardEnter();
    if (r != NULL) {
        *r = indicatorLedColor[0];
    }
    if (g != NULL) {
        *g = indicatorLedColor[1];
    }
    if (b != NULL) {
        *b = indicatorLedColor[2];
    }
    irqGuardExit(guard);
}

laneStatus_e indicatorLedSet(bool on)
{
    uint32_t guard = irqGuardEnter();
    ledBlinkStop(&indicatorLedBlinkState);
    laneStatus_e status = indicatorLedApply(on);
    irqGuardExit(guard);

    return status;
}

laneStatus_e indicatorLedToggle(void)
{
    uint32_t guard = irqGuardEnter();
    ledBlinkStop(&indicatorLedBlinkState);
    laneStatus_e status = indicatorLedApply(!indicatorLedIsLit());
    irqGuardExit(guard);

    return status;
}

laneStatus_e indicatorLedBlink(uint32_t periodMs, uint16_t onPermille, uint16_t count)
{
    uint32_t     nowMs = HAL_GetTick();
    uint32_t     guard = irqGuardEnter();
    laneStatus_e status = ledBlinkStart(&indicatorLedBlinkState, nowMs, periodMs,
                                        onPermille, count);
    if (status == LANE_OK) {
        status = indicatorLedEndPulse();
    }
    if (status == LANE_OK) {
        status = indicatorLedOutput(ledBlinkIsOn(&indicatorLedBlinkState, nowMs));
    }
    irqGuardExit(guard);

    return status;
}

laneStatus_e indicatorLedPulseRender(uint64_t tUs)
{
    laneStatus_e status = LANE_OK;

    uint32_t guard = irqGuardEnter();
    if (indicatorLedPulseOn) {
        status = indicatorLedWritePulse(ledPulseLevel(tUs, indicatorLedPulseRiseMs,
                                                      indicatorLedLevel));
        if (status == LANE_OK) {
            status = indicatorLedOutput(true);   /* retries a switch that failed */
        }
    }
    irqGuardExit(guard);

    return status;
}

laneStatus_e indicatorLedPulseStart(uint32_t riseMs, uint64_t tUs)
{
    if (!ledPulseRiseValid(riseMs)) {
        return LANE_ERR_INVALID_ARG;
    }

    uint32_t guard = irqGuardEnter();
    ledBlinkStop(&indicatorLedBlinkState);
    indicatorLedPulseRiseMs = riseMs;
    indicatorLedPulseOn     = true;
    laneStatus_e status     = indicatorLedPulseRender(tUs);
    irqGuardExit(guard);

    return status;
}

bool indicatorLedPulseActive(void)
{
    return indicatorLedPulseOn;
}

laneStatus_e indicatorLedRun(uint32_t nowMs)
{
    laneStatus_e status = LANE_OK;

    uint32_t guard = irqGuardEnter();
    if (indicatorLedBlinkState.active) {
        /* A finite blink deactivates itself here and reports dark, so the LED
         * ends off. */
        status = indicatorLedOutput(ledBlinkIsOn(&indicatorLedBlinkState, nowMs));
    }
    irqGuardExit(guard);

    return status;
}

bool indicatorLedIsLit(void)
{
    bool lit = indicatorLedCounterOn;
    for (uint32_t i = 0U; i < INDICATOR_LED_CHANNELS; i++) {
        lit = lit && indicatorLedChannelOn[i];
    }
    return lit;
}

bool indicatorLedIsBlinking(void)
{
    return indicatorLedBlinkState.active;
}
