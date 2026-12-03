/*
 * Control module pin test (bare metal, no HAL). Bring-up only, NOT the product
 * firmware: reflash LapCounterControlModule afterwards.
 *
 * Every pin that goes to an LED, the lane bus (J301), the UART header (J302) or
 * the SPI header (J303) is a push-pull GPIO output. They all start HIGH. Any
 * press on BTN1/2/3 (PC15/PC13/PE2, active low) toggles all of them together.
 * PA6 LANE_PWR_EN (lane rail load switch) stays ON the whole time.
 *
 * Not touched: BLE pins (PA15, PB4-PB7, BOOT0/NRST via the nRF), PB12
 * USB_FAULT (driven by the TPD4S201), USB (PA11/PA12), SWD (PA13/PA14/PB3),
 * HSE (PH0/PH1), spares PB9/PC14.
 */
#include <stdint.h>

#define REG(addr) (*(volatile uint32_t *)(addr))

#define RCC_AHB2ENR 0x44020C8CUL /* RCC base 0x44020C00 + 0x8C */
#define GPIOA       0x42020000UL
#define GPIOB       0x42020400UL
#define GPIOC       0x42020800UL
#define GPIOE       0x42021000UL

#define MODER   0x00U
#define PUPDR   0x0CU
#define IDR     0x10U
#define BSRR    0x18U

#define BIT(n) (1UL << (n))

/* PA0 UART4_TX, PA1 UART4_RX, PA2 UART2_TX, PA3 UART2_RX, PA4 EXT_PWR_FAULT,
 * PA5 EXT_PWR_EN (J302); PA7 SPI_MISO (J303); PA8 SDA, PA9 SCL, PA10 CHAIN_OUT
 * (J301). */
#define PORTA_OUT (BIT(0) | BIT(1) | BIT(2) | BIT(3) | BIT(4) | BIT(5) | \
                   BIT(7) | BIT(8) | BIT(9) | BIT(10))
/* PA6 LANE_PWR_EN: load switch U403 permanently ON (LANE_3V3 on J301-1),
 * not affected by the buttons. */
#define LANE_PWR_EN BIT(6)
/* PB0 CS2, PB1 CS1, PB2 MOSI, PB10 SCK (J303); PB8 LED_ACT, PB13 LED_STATUS;
 * PB14 BUS_INT, PB15 SYNC (J301). */
#define PORTB_OUT (BIT(0) | BIT(1) | BIT(2) | BIT(8) | BIT(10) | BIT(13) | BIT(14) | BIT(15))

static void makeOutputs(uint32_t port, uint32_t mask)
{
    uint32_t moder = REG(port + MODER);
    for (uint32_t pin = 0; pin < 16U; pin++) {
        if (mask & BIT(pin)) {
            moder = (moder & ~(3UL << (2U * pin))) | (1UL << (2U * pin)); /* 01 = output */
        }
    }
    REG(port + MODER) = moder;
}

static void makeInputPullUp(uint32_t port, uint32_t pin)
{
    REG(port + MODER) &= ~(3UL << (2U * pin));                              /* 00 = input */
    REG(port + PUPDR) = (REG(port + PUPDR) & ~(3UL << (2U * pin))) | (1UL << (2U * pin));
}

static void setAll(int high)
{
    /* BSRR: low half sets, high half resets. */
    REG(GPIOA + BSRR) = high ? PORTA_OUT : (PORTA_OUT << 16);
    REG(GPIOB + BSRR) = high ? PORTB_OUT : (PORTB_OUT << 16);
}

static int anyButtonDown(void)
{
    return ((REG(GPIOC + IDR) & BIT(15)) == 0U) ||   /* BTN1 */
           ((REG(GPIOC + IDR) & BIT(13)) == 0U) ||   /* BTN2 */
           ((REG(GPIOE + IDR) & BIT(2)) == 0U);      /* BTN3 */
}

static void delayRough(volatile uint32_t n)
{
    while (n--) {
    }
}

int main(void)
{
    REG(RCC_AHB2ENR) |= BIT(0) | BIT(1) | BIT(2) | BIT(4);  /* GPIOA, B, C, E */
    (void)REG(RCC_AHB2ENR);

    REG(GPIOA + BSRR) = LANE_PWR_EN;
    makeOutputs(GPIOA, LANE_PWR_EN);

    setAll(1);                 /* drive the level before switching to output */
    makeOutputs(GPIOA, PORTA_OUT);
    makeOutputs(GPIOB, PORTB_OUT);

    makeInputPullUp(GPIOC, 15);
    makeInputPullUp(GPIOC, 13);
    makeInputPullUp(GPIOE, 2);

    int level = 1;
    int pressed = 0;
    uint32_t stable = 0;

    for (;;) {
        int down = anyButtonDown();
        if (down != pressed) {
            if (++stable >= 30U) {          /* ~30 equal samples = debounced */
                pressed = down;
                stable = 0;
                if (pressed) {              /* toggle on press, not release */
                    level = !level;
                    setAll(level);
                }
            }
        } else {
            stable = 0;
        }
        delayRough(2000);
    }
}

/* ---- minimal startup: no .data/.bss needed (no initialised globals) ---- */

extern uint32_t _estack;
void Reset_Handler(void);
static void Default_Handler(void) { for (;;) { } }

__attribute__((section(".isr_vector"), used))
static void (*const vectors[16])(void) = {
    (void (*)(void))&_estack,
    Reset_Handler,
    Default_Handler, Default_Handler, Default_Handler, Default_Handler,
    Default_Handler, 0, 0, 0, 0,
    Default_Handler, Default_Handler, 0,
    Default_Handler, Default_Handler,
};

void Reset_Handler(void)
{
    (void)main();
    for (;;) { }
}
