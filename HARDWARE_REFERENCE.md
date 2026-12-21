# TimeTaker — Hardware Reference

The gist of the hardware in one place. Read this before you open a schematic.
Open the schematic only to check a detail.

Written 2026-11-16 from the KiCad netlists (exported with `kicad-cli`), the
schematic notes, the CubeMX2 projects and the STM32C531 datasheet. If this file
and a schematic disagree, the schematic wins. Fix this file when that happens.

**Sources of truth**

| What | Where |
|---|---|
| Control module schematic and PCB | `ControlModule/SideModulePCB/ControlModule.kicad_sch` (sheets: stm32c542, power, connectors, ble, ux) |
| Lane module schematic and PCB | `LaneModule/LaneModulePCB/LaneModule.kicad_sch` (sheets: stm32c542, vcnl4040, power_connectors) |
| Power module schematic and notes | `PowerModule/PowerModulePCB/PowerModule.kicad_sch` (sheets: stm32c542, power, lane ×2, io) + `PowerModule/POWER_MODULE_NOTES.md` |
| Control CubeMX config | `ControlModule/SideModuleFirmware/LapCounterControlModule.ioc2` + `CONTROL_FIRMWARE_NOTES.md` |
| Lane CubeMX config and firmware brief | `LaneModule/LaneModuleFirmware/LapCounterLaneModule.ioc2` + `LANE_FIRMWARE_GUIDE.md` |
| System architecture (who processes what, protocols) | `SYSTEM_ARCHITECTURE.md` |
| MCU datasheet (same die as C542) | `~/Documents/Yuhka_Docs/stm32c531cc.pdf` |
| Original concept doc (German, predates the hardware) | claude.ai/artifact/7516F3ijtD7JXM8eD558Xi, "Rundenzähler & Zeitnahme – Märklin Sprint 6-spurig" |

---

## 1. System at a glance

```
                       USB-C (CDC)                      UART 460800
 Laptop / tablet  ◄──────────────────►  ┌───────────────────────────────┐
 web app (Chrome)                       │ CONTROL MODULE ("SideModule") │
        ▲                               │  STM32C542 @144 MHz, 24 MHz   │
        │ BLE (Web Bluetooth)           │  crystal = system time master │
        └──────────────────────────►    │  nRF52805 BLE module (U501)   │
                                        └──┬───────────┬────────────┬───┘
                     J301 lane bus (2x5)   │           │ J302       │ J303
                     3V3, I3C, SYNC,       │           │ UART/power │ SPI
                     CHAIN, BUS_INT        ▼           ▼ (future)   ▼ (spare)
          ┌────────┐  ┌────────┐       ┌────────┐   power board, Arduino+HDMI
          │ Lane 1 ├──┤ Lane 2 ├─ … ──┤ Lane 6 │
          └────────┘  └────────┘       └────────┘
          6 identical boards, plugged edge to edge. Each one has an STM32C542,
          a VCNL4040 looking down at retro foil, and an RGB start-light LED.
```

- **Track:** Märklin Sprint, 6 lanes, over 50 m, 12 V, old transformers with
  hand controllers. Timing goal: at least 1/100 s per lap. All 6 cars at once.
- **Detection:** each lane has a VCNL4040 about 15 cm above a retroreflective
  foil patch. A passing car blocks the reflection. A car spends about 15–30 ms
  under the sensor. The goal is at least 500 Hz sampling per lane.
- **Start light:** one 5 mm RGB LED per lane board (Dialight 521-8559F, leads
  bent 90° so it faces the cars), used F1 style.
- **Nothing touches the track power in v1.** Power electronics come later on
  J302 (§5).

---

## 2. Control module (SideModule PCB, 4 layers)

### 2.1 MCU and clocks

