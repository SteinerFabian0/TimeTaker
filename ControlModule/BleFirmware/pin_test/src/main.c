/*
 * STM line continuity test for the BLE bridge (nRF52805, U501).
 *
 * Every nRF pin that goes to the STM32 is an INPUT, never an output, so the
 * STM can drive any of them in any direction without a fight:
 *
 *   P0.01 BLE_GPIO2 -> PA15     P0.14 NRST     -> STM NRST  (no pull, ever)
 *   P0.04 BLE_GPIO1 -> PB4      P0.12 BOOT0    -> STM PH2   (no pull, ever)
 *   P0.05 BLE_IRQ   -> PB5      P0.16 UART1_TX <- STM PB6
 *                               P0.18 UART1_RX -> STM PB7
 *
 * Each cycle (about 10 Hz):
 *   1. the five plain GPIO lines get the nRF pull-up, then the pull-down
 *      (13 k, harmless against anything the STM does), sampled each time;
 *   2. all seven go back to no pull, settle 20 ms, sampled.
 * Ending on the pull-down means a line that is not connected reads LOW in
 * step 2 instead of keeping a stray charge. NRST and BOOT0 never get a pull:
 * a pull-down on NRST could hold the STM in reset, a pull-up on BOOT0 could
 * fight R201 and change the boot mode.
 *
 * Result: LED D603 solid on = all seven lines read high with no pull (pass).
 * LED blinking = at least one line low. The raw readings are in the
 * `pin_test` struct in RAM; tools/pin_report.sh reads and decodes them over
 * SWD without stopping the chip.
 */
#include <zephyr/kernel.h>
#include <hal/nrf_gpio.h>

#define PIN_BLE_GPIO2 1
#define PIN_BLE_GPIO1 4
#define PIN_BLE_IRQ   5
#define PIN_BOOT0     12
#define PIN_NRST      14
#define PIN_UART_RX   16 /* nRF RX, net UART1_TX (STM PB6) */
#define PIN_UART_TX   18 /* nRF TX, net UART1_RX (STM PB7) */
#define PIN_LED       20

/* Lines that may get a weak nRF pull for the diagnostic. */
#define PULL_OK_MASK (BIT(PIN_BLE_GPIO2) | BIT(PIN_BLE_GPIO1) | BIT(PIN_BLE_IRQ) | \
		      BIT(PIN_UART_RX) | BIT(PIN_UART_TX))
#define STM_MASK (PULL_OK_MASK | BIT(PIN_BOOT0) | BIT(PIN_NRST))

struct pin_test_result {
	uint32_t magic;     /* 0x544E4950 "PINT" once running */
	uint32_t loops;     /* increments every cycle: proves the CPU runs */
	uint32_t stm_mask;  /* which P0 bits are STM lines */
	uint32_t pull_mask; /* which of them got the pull diagnostic */
	uint32_t in_nopull; /* P0 IN, all STM lines without pull (the verdict) */
	uint32_t in_pd;     /* P0 IN, pull lines with the nRF pull-down */
	uint32_t in_pu;     /* P0 IN, pull lines with the nRF pull-up */
	uint32_t pass;      /* 1: every STM line high in in_nopull */
};

volatile struct pin_test_result pin_test;

static void set_pull(uint32_t mask, nrf_gpio_pin_pull_t pull)
{
	for (uint32_t pin = 0; pin < 32; pin++) {
		if (mask & BIT(pin)) {
			nrf_gpio_cfg_input(pin, pull);
		}
	}
}

int main(void)
{
	/* Inputs before anything else (they already are after reset). */
	set_pull(STM_MASK, NRF_GPIO_PIN_NOPULL);

	/* The LED is the only output, and it is not an STM line. */
	nrf_gpio_cfg_output(PIN_LED);
	nrf_gpio_pin_clear(PIN_LED);

	pin_test.stm_mask = STM_MASK;
	pin_test.pull_mask = PULL_OK_MASK;
	pin_test.magic = 0x544E4950;

	bool blink = false;

	for (;;) {
		set_pull(PULL_OK_MASK, NRF_GPIO_PIN_PULLUP);
		k_msleep(5);
		pin_test.in_pu = nrf_gpio_port_in_read(NRF_P0);

		set_pull(PULL_OK_MASK, NRF_GPIO_PIN_PULLDOWN);
		k_msleep(5);
		pin_test.in_pd = nrf_gpio_port_in_read(NRF_P0);

		set_pull(PULL_OK_MASK, NRF_GPIO_PIN_NOPULL);
		k_msleep(20);
		uint32_t in = nrf_gpio_port_in_read(NRF_P0);

		pin_test.in_nopull = in;
		pin_test.pass = ((in & STM_MASK) == STM_MASK) ? 1U : 0U;
		pin_test.loops++;

		if (pin_test.pass) {
			nrf_gpio_pin_set(PIN_LED);
		} else {
			blink = !blink;
			nrf_gpio_pin_write(PIN_LED, blink);
		}

		k_msleep(70);
	}
	return 0;
}