| Item | Value |
|---|---|
| MCU | U201. The schematic symbol says STM32C531CCU6; CubeMX targets the **STM32C542CCU6** (same die and pinout). UFQFPN48. |
| Memory | 256 KB flash, 64 KB SRAM (linker script `stm32c542xc_flash.ld`) |
| Clock | **24 MHz crystal Y201** (±20 ppm, CL 12 pF, 18 pF load caps) → PSI → SYSCLK 144 MHz. USB 48 MHz from PSI/3, so no CRS is needed. |
| Time master | TIM12 runs at 1 MHz from the crystal. Its CH2 drives SYNC (1 kHz). System time = `tick × 1000 + TIM12->CNT` µs. |
| Debug | J201 Tag-Connect TC2030-NL: SWDIO PA13, SWCLK PA14, SWO PB3, NRST |
| BOOT0 | PH2-BOOT0 (pin 44): 10 k pull-down (R201). SW604 BOOT pulls it high through 1 k (R604). The nRF can also drive it (P0.12). |
| Reset | NRST: SW605 to GND, J201, and the nRF P0.14 (**open-drain use only**) |

### 2.2 STM32 pin map (complete)

| Pin | Port | Net | Function / config |
|---|---|---|---|
| 1 | PE2 | BTN3 | SW603 to GND. Input with internal pull-up, EXTI falling. |
| 2 | PC13 | BTN2 | SW602 to GND, same. RTC-domain pin: low speed only. |
| 3 | PC14 | — | Not connected (spare) |
| 4 | PC15 | BTN1 | SW601 to GND, same. RTC-domain pin. |
| 5/6 | PH0/PH1 | HSE_IN/OUT | 24 MHz crystal |
| 10 | PA0 | UART4_TX | J302 pin 8 (Arduino link), AF8 |
| 11 | PA1 | UART4_RX | J302 pin 7. **Not 5 V tolerant.** |
| 12 | PA2 | UART2_TX | J302 pin 5 (power board link), AF7 |
| 13 | PA3 | UART2_RX | J302 pin 4 |
| 14 | PA4 | EXT_PWR_FAULT | J302 pin 2. Input with pull-up, EXTI falling. Active low: R408 10 k pull-ups on the power boards, low on a fault or with 24 V off |
| 15 | PA5 | EXT_PWR_EN | J302 pin 1. Output, init low |
| 16 | PA6 | LANE_PWR_EN | U403 ON. Output, init low. R403 100 k pull-down, so lanes are off by default. |
| 17 | PA7 | SPI_MISO | J303 pin 8 (SPI2) |
| 18 | PB0 | SPI_CS2 | J303 pin 7, GPIO, idle high |
| 19 | PB1 | SPI_CS1 | J303 pin 6, GPIO, idle high |
| 20 | PB2 | SPI_MOSI | J303 pin 5 |
| 21 | PB10 | SPI_SCK | J303 pin 3 |
| 25 | PB12 | USB_FAULT | TPD4S201 FLT* (open drain, active low). Needs the MCU pull-up. |
| 26 | PB13 | LED_STATUS | D601 via 1 k, TIM8_CH2 PWM |
| 27 | PB14 | BUS_INT | J301 pin 9 via 47 Ω. 10 k pull-up to LANE_3V3. Input, EXTI falling. |
| 28 | PB15 | SYNC | J301 pin 7 via 47 Ω. TIM12_CH2, 1 kHz, 50 % |
| 29 | PA8 | BUS_SDA | J301 pin 5 via 47 Ω. I3C1_SDA. 2.2 k pull-up to LANE_3V3 for the open-drain phase. |
| 30 | PA9 | BUS_SCL | J301 pin 3 via 47 Ω. I3C1_SCL, push-pull |
| 31 | PA10 | CHAIN_OUT | J301 pin 2 via 47 Ω. Output, init low. Enumeration line to lane 1. |
| 32/33 | PA11/PA12 | USB_DN/DP | USB FS device. Routed through the TPD4S201 SBU channels for OVP and ESD (same trick as Yuhka V1). |
| 34/37/39 | PA13/PA14/PB3 | SWD | Debug |
| 38 | PA15 | BLE_GPIO2 | nRF P0.01. JTDI: pulled up after reset. Spare. |
| 40 | PB4 | BLE_GPIO1 | nRF P0.04. NJTRST: pulled up after reset. **BOOT_REQ**, active low. **Unused in v1** (no control bootloader; every board is flashed over SWD): input with pull-up, the nRF holds it high (SYSTEM_ARCHITECTURE §9.4, §10). |
| 41 | PB5 | BLE_IRQ | nRF P0.05 → STM. Input with pull-down, EXTI rising. High while a BLE central is connected. |
| 42 | PB6 | UART1_TX | → nRF P0.16 (RX). USART1, 460800 8N1 |
| 43 | PB7 | UART1_RX | ← nRF P0.18 (TX) |
| 44 | PH2 | BOOT0 | See §2.1 |
| 45 | PB8 | LED_ACT | D602 via 1 k, TIM1_CH1 PWM |
| 46 | PB9 | — | Not connected (spare, no timer) |

Spare pins: **PC14, PB9**, and BLE_GPIO2 (PA15).

### 2.3 Power tree

```
USB-C J401 (USB4105, 5.1 k Rd on CC: 5 V sink)
  │ VBUS (no switch in this path)
  │   (U401 TPD4S201 sits beside it, not in it: it guards CC1/CC2 and SBU (= D+/D-)
  │    against a short to VBUS up to 24 V, plus ESD; FLT* → PB12)
  ▼
F401 PTC 0.75 A hold / 1.5 A trip
  │ VBUS_F ── J1 pin 2 (2-pin header, pin 1 GND) ── D401 TPD1E10B06 TVS
  │          (J1 is fed 5V_BUS from the Power Module master board, after its Schottky D103)
  ▼
U402 LDL1117S33R LDO, 1.2 A ──► DVDD_3V3: STM32, nRF52805, J303 pin 1, PWR LED D402 (2 k, always on)
  ▼
U403 TPS22917 load switch (ON = LANE_PWR_EN/PA6, default off via R403 100 k)
  CT 10 nF → about 16 ms ramp. QOD with a 1 k external resistor (R404). Always-on reverse blocking.
  ▼
LANE_3V3 ──► J301 pin 1 → all six lanes (about 600 µF of lane capacitance in total)
             LANE LED D403 (2 k, always on), I3C SDA and BUS_INT pull-ups
```

- **Why a separate lane rail:** it keeps the USB inrush small, lets the web app
  power-cycle all lanes, and stops a lane short from browning out the
  controller and the master clock.
- **J1** carries the fused 5 V node (VBUS_F) and GND. It takes 5V_BUS from the
  Power Module master (J401 pins 1-2, Dupont jumpers), so the control module runs
  from the 24 V PSU with no USB (the normal setup: tablet or laptop over BLE).
  There is no diode between J1 and USB VBUS: **with 24 V on, the USB-C VBUS pin
  sits at about 4.8 V.** A Type-C laptop waits for VBUS ≈ 0 V before it attaches,
  so it may not connect, and a switched-off laptop is back-fed through F401.
  Accepted 2026-12-21: when USB is used with the J1 jumper fitted, plug USB in
  first, then switch the 24 V PSU on. A power-path switch (e.g. TPS2116) is the
  fix for a future control-module revision. D103 on the power board only keeps
  the laptop out of the power boards' buck and 3V3.
- **Supply budget:** a 0.75 A PTC feeds a 1.2 A LDO with a 1.7 V drop
  (about 0.5 W at 300 mA in SOT-223). The real current of six lanes is
  **not measured yet**. Measure it at bring-up.

### 2.4 Connectors

**J301 lane bus OUT** (2×5 2.54 mm header). It runs a straight IDC ribbon to
lane 1 J3, pin n to pin n. Every signal has a 47 Ω series resistor. All
pull-ups go to LANE_3V3, so nothing back-powers the lanes.

| Pin | Signal | Pin | Signal |
|---|---|---|---|
| 1 | LANE_3V3 | 2 | CHAIN (PA10 → lane 1 CHAIN_IN) |
| 3 | BUS_SCL (PA9) | 4 | GND |
| 5 | BUS_SDA (PA8), 2.2 k pull-up | 6 | GND |
| 7 | SYNC (PB15) | 8 | GND |
| 9 | BUS_INT (PB14), 10 k pull-up | 10 | GND |

**J302 UART_Ext** (1×8). 3.3 V logic only, no supply pin. Names are from the
board side.

| Pin | Signal | Intended use |
|---|---|---|
| 1 | EXT_PWR_EN (PA5) | Future custom lane power board ("lane transformer") |
| 2 | EXT_PWR_FAULT (PA4) | Same |
| 3 | GND | |
| 4 | UART2_RX (PA3) | Power board link |
| 5 | UART2_TX (PA2) | Power board link |
| 6 | GND | |
| 7 | UART4_RX (PA1) | Arduino with HDMI. **PA1 is not 5 V tolerant**: divide or level-shift a 5 V TX. |
| 8 | UART4_TX (PA0) | Arduino with HDMI |

**J303 SPI_Ext** (1×8, spare): 1 3V3, 2 GND, 3 SCK (PB10), 4 GND, 5 MOSI (PB2),
6 CS1 (PB1), 7 CS2 (PB0), 8 MISO (PA7). SPI2 is generated but not initialised.

**J401** USB-C 2.0 receptacle. **J201** STM SWD. **J501** nRF SWD.

### 2.5 UX: buttons and LEDs

All LEDs are red 5 mm THT parts.

| Ref | Name | Driven by | Notes |
|---|---|---|---|
| D601 | LED_STATUS | PB13, TIM8_CH2 PWM | 1 k. Fault code: control board, links, race |
| D602 | LED_ACT | PB8, TIM1_CH1 PWM | 1 k. Fault code: lanes. The **left** one |
| D603 | BLE_LED | nRF P0.20, GPIO on/off, active high | 1 k. **The nRF52805 has no PWM**, so no dimming. |
| D402 | PWR | DVDD_3V3, hard-wired | 2 k, always on |
| D403 | LANE | LANE_3V3, hard-wired | 2 k, shows lane power |

D601/D602 are fault indicators: dark when all is well, N flashes + pause for
fault N (`panel_code.h`, printable sheet `ControlModule/LED_CODES.html`).
| SW601–603 | BTN1/2/3 | PC15/PC13/PE2 | Active low, internal pull-ups |
| SW501 | BLE_BIND | nRF P0.00 | To GND. R501 10 k pull-up, so it works before firmware. |
| SW604 | BOOT | BOOT0 via 1 k | Hold BOOT and tap NRST to enter the ROM bootloader (USB DFU) |
| SW605 | NRST | STM reset | |

### 2.6 BLE module (U501)

| Item | Value |
|---|---|
| Module | Raytac MDBT42T-P, **nRF52805**: 192 KB flash, **24 KB RAM**, one BLE connection, 2M PHY capable |
| Power | DVDD_3V3. **LDO mode only**: DCC is not connected, so never set `NRF_POWER->DCDCEN`. |
| Low-frequency clock | **No 32 kHz crystal**. Use LFRC with calibration. P0.00/P0.01 are free as GPIO. |
| Programming | J501 TC2030 SWD with an ST-LINK V3 + OpenOCD (`interface/stlink-dap.cfg`, `target/nordic/nrf52.cfg`). There is no J-Link, so nrfjprog and nrfutil device do not work. |
| Peripherals | One UARTE (taken by the STM link, so no console UART), **no PWM**. TIMER0/RTC0 belong to the BLE controller. |
| Firmware brief | `ControlModule/BleFirmware/BLE_FIRMWARE_GUIDE.md` |
| SDK | nRF Connect SDK v3.4.2 in `~/ncs`. The stock `peripheral_uart` overflows; `FILE_SUFFIX=minimal` fits at about 70 % flash and **98.75 % RAM**. RAM is the constraint. |

| nRF pin | Net | Direction | Function |
|---|---|---|---|
| P0.00 | BLE_BTN | in | Bind button SW501 (10 k pull-up, press = low) |
| P0.01 | BLE_GPIO2 | — | ↔ STM PA15 (spare) |
| P0.04 | BLE_GPIO1 | out | → STM PB4: **BOOT_REQ**, active low; unused in v1, driven high |
| P0.05 | BLE_IRQ | out | → STM PB5: high while a central is connected |
| P0.12 | BOOT0 | out | → STM BOOT0 (R604 limits current against SW604) |
| P0.14 | NRST | out, **open drain** | → STM NRST. Only pull low, never drive high. |
| P0.16 | UART1_TX net | in (nRF RX) | ← STM PB6 |
| P0.18 | UART1_RX net | out (nRF TX) | → STM PB7 |
| P0.20 | BLE_LED | out | D603 |
| P0.21/RESET | BLE_NRST | — | J501 only |

### 2.7 Firmware-relevant hardware rules (control)

- **Lanes unpowered (LANE_PWR_EN low):** drive SCL, SDA, SYNC and CHAIN_OUT
  low or Hi-Z. Otherwise about 30 mA flows through the lane ESD diodes. BUS_SDA
  and BUS_INT read low (their pull-ups go to 0 V), so EXTI14 can fire. Ignore
  BUS_INT until lane power is up and settled (about 16 ms ramp plus margin).
- **J302 (power boards) follows the same rule.** While EXT_PWR_FAULT (PA4) reads
  low (a fault, or 24 V off so the power boards have no 3V3), keep UART2_TX (PA2,
  CMD) and EXT_PWR_EN (PA5) low or Hi-Z. A high PA2/PA5 feeds the unpowered
  power-board 3V3 bus through their pin clamps (CMD has no series resistor), so
  FAULT may never read clean and the power MCUs may skip a proper POR. Read the
  FAULT level at boot (EXTI is falling-edge only) and park PA2/PA5 first on a
  FAULT edge or link loss. FAULT high does not mean "ready": a power board in
  reset reads "no fault".
- **USB_FAULT** is open drain. Keep the MCU pull-up on.
- **PB4/PA15** come out of reset with JTAG pull-ups (NJTRST/JTDI). Any
  nRF→STM strap on them must be **active low**, so that an nRF in reset (pins
  floating) reads as "no request".
- **The nRF only pulls NRST low.** If both sides drive it, the open-drain rule
  keeps them from fighting.
- **Interrupt priorities** are in `CONTROL_FIRMWARE_NOTES.md`. Power faults
  come first, then the SYNC tick, I3C, BUS_INT, USB, BLE UART, …

---

## 3. Lane module (up to 6 per track, 10 boards to build; 4 layers, identical image)

| Item | Value |
|---|---|
| MCU | U1. The symbol says STM32C531CCU6; CubeMX targets the STM32C542CCU6. 256 KB flash, 64 KB SRAM. |
| Clock | **No crystal** (PH0/PH1 carry the sensor I²C). HSI/PSI at 144 MHz, ±1 %. SYNC cancels the drift. |
| Supply | DVDD_3V3 straight from the chain (LANE_3V3 of the control module). C8 100 µF bulk at the input. No regulator on the board. |
| Sensor | U2 VCNL4040M3OE on its own I²C1 (PH0 SDA / PH1 SCL, 2.2 k pull-ups), 7-bit address **0x60**, 400 kHz max. INT open drain on PA0 (10 k pull-up). Sensor VDD runs through a 22 Ω / 4.7 µF RC filter (C7). The IR LED anode is fed **unfiltered** from 3.3 V with its own 4.7 µF (C6). IR pulses reach 200 mA. **The IR LED cathode (pin 5) must go to the driver (pin 2) and nowhere else** (net IRED_K; datasheet: "pins need to be connected together externally"). The first lane boards (2026-12) tied pins 2 and 5 to GND: the emitter sat across 3.3 V and burned out, and proximity reads 0. Fixed in the schematic 2026-12-03 and **in the PCB 2026-12-20** (pads 2 and 5 joined under the package on IRED_K, pad 1 has its own GND trace). Rev 2 boards only. |
| LED | D1 Dialight **521-8559F**, 5 mm water-clear RGB, **common anode** on DVDD_3V3. Leads in one row (1.27 mm, 1 RK, 2 A, 3 BK, 4 GK). Hole row parallel to the LED edge, 2 mm in, with the LED body centred on U2 (x = 100.0, the lane centre); the leads are bent 90° so the lens points over the edge toward the cars (footprint `PersonalLib:LED_D5.0mm-4_RGB_Bent90_Dialight_521-8559F`). The MCU sinks each cathode (**low = on**) on **TIM8**: PB4 CH2 red via R2 82 Ω, PB5 CH3 green via R7 33 Ω, PB6 CH4 blue via R8 33 Ω (0402, stacked just right of the LED). The anode runs on F.Cu down to R6.2 / the 3V3 pour. Red is about 12 mA (< 18 mA worst case). **Green/blue Vf is 2.5–3.7 V at 20 mA, which 3.3 V cannot drive to 20 mA**: expect about 7 mA on a typical part and much less on a high-Vf part. 33 Ω keeps a low-Vf part under the 20 mA pin limit. Balance white in firmware. |
| Debug | J1 TC2030-NL (SWDIO PA13, SWCLK PA14, SWO PB3, NRST). SW1 is the reset button. |
| BOOT0 | PH2-BOOT0 has a 10 k pull-down (R1) and test pad TP1. Not floating. |
| Decoupling | C1/C2/C4 4.7 µF on the VDD pins, C5 **2.2 µF on VCAP** (datasheet: 2.2 µF, ESR < 20 mΩ, ≥ 10 V), C3 2.2 µF on VREF+ (rev 2; both were 4.7 µF). |
| Test pads | TP2 = 3V3, TP7 = GND. The rev 1 SPI1 breakout (TP3–TP6) was removed in rev 2: PB4–PB6 drive the RGB LED. |

### 3.1 Lane pin map

| Pin | Port | Net | Function |
|---|---|---|---|
| 5 | PH0 | SENS_SDA | I2C1_SDA (AF4) |
| 6 | PH1 | SENS_SCL | I2C1_SCL (AF4) |
| 10 | PA0 | SENS_INT | EXTI0 falling, also WKUP1 |
| 11 | PA1 | CHAIN_IN | ← J3 pin 2 (left header). Input with pull-down, EXTI1 both edges. **Rev 2**; was CHAIN_OUT in rev 1. |
| 12 | PA2 | BUS_INT | Shared open-drain line, J2/J3 pin 9. Also WKUP2 and TIM2_CH3. |
| 15 | PA5 | SYNC | TIM2_CH1 input capture (filter N8) |
| 25 | PB12 | CHAIN_OUT | → J2 pin 2 (right socket, next lane). **Rev 2**; was CHAIN_IN in rev 1. |
| 29 | PA8 | BUS_SDA | I3C1_SDA (AF2). No pull-up on the lane. |
| 30 | PA9 | BUS_SCL | I3C1_SCL (AF2) |
| 40 | PB4 | LED_R | TIM8_CH2 (AF13), sinks the red cathode via R2. NJTRST: pulled up after reset, so red is off. |
| 41 | PB5 | LED_G | TIM8_CH3 (AF13), sinks the green cathode via R7 |
| 42 | PB6 | LED_B | TIM8_CH4 (AF13), sinks the blue cathode via R8 |
| 43, 45 | PB7, PB8 | — | Free since rev 2 (PB8 was the red LED on TIM1_CH1) |

### 3.2 Lane connectors

- **Mounting (rev 2):** the boards hang over the track **upside down**:
  F.Cu (VCNL4040, MCU, LED) faces the track and B.Cu (logo) faces up. The LED
  edge faces the approaching cars.
- **Seen from a car looking at the start lights**, the control module sits on
  the **left** of the track. Lane 1 is the leftmost lane and the chain runs
  left to right. Because the board is flipped about the LED axis, left/right
  in that view equals left/right in the KiCad top view.
- **J3 IN:** 2×5 right-angle **male** header on the **left** edge, on
  **F.Cu** (the sensor side, facing the track once mounted), rotated 180° so
  its pins stick out to the left. The control module or the lane to the left
  plugs in here. Like the control module's header, it sits on the side that
  faces the track.
- **J2 OUT:** 2×5 right-angle **female** socket on the **right** edge, also on
  F.Cu and rotated 180°. The next lane plugs in here. **The last (rightmost)
  lane leaves J2 unfitted.**
- **Pin numbers (rev 2) = J301 pin for pin.** Traced 2026-12-20 with the
  real setup: control module flat, a straight 2×5 IDC ribbon from J301 lying
  flat and running away from the board, and the lane on the far end with the
  sensor down and the LED pointing right. Lane pin k then mates J301 pin k. The
  header is rotated 180° on F.Cu, so **pin 1 (3V3) and pin 2 (CHAIN) sit at the
  end away from the LED edge**. Odd pins are in the inner row:

  | Pin | Signal | Pin | Signal |
  |---|---|---|---|
  | 9 (LED edge) | BUS_INT | 10 | GND |
  | 7 | SYNC | 8 | GND |
  | 5 | BUS_SDA | 6 | GND |
  | 3 | BUS_SCL | 4 | GND |
  | 1 (far from LED) | 3V3 | 2 | CHAIN (CHAIN_IN on J3, CHAIN_OUT on J2) |

  This is the reverse of the rev 1 copper order, so the fan-outs were
  re-routed on 2026-12-21:
  - BUS_INT runs as one B.Cu lane along the top edge from J3.9 to J2.9. Its
    MCU tap runs along the bottom edge and climbs to J3.9 through the slot
    between the header rows.
  - SYNC: on the left it rises beside the inner pins. On the right it loops
    around the outside of J2 through the row gaps.
  - SDA/SCL: on the left they change to F.Cu above H1 (return via at
    82.0/97.0). On the right, SCL comes over on F.Cu to a via at 128.9/96.65
    (return via at 128.9/95.6).
  - CHAIN_OUT stays on F.Cu. CHAIN_IN has one via at 78.6/104.0 and no return
    via (static level).
  - DRC: 0 errors, 0 unconnected.
- In rev 2, CHAIN_IN is PA1 and CHAIN_OUT is PB12. The pins swapped so the
  existing copper could stay.
- **Order:** lane 1 is the board nearest the control module (leftmost).

---

## 4. The lane bus (electrical summary)

| Line | Driven by | Electrical | Use |
|---|---|---|---|
| LANE_3V3 | Control U403 | Switched, slew-limited | Powers every lane |
| BUS_SCL/SDA | Control = I3C controller | I3C SDR, **1 MHz to start**, push-pull SCL. SDA has a 2.2 k pull-up for the open-drain phases. 47 Ω source series. | Register access, IBI, hot-join, DAA |
| SYNC | Control TIM12_CH2 | 1 kHz square wave, rising edge = tick | Shared timebase. Lanes capture it on TIM2_CH1. |
| CHAIN | Each board to the next | Point to point, active high | Enumeration: a lane hot-joins only while its CHAIN_IN is high |
| BUS_INT | Shared | Open drain, 10 k pull-up at the control module | Planned as control → all lanes wake/strobe. IBI carries lane → control. |

Enumeration and timebase details are in `LANE_FIRMWARE_GUIDE.md` §3.2–3.3, and
the protocol is in `SYSTEM_ARCHITECTURE.md`.

**I3C target facts (datasheet):**

- No static address as a target, so **no SETDASA**. CHAIN + hot-join + ENTDAA
  is the only way to enumerate.
- IBI payload is up to 4 bytes.
- The target wakes from Stop only on a reset pattern or a missed start, not on
  an address match. So individual lane naps cannot be woken by address.

---

## 5. Expansion hooks (not populated / future)

| Hook | Hardware present | Intended |
|---|---|---|
| J302 pins 1–5 | EXT_PWR_EN, EXT_PWR_FAULT, USART2, GND | **Power Module** (`PowerModule/`, started 2026-12-03): 2 lanes per board, up to 3 identical boards plugged side by side on a 1×15 side bus (chain ID, same firmware). The leftmost (master) board's J401 pins 1-8 go to control J1 (5 V) + J302 pins 1-6 by female-female jumpers; it also receives the controller hub (RS-485). Polled multidrop UART at 460800 8N1: CMD broadcast, RSP open drain. No reverse-polarity protection on the 24 V input (rev 10). It replaces the old transformers (one 24 V PSU), so the earlier isolation requirement no longer applies; see `PowerModule/POWER_MODULE_NOTES.md`. Per-lane current sense (deslot, false start, crash, position), per-lane voltage and current limit (red phase, stop-and-go, full course yellow). |
| J302 pins 6–8 | UART4, GND | Arduino with HDMI (TV output without a laptop?) |
| J303 | SPI2 + 2 CS + 3V3 | Spare (display, SD card, …) |
| PC14, PB9 | Unconnected pins | Spare GPIO |

---

## 6. Boot, ROM bootloader and firmware-update facts

These facts constrain any field-update design (`SYSTEM_ARCHITECTURE.md` §10).
v1 has no field update: every board is flashed over SWD / Tag-Connect.

| Fact | Source | Consequence |
|---|---|---|
| The C5 ROM bootloader supports **USART, FDCAN, USB (DFU) and SPI**. **No I²C or I3C.** | Datasheet (local) | Lanes cannot be updated over the lane bus through ROM. They need SWD or their own I3C bootloader. |
| ROM USART1 uses **PA9 (TX) / PA10 (RX)**, 8E1 | ST community post on C542 boot settings, citing AN2606 (**check against the current AN2606 table**) | On the control module, PA9/PA10 are BUS_SCL and CHAIN_OUT. The nRF sits on **PB6/PB7**, so **the nRF cannot reach the ROM bootloader**. A BLE update would need our own STM bootloader (built, then deferred: git tag `archive/bootloader-update`). |
| ROM USB DFU on PA11/PA12 | Same post | BOOT (SW604) + NRST (SW605), then STM32CubeProgrammer over USB: the recovery path for the control module |
| ROM SPI pins (C5): SPI1 PA7/PA6/PA5/PA4, SPI2 PB15/PB14/PB13/PB12 | Search snippet of ST AN6308, **unverified** | Both collide with used pins on the control module. Not an option. |
| `BOOT_SEL` option bit: 1 = BOOT0 comes from the pin, 0 = from the BOOT0 option bit | ST community / RM0522 | Program the option bytes so the BOOT0 pin is honoured (both boards have real pull-downs). Do **not** copy the C542 hub's BOOT_SEL script, which was written for a floating-BOOT0 board. |
| Empty flash → the ROM bootloader starts automatically (EMPTY flag) | ST community | A blank or erased board falls into the ROM bootloader instead of hanging |
| Lane ROM USART1 PA9 = BUS_SCL, PA10 unconnected | Lane netlist | Lane ROM UART is unusable in place |
| nRF52805 | Module | SWD only (J501). 192 KB flash cannot hold a dual-slot DFU. Keep its firmware small and stable. |

---

## 7. Open hardware items

- **VCNL4040 at 15 cm:** force-mode conversion time at the shortest PS_IT, the
  reachable sample rate, the IR current needed, and saturation on the foil.
  Measure on the bench.
- **Lane chain current:** six lanes at the chosen sample rate and LED duty.
  Check LDO heat and PTC margin.
- **J1 and USB VBUS share one node** (see §2.3): USB first, then 24 V.
- **USB VID/PID** for the "TimeTaker" descriptor (`SYSTEM_ARCHITECTURE.md` §8).
- **Check AN2606** for the C5 USART1 bootloader pins. They decide whether a
  ROM path over the nRF is impossible, as assumed here.
- **Schematic nit:** R501's description field says "BUS_INT open-drain
  pull-up". It is the BLE_BTN pull-up (copy-paste). Cosmetic only.
