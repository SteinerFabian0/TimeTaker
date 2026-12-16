# Power Module — design notes

Started 2026-12-03, revised 2026-12-04 (master board, controller hub, no AND gates or mux),
rev 5 2026-12-15 (1×15 side bus, chain ID, control link on the master's J401), rev 6 2026-12-15 (MCU pins remapped to the PCB placement, NTC removed), rev 7 2026-12-16 (standalone jumper JP401 removed, 2×5 SWD header J2 added, IPROPI caps 1 nF, INA REF 0.99 V, MCU pin test points TP10-TP36, 24 V LED D104, THT probe pads TP101-TP104, DRC clean). KiCad project: `PowerModulePCB/PowerModule.kicad_pro`, from the
`STM32C5` user template. The schematic is a first draft: every pin is netted
with a short stub and a label, so the placement still needs tidying. ERC is clean
and the netlist has been checked against each IC's datasheet pin table (see the end of this file).

The 22 Nov chat summary (track measurements, PSU choice) was an input. Each point
below was decided again on the electrical merits.

## What the board does

- **2 lanes per board, up to 3 boards for 6 lanes.** The boards are identical and chain
  side by side; the position in the chain sets the ID: board n (from the left) drives
  lanes 2n-1 and 2n.
- **The board is the "transformer".** The old controllers become **inputs only**. Firmware
  sets the lane voltage from the throttle position. This is what makes it possible to:
  - cut power until green, and do stop-and-go;
  - cap power for full-course yellow;
  - drive a disqualified car home slowly;
  - record throttle traces;
  - always know whether the driver is on the throttle. Crash detection needs this.
- **Crash and position sensing:** each lane has two feed points (A at start/finish,
  B at half a lap), and each feed has its own shunt and amplifier.
- **Throttles come from a separate controller hub PCB** at the seats (about 7 m away).
  It reads all six controllers and broadcasts throttle frames over RS-485.
- **One board is the "master": the leftmost one.** The PCBs and the firmware are identical,
  but only the master gets these populated (parts marked `Populate = MASTER board only`):
  - 5 V buck + D103 + 3V3 LDO, whose 3V3 and 5V_BUS feed all boards over the side bus;
  - the ESD parts and the RSP pull-up for the control link, which runs from its left
    header J401 (pins 1-8) to the control module.
- **The hub port (RJ45 + RS-485 receiver) goes on exactly one board**, normally the master
  (`Populate = HUB-port board only`).

## Sheets

| Sheet | File | Content |
|---|---|---|
| MCU | `stm32c542.kicad_sch` | Template MCU, decoupling per the new rule, pin labels |
| Power | `power.kicad_sch` | 24 V in, fuse, TVS, reverse-polarity P-FET, bulk, VM sense; master only: 5 V buck, 3V3 LDO, 5 V to the control module and the hub |
| Lane 1 / Lane 2 | `lane.kicad_sch` (**one file, two instances**) | DRV8874 buck, LC filter + damper, 2× shunt + INA186, TVS, terminals, test points |
| Bus, links and IO | `io.kicad_sch` | 1×15 side bus in/out (J401 male left = control link on the master), hub RJ45 + RS-485, chain ID, LED, INA reference (no fan, removed 2026-12-04; no NTC, removed 2026-12-15) |

A change to `lane.kicad_sch` applies to both lanes. Reference numbers: MCU 1–9,
power 1xx, lane 1 2xx, lane 2 3xx, IO 4xx.

## Decisions and why

### Motor driver: DRV8874, not the DRV8876 from TvTilt

The two are the same family, pin-to-pin compatible and the same footprint, so the
TvTilt circuit carries over. Only R_IPROPI changes.

| | DRV8876 | DRV8874 |
|---|---|---|
| RDS(on) HS + LS | 700 mΩ | 200 mΩ (100 + 100 at 24 V) |
| OCP trip | 3.5 A min | **6 A min** (6–10 A) |
| A_IPROPI | 1000 µA/A | 450 µA/A |

Car motors measure 7–16 Ω, so the stall current at 24 V is **1.5–3.4 A**. With a
DRV8876, a 7 Ω car at full voltage would hit OCP (3.5 A minimum). The DRV8874 runs a stall
cool and leaves the limiting to ITRIP. Also from the datasheet: VM is 4.5–37 V
(40 V absolute maximum), fPWM ≤ 100 kHz, and rise/fall time is 150 ns.

### Topology: synchronous buck with an LC filter, the return through OUT2

- **PMODE = 3V3 (PWM mode).** IN1 = 1 and IN2 = PWM:
  - IN2 = 0 → drive (OUT1 high);
  - IN2 = 1 → brake (both low sides on) = synchronous freewheel;
  - IN1 = IN2 = 0 → coast (Hi-Z), the old "throttle released".

  That makes OUT1 a synchronous buck.
- **OUT2 is the lane return (both − rails).** The datasheet says IPROPI senses
  **only the low-side FETs**, drain to source. With the return through OUT2's low
  side, IPROPI sees the motor current in both drive and brake, so **ITRIP works as a
  hardware current limit per lane**. With the − rails on plain GND it would read
  zero during drive and the hardware limit would do nothing.
- **ITRIP = V_VREF / (1.8 kΩ × 450 µA/A) = 1.23 A/V.** VREF comes from the DAC (PA4,
  PA5), so the limit is programmable per lane from 0 to 4.0 A. Default about 3 A.
  **Firmware caps ITRIP at 3.0 A** (rev 7; was 3.5 A): the INA range now ends at +3.0 A, and the
  47 µH inductor is sized for this peak with margin.
- **IMODE: R3 = 0 Ω** gives fixed off-time with auto retry, and works up to 100 % duty.
  20 kΩ gives cycle-by-cycle, where nFAULT pulses mark chopping. That needs a PWM
  edge every period.
- **LC filter: no raw PWM on the rails.** 50 m of rails and wire gives about 1 nF and
  25–50 µH, which rings at around 1 MHz. Raw PWM would also make the current
  measurement useless.
  - **fPWM = 100 kHz** (rev 4; was 50 kHz with 100 µH). The DRV8874 allows up to 100 kHz.
    Halving L at double the frequency keeps the ripple and cuts the inductor's stored
    energy by more than half: 0.9 € instead of 3 € per inductor.
  - **L = 47 µH, Abracon AMDLA1306S-470MT** (metal-alloy molded, soft saturation,
    Isat 6.8 A at -30 %, Irms 5.7 A at +40 °C, DCR 67 mΩ max, 13.5 × 12.6 × 6.2 mm,
    rated 100 kHz–2 MHz). Ripple ΔI = 24 × 0.25 / (47 µH × 100 kHz) = **1.28 A pp**
    worst case (50 % duty).
  - Peak current is ITRIP + 0.64 A ≈ 3.6 A at the 3.0 A firmware cap, under Isat.
    A saturated coil in a hard short is harmless: it then behaves like a short at the
    DRV output, which its own OCP (6 A min) is built for.
  - Irms: running is about 1–1.5 A, and firmware cuts a stall within about a second,
    far shorter than the coil's thermal time constant. ≥ 3 A would be enough.
  - C = 2 × 10 µF 50 V X7R. Under DC bias that is about 8 µF, so f0 ≈ 8.2 kHz and
    Z0 ≈ 2.4 Ω. Attenuation at 100 kHz ≈ (100/8.2)² ≈ 43 dB.
  - With no car or a light car the filter would ring (Q up to about 5).
    **R4 (1.0 Ω) + C9 (47 µF)** is a parallel RC damper (Cd ≈ 6 C). The optimum for
    n = Cd/C = 6 is Rd ≈ 0.49 Z0 ≈ 1.2 Ω; 1.0 Ω plus the electrolytic's ESR lands there.
- **Losses at 1 A** (typical running): conduction 0.2 W + switching about 0.36 W at
  100 kHz (estimate from the 150 ns rise/fall). At a 3 A stall it is
  about 2.9 W, which is only acceptable for seconds, so
  firmware must cut a stalled lane. Put thermal vias under the pad (the PersonalLib
  footprint already has them).

### Current sensing: no TIA. A shunt and a current-sense amplifier

A TIA is for current-output sensors such as photodiodes. A motor current wants a
shunt and a current-sense amplifier.

- **The shunt sits on the high side, after the filter.** Its common mode is the
  smooth lane voltage (0–24 V), not a switching node, so no PWM rejection is needed.
- **INA186A2 (G = 50):**
  - CM range −0.2 to 40 V (42 V absolute maximum);
  - Vos ±50 µV, gain error ±1 % maximum (0.04 % typical);
  - 37 kHz bandwidth;
  - REF pin for bidirectional sensing.

  The INA181 is limited to 26 V CM, too close to the bus.
- **Shunt: 15 mΩ, 1 W, 2512.** With G = 50 that is 0.75 V/A. **REF = 0.99 V** (rev 7, R412 1 k /
  R413 430 Ω; was 0.30 V), so the range is −1.3 A to +3.0 A, with 1 LSB ≈ 1.1 mA. At 4 A the shunt dissipates
  0.24 W and drops 60 mV.
- **Negative current is regeneration**: the car runs faster than the set voltage, the
  buck runs backwards and pumps the 24 V bus. Firmware response: switch the lane to
  coast while I < 0. VM_SNS is a direct ADC channel as a backstop (all lanes coast
  above about 28 V). A **brake** (both low sides on) dissipates in the motor and
  returns nothing to the bus.
- **Offset calibration:** in coast the current is exactly 0. Calibrate each channel
  there to remove the INA offset (±3.3 mA) and the REF divider tolerance.
- **Layout:** route INA IN+/IN− as a Kelvin pair from the inner edges of the shunt pads.

### Crash detection

- **Crash or deslot:** the lane voltage is set above the creep threshold (firmware knows
  the throttle), but I_A + I_B < about 20 mA.
  - Debounce over 50–150 ms (braid dropouts, joints).
  - **Backdate** the event to the first sample of the dropout. The debounce then
    costs latency but not timestamp accuracy (about 1 ms).
- **Released throttle** is not a crash: the firmware itself set the lane to coast.
  This only works because the controllers are inputs.
- **Stuck car:** stall current with no lap progress.
- The DRV nFAULT (OCP, thermal, UVLO) goes to EXTI. In fixed off-time mode (IMODE = GND)
  nFAULT does **not** flag ITRIP chopping; only cycle-by-cycle mode does.

### Position from two feeds

The board feeds A and B from the same node VF, so both are at the same potential.
The + rail between them on the far side of the loop therefore carries no current.
For a car between A and B:

    I_A = (V − Vcar)/R_A,  I_B = (V − Vcar)/R_B  →  I_B/(I_A + I_B) = R_A/(R_A + R_B)

- The ratio is linear in rail distance from A, from 0 at A to 1 at B.
- Motor current, braid contact and the − rail all cancel out.
- Over a full lap it is V-shaped. Time since the last crossing tells which half.
- Rail joints make it non-uniform, so learn a per-lane table from laps,
  referenced to the lap sensor.
- At a crash the current is zero, so **take the position from the last samples
  before the dropout**.
- Feed B is optional. With B open, I_B = 0 and firmware reports "single feed".
- Adding feed B also halves the worst-case rail resistance, so the weak sections get
  a little faster. That is a side effect.

### One STM per board

Yes, one per board.

- Each board has 4 shunt amplifiers, VM, 2 DACs, 4 PWM/IN lines,
  2 fault lines and the ITRIP loop. All of it stays local. Only UARTs leave the board.
- One master STM would have to send PWM and microvolt-level analog over cables to
  the other boards.
- The C5's ADC is full with 2 lanes (next point).
- Identical boards are interchangeable spares.

### ADC budget (STM32C5, 48-pin)

The C5 has **one ADC with only 8 external channels** on 48 pins: IN0–IN7. PB0/PB1
duplicate IN6/IN7 (a pair must not both be analog). The DAC outputs take PA4/PA5. With the
mux gone this is all of it (rev 6 order, see the pin map below):

| Pin | Signal | Rate |
|---|---|---|
| PA0 (IN0) / PA2 (IN2) | L2 I_A / I_B | Fast, triggered from TIM8 TRGO at mid-PWM |
| PA3 (IN3) / PA6 (IN6) | L1 I_A / I_B | Fast |
| PA1 (IN1) | VM_SNS | Fast (regeneration backstop) |
| PA4 / PA5 | DAC → L2 / L1 VREF (ITRIP) | — |

IN7 (PA7) is free. The NTC was dropped on 2026-12-15 (user's call). The DRV8874's own
thermal shutdown still reports through nFAULT.

No longer measured (no channel left):

- **Lane voltage:** VOUT ≈ duty × VM − I × 0.2 Ω, and VM is measured.
- **IPROPI:** the DRV still uses it for ITRIP. The shunts measure the current, and TP201/TP301 are
  there for checking it on the bench.
- **INA_REF:** offsets are calibrated in coast instead.

### MCU pin map (rev 6, 2026-12-15, from the PCB placement)

U1 sits in the middle of the board, turned so the QFN is a diamond: pins 1-12 face up-right,
13-24 up-left, 25-36 down-left, 37-48 down-right. The ADC pins (PA0-PA7, pins 10-17) sit
around the top corner, towards the lanes. The pins were reassigned so that the routing
follows the placement.

| Pin | Port | Signal | Function |
|---|---|---|---|
| 10 | PA0 | L2_ISNS_A | ADC IN0. Comes in from the right, over C8 |
| 11 | PA1 | VM_SNS | ADC IN1. Place R102/R103/C103 between L2_B and U301, tap 24 V at U301's VM caps on F.Cu |
| 12 | PA2 | L2_ISNS_B | ADC IN2. Straight up |
| 13 | PA3 | L1_ISNS_A | ADC IN3. Straight up |
| 14 | PA4 | L2_VREF | DAC1_OUT1. Via at the pin, B.Cu to the via at U301.5 |
| 15 | PA5 | L1_VREF | DAC1_OUT2. Via at the pin, B.Cu to the via at U201.5 |
| 16 | PA6 | L1_ISNS_B | ADC IN6. Comes in from the left, under U201's control vias and over C1 |
| 18 | PB0 | L1_nFAULT | Input, EXTI0 (R202 pull-up) |
| 19 | PB1 | L1_nSLEEP | Output. Low/floating at reset, so the DRV pull-down keeps the lane asleep |
| 20 | PB2 | L1_IN2 | PWM, **TIM8_CH4N** (AF3) |
| 21 | PB10 | L1_IN1 | Output |
| 25 | PB12 | LINK_EN | Input, EXTI12 |
| 26 | PB13 | BUS_FAULT | Open-drain output |
| 27 | PB14 | BUS_RSP | USART1_TX (**AF4**), open drain |
| 28 | PB15 | BUS_CMD | USART1_RX (**AF4**) |
| 29 | PA8 | LED_STATUS | TIM1_CH1 available for dimming |
| 30 | PA9 | CHAIN_IN | Input, 10 k pull-up R415 |
| 31 | PA10 | CHAIN_OUT | Output |
| 32 | PA11 | BUS_SPARE | TIM1_CH4 / EXTI11, ready for a SYNC wire |
| 33 | PA12 | BUS_THR | USART2_RX (AF4), as before |
| 40 | PB4 | L2_nFAULT | Input, EXTI4. NJTRST pull-up at reset is harmless here (external pull-up anyway) |
| 41 | PB5 | L2_IN2 | PWM, **TIM8_CH3** (AF13) |
| 42 | PB6 | L2_IN1 | Output |
| 43 | PB7 | L2_nSLEEP | Output, floating at reset |
| fixed | | NRST 7, SWDIO 34, SWCLK 37, SWO 39 (PB3), BOOT0 44 | Template. To J1 (Tag-Connect) and J2 (2×5 header) |
| 2-5 | PC13, PC14, PC15, PH0 | TP2-TP5 | Spare GPIO brought out to 2 mm solder pads (added 2026-12-16). PE2 (pin 1) left out: GPIO + LPTIM1_IN2 + TRACECLK only, no timer output or comms |
| spare | | PE2 (1), PH1 (6), PA7 (17), PA15 (38), PB8 (45), PB9 (46) | NC flags |

**Debug (added 2026-12-16).** Two SWD connectors carry the same nets: J1 Tag-Connect
TC2030-NL on every board, and J2, an ARM Cortex 10-pin 2×5 1.27 mm THT header, populated on
the master only. J2 is for debugging with a probe cable plugged in all the time. Once the firmware
works, the other two boards are flashed through J1. SWD + SWO + NRST only, no JTAG (J2 pin 8
TDI no-connect, pin 7 key). ERC flags SWCLK as output-to-output (J1 pin 4 and J2 pin 4): that is
expected, exclude it in ERC.

**MCU pin test points (added 2026-12-16).** Every MCU signal net not on the Tag-Connect has a 0.8 mm test pad, TP10-TP36
(PersonalLib `Testpoint_0.8mm` round / `Testpoint_0.8mm_Square`, not in BOM). Test firmware sets
all pins as inputs and flashes the LED on any change; probe through 1 kΩ.

- **Round = touch 3V3** (idle low or floating, pull-down): TP10-TP23, TP25, TP26 = L2_ISNS_A, VM_SNS, L2_ISNS_B,
  L1_ISNS_A, L2_VREF, L1_VREF, L1_ISNS_B, L1_nSLEEP, L1_IN2, L1_IN1, L2_IN2, L2_IN1, L2_nSLEEP,
  LINK_EN, CHAIN_OUT, BUS_SPARE. LED_STATUS has no pad (TP24 removed): the LED itself shows it. The four ISNS and VM_SNS sit
  at 0.99 V / 2.18 V: read them with the ADC.
- **Square = touch GND** (idle high, pull-up): TP30-TP36 = L1_nFAULT, L2_nFAULT, BUS_FAULT,
  BUS_CMD, BUS_RSP, BUS_THR (U401 drives it high on the hub board), CHAIN_IN.
- SWDIO, SWCLK, SWO and NRST: probe on the J1 Tag-Connect pads (TP27-TP29 and TP37 removed).
- BOOT0 keeps TP1. Only VDD, VSS, VCAP, VREF+ and the thermal pad are not covered.
- Slave boards have no 3V3 regulator: feed 3.3 V into J401 pin 9/10 for the test.

**Routing intent:**

- **F.Cu top corner = analog only, no vias.** The counter-clockwise pin order
  (L2_A, VM, L2_B, L1_A, L1_B) is the left-right order of their sources, so none of them cross.
  Their neighbours are quiet too: VDDA, the DAC pins and NC PA7. The PWM pins sit 4+ pins away.
- **Lane control (IN1, IN2, nSLEEP, nFAULT) and VREF go on B.Cu.** L1_ISNS_B and L2_ISNS_A
  run down the outer edges and come in under the DRV control stubs, so any F.Cu control
  line would cross them. The lane template already ends the stubs at via spots, so each
  control line gets one via at the DRV, runs on B.Cu under the analog fan, and comes up
  next to its pin: L1 at pins 18-21 (the pocket between L1_B and C1; keep vias 1 mm off
  L1_B), L2 at pins 40-43. L1's pin order follows the U201 pin order (nFAULT, nSLEEP, IN2,
  IN1) with no crossing. L2's stub vias line up along the direction of travel, so any order fans out.
- **Both lane PWMs are on TIM8** (CH4N and CH3), so a single timer runs both lanes in phase
  and TIM8_TRGO/TRGO2 triggers the ADC. CH4N is used on its own as the output. If that
  causes trouble, the fallback is PB10 = TIM8_CH1 for L1_IN2 (swap L1_IN1/IN2 at
  pins 20/21, one crossing).
- **Side bus = SW side, in J401 order** (LINK_EN, FAULT, RSP, CMD from top to bottom), so the
  fan to the left edge doesn't cross. The bussed lines still have to reach J402 as well.
  That needs one layer change per tap (e.g. a B.Cu "highway" under the MCU, with an F.Cu
  drop and a via onto each row). CHAIN_IN and CHAIN_OUT share row 13: the CHAIN_IN tap
  (pin 30) is left of the CHAIN_OUT tap (pin 31).
- **Fixed pins:** NRST (pin 7) is on the top-right side, but its parts are at the bottom.
  Pins 1-6 and 45-46 are left free, so it can hug the right corner on F.Cu down to the
  SE side. It can't get past the power input without a via. BOOT0's R1/TP1 can move next
  to pin 44: nothing needs them at the bottom.
- **EXTI lines** are all different: 0 (L1_nFAULT), 4 (L2_nFAULT), 9 (CHAIN_IN), 11 (SPARE),
  12 (LINK_EN).

### Side bus, control link and hub link (rev 5, 2026-12-15)

**Topology: a daisy chain of identical boards.** The 2×6 IDC ribbons are gone. Every board
has two flat-laid 1×15 headers (`PinHeaderSMD_Side` library, SMD tails on top-side pads):

- **J401 = male, left edge** (`PinHeader_1x15_..._EdgeLeft`): bus in.
- **J402 = female, right edge** (`PinSocket_1x15_..._EdgeRight`): bus out.
- Pin k on J402 mates pin k on the next board's J401, so the boards plug straight into
  each other with no cable. Both parts have the pin centre 0.32 mm above the top copper,
  and the board edges end up about 11 mm apart (8.5 mm socket + 2.54 mm header body).
- The solder joints are SMD only, so every board is screwed to the base plate: plug the
  chain together first, then tighten. The headers carry signals, not the boards.
- **The master is the leftmost board** (you start with one board = 2 lanes and add boards
  to the right). Its J401 is unmated by another board and doubles as the control link.
- The last board's J402 socket is open, which is safe (recessed contacts).

| Pin | Signal | Notes |
|---|---|---|
| 1 | GND | |
| 2 | 5V_BUS | Master buck after D103. Feeds control J1 and the hub port |
| 3 | EN | Control → all boards (BUS_EN → R405 1k → LINK_EN, PB12) |
| 4 | FAULT | All boards → control, open drain, wired-OR (PB13) |
| 5 | GND | |
| 6 | RSP | All boards → control, open-drain USART1 TX (PB14) |
| 7 | CMD | Control → all boards, USART1 RX (PB15) |
| 8 | GND | |
| 9, 10 | 3V3 | Master LDO, two pins for redundancy (~50 mA per board) |
| 11 | GND | |
| 12 | THR | Hub RS-485 receiver output → every board's USART2 RX (PA12) |
| 13 | CHAIN | **Not bussed:** J401.13 = CHAIN_IN (PA9, 10 k pull-up R415), J402.13 = CHAIN_OUT (PA10) |
| 14 | SPARE | Bussed, to PA11. Reserved (e.g. a SYNC wire later) |
| 15 | GND | |

- **24 V never crosses.** Each board keeps its own input and fuse (star from the PSU).
- **GND carries some motor return current.** The header GND runs in parallel with the PSU
  leads, so a share of a busy board's return flows through the neighbour's lead. Worst case
  a few amps over 5 GND pins (3 A each); the tens of mV offset don't matter to UART logic,
  and every INA186 is read by its own board's ADC. Keep the PSU leads equal.
- **5V only needs one pin:** control LDO max 1.2 A + hub 0.2 A, against a 3 A pin.

**Control module link = the master's J401, pins 1-8.** Female-female Dupont jumpers (the
control module has male pins), straight across with no crossing:

| J401 pin | Signal | Control module |
|---|---|---|
| 1 | GND | J1 pin 1 |
| 2 | 5V_BUS | J1 pin 2 (VBUS_F, after its PTC, into its LDL1117) |
| 3 | EN | J302-1 EXT_PWR_EN (PA5) |
| 4 | FAULT | J302-2 EXT_PWR_FAULT (PA4) |
| 5 | GND | J302-3 |
| 6 | RSP | J302-4 UART2_RX (PA3) |
| 7 | CMD | J302-5 UART2_TX (PA2) |
| 8 | GND | J302-6 |
| 9-15 | — | Leave unwired. CHAIN_IN (13) must stay open on the master |

Crimp a 1×2 housing for pins 1-2 and a 1×6 for pins 3-8: they cannot land on 9-15.
J302 pins 7-8 stay free for the Arduino display. J403 and J404 are gone.

So the control module runs from the power module with no USB at all, and the laptop pairs
over BLE.

- **D103 stays (decided 2026-12-15).** J1 sits directly on the control module's USB VBUS
  (no diode there). Without D103: laptop plugged in with 24 V off back-feeds our buck
  output, through its high-side body diode into the master's 24 V bulk caps, and powers all
  power-board MCUs from USB; 24 V on with the laptop off puts 5 V on the laptop's VBUS.
  With D103 between the buck and 5V_BUS, a laptop can only reach the hub (through F103),
  never the buck, the LDO or the 3V3 bus. It drops ~0.35 V at real load; the control LDO
  still has 1 V headroom. The proper fix (a power-path switch such as TPS2116) belongs on
  a future control-module revision.
- **No fuse in this feed (rev 3, 2026-12-04).** The control module's LDL1117 can draw
  1.2 A (lanes, plus anything added to its 3V3 later), and the feed has to pass that.
  A PTC that holds 1.2 A trips at about 2.4 A, which is above the buck's own current
  limit (2.4 A min, 3 A typ), so it could never trip first. The buck's limit protects
  this short cable; a short here stops the race either way.

**What EN and FAULT are for.** They are the hardware safety path next to the UART, so
safety never depends on parsing a frame.

- EN = "lane power allowed". 100 k pull-down per board, so a missing cable or a control
  module in reset reads "off". It is the physical interlock for the red phase, abort and
  link loss, and works even if the UART firmware is stuck on either side.
- FAULT = any board pulls it low on a hardware fault (DRV nFAULT, overtemperature, regen
  overvoltage, 24 V missing). On the control module it is a priority-0 EXTI: all lanes off
  and an event, without waiting for a poll. 10 k pull-up per board.

**Protection.** No series resistors on the bus (the C5 pins are fine inside the box). The
lines that leave the box on the master's J401 (EN, FAULT, RSP, CMD, 5V_BUS) get
TPD1E10B06DPYR (0402-size DPY, the Yuhka part), D401-D404 + D406, master only.

**The link protocol: polled multidrop UART (USART1 here, USART2 on the control module).**

- CMD: one driver (control TX), every board listens.
- RSP: open-drain TX on every board, **one 1 k pull-up (R404) on the master only**, so the
  edge rate doesn't depend on the number of boards. 1 k is good for 460800 baud.
- No RTS/CTS: every side receives by DMA into a ring buffer with an idle-line interrupt.
  Collisions are prevented by the protocol: the control module polls ("board n, report")
  and only the addressed board answers inside a fixed window.
- Frames: address byte (0 = broadcast), COBS, CRC, like the host protocol. Broadcasts:
  time beacon (50-100 Hz, boards timestamp the first byte, ~10 µs), "limit all lanes to
  X %", "act at sysUs T". About 50 kbit/s of events + 50 Hz telemetry for 6 lanes,
  so 460800 gives ~10× headroom. Contract to be written as `power_protocol.h`.
- The boards never talk to each other: throttles reach them on THR, order comes from CHAIN.
- No SYNC wire, no I3C: the control module's I3C is the lane bus and J302 carries UART
  only; time beacons are accurate enough for 1 ms event stamps.

**Chain ID (replaces the DIP switch SW401).** Same firmware on every board.

1. The control module broadcasts "drop your ID, drive CHAIN_OUT low".
2. Only the leftmost board reads CHAIN_IN high (open, R415 pull-up).
3. "Board with CHAIN_IN high and no ID: take ID n" → it answers, raises CHAIN_OUT.
4. Repeat until nobody answers = number of boards.

Board n drives lanes 2n-1 and 2n, from controllers 2n-1 and 2n in the hub frames (which
carry all six). Until it has an ID a board drives nothing.

**No AND gates (decided 2026-12-04).**

- The DRV8874's IN1, IN2 and nSLEEP have internal pull-downs (datasheet), so a board in
  reset, unprogrammed or with a dead MCU keeps its lanes asleep.
- What remains is a firmware bug that drives a lane while the control module says off.
  The worst case is a car at full speed into the first corner, at 24 V SELV.
- Firmware therefore must gate every lane on LINK_EN, and run a watchdog plus a link
  timeout (no CMD or THR frames → coast).
- LINK_EN keeps its 100 k pull-down, so an unplugged cable reads as "off". There is no
  standalone jumper (JP401 removed 2026-12-16): a fitted jumper would drive BUS_EN high for the
  whole chain through R405 and fight the control module's "off". Bench tests always use a
  control module.

**Controller hub port (exactly one board, normally the master).** J405 is an RJ45 for a 7 m Cat5
patch cable. THR and 5V_BUS are on the side bus, so J405, U401, R409, R410, C401 and F103
(`Populate = HUB-port board only`) can go on any one board. **Never two U401:** its output
drives THR all the time.


| Pair | Use |
|---|---|
| 1–2 | Throttle frames, hub → power, RS-485 |
| 3–6 | Unused, not connected on either end (the link is one-way, decided 2026-12-15) |
| 4–5, 7–8 | 5 V + GND to power the hub, from 5V_BUS through PTC F103 (0.2 A) |

- **U401 THVD1450:** ±18 kV IEC ESD and internal open/short/idle failsafe, so the
  line needs no bias resistors, only R409 = 120 Ω termination.
- Its output drives BUS_THR to every board's USART2_RX over the side bus, so one
  receiver serves all boards.
- **Why RS-485 and not TTL:** 7 m between boxes, ground offset, people touching the
  controllers.
- **Why not Ethernet:** a PHY, magnetics and a network stack to move 70 kbit/s.
- **Frame rate: 500 Hz.** 6 × 12 bit + sequence number + CRC ≈ 14 bytes ≈ 70 kbit/s.
  It adds about 2–3 ms of delay, against up to 20 ms at 50 Hz.

### 24 V input

| Part | Choice and reason |
|---|---|
| Connector | Same Sky TB002-500-02BE screw terminal, 15 A (UL), 22-12 AWG (same part as the track terminals). The PSU is wired in a star from a distribution block, with no pass-through between boards. |
| Fuse | **10 A mini blade (ATM, Keystone 3568 holder): replaceable, not a PTC.** A board peaks at 2 × 4 A. A PTC this big is a large part with a hold current that sags when warm, trips slowly, and drops more voltage. A blade fuse is cheap, clears fast, and spares are sold at any petrol station. |
| Reverse polarity | **Q1 P-FET** (IPD50P04P4L-11, −40 V, 11 mΩ). D2 (12 V zener) + R1 hold Vgs at −12 V; the FET's limit is −16 V. |
| TVS | **D101 SMBJ24CA, bidirectional, before Q101.** Rev 3: the user moved it next to the screw terminal, ahead of F101 (see open item on its position). A reversed supply never forward-biases it, so Q1 blocks the reversal and the fuse does not have to blow. It clamps at 38.9 V at Ipp, under the DRV's 40 V absolute maximum. |
| Caps | **Everything 50 V.** 35 V parts would sit below the TVS clamp, and regeneration can push the bus up. |

Bulk capacitance:

- **Per DRV:** 100 nF (datasheet CVM1) + 10 µF X7R + **100 µF hybrid polymer** (EEH-ZA1H101P:
  28 mΩ, 2 A ripple). The input RMS current at 3 A and 50 % duty is about 1.5 A per lane.
  Run the two lanes' PWM 180° apart to cut the board input ripple.
- **Board input:** 220 µF aluminium electrolytic + 10 µF. The electrolytic's ESR damps
  the cable inductance against the ceramics at hot-plug.

### 5 V and 3V3 (master board only)

- **LMR36520ADDAR** buck (2 A; rev 3 replaced the 1 A LMR36510, same pinout and
  footprint), as datasheet Table 8-1 for 5 V at 400 kHz:
  - L = 10 µH;
  - COUT = 2 × 22 µF 25 V;
  - RFBT 100 k / RFBB 24.9 k, no CFF;
  - CIN: one 10 µF 50 V 1210 (datasheet minimum 4.7 µF ceramic; the table uses 2 × 4.7 µF)
    + 220 nF at the pins;
  - CBOOT 0.1 µF, CVCC 1 µF;
  - EN tied to VIN (70.3 V abs max). Current limit 2.4 A min, 3 A typ, 3.6 A max.
- 5 V budget: control module up to 1.2 A (its LDO's maximum), 3V3 LDO about 0.2 A,
  hub 0.2 A (PTC F103) = 1.6 A worst case.
- **LDL1117S33R** (the same LDO as the control module, 1.2 A) runs from that 5 V and feeds
  3V3 on all three boards over the bus. At about 150 mA it dissipates about 0.25 W.
- Stacking the LDO behind the buck is fine. If the master's 5 V fails, the race stops
  either way, because the control link runs through the same board.
- The LM5165 (3V3 per board) and the LMR16006 were dropped. The LMR16006 at 2.1 MHz
  violates its 80 ns minimum on-time at 24 V in.
- **Never populate the regulators on two boards:** their outputs would run in parallel
  over the bus.

### MCU decoupling (new rule, also written into the user template)

- One 4.7 µF per VDD side (C2, C4, C6).
- **2.2 µF on VCAP (C1).** The datasheet asks for 2.2 µF, ESR < 20 mΩ, ≥ 10 V.
- **2.2 µF on VREF+ (C8**, the cap sitting on pins 8/9).
- No cap on NRST.

On 2026-12-04 the user corrected C2 and C8: I had swapped them. Fixed here and in the
template.

The template also had **SWO on PA15 (pin 38). TRACESWO is PB3 (pin 39)**. This is fixed
in the template and here. The original template sheet is backed up at
`~/Documents/KiCad_Library/STM32C5_template_backup_2026-12-03/`.

### 24 V sense (VM_SNS): kept

VM_SNS = VM / 11 on PA1 costs three parts and gives the firmware three things:

- **"No 24 V / fuse blown" per board.** The slave boards' MCUs run from the bus 3V3, so
  they keep running when their own PSU is off or F101 is blown. Without VM_SNS that
  board would only see lanes that don't move.
- **Regen pump-up.** Braking cars push energy back into the bus; firmware coasts the
  lanes before the TVS starts clamping.
- **Lane voltage** = duty × VM, which tracks PSU sag under load.

### Schematic conventions (rev 3, from the user's rework)

- Capacitors carry their rating in a separate, visible **Voltage** field, under the value.
- Power nets are named **24V, 5V, 3V3** (no "+", no DVDD: there is no analog domain).
- Net classes colour the wires: **GND black, supplies red** (24V, 5V, 3V3, 5V_BUS, 5V_HUB,
  VIN_RAW, VIN_F).
- Real wires, left-to-right signal flow, one dashed box per function group with a title
  and a short note; title block with a 4-line sheet description.
- The schematic files in the repo are the source now: the generator scripts are retired.

## Review 2026-12-16 (datasheet pass)

Checked against: ST's STM32C5 DFP pin database (`STM32C5(3-4)2C(B-C)Ux_pinout.json` +
`D44F_peripherals.json`), TI SLVSF66A (DRV8874), SBOS318B (INA186), SNVSBF0C (LMR36520).
LDL1117, THVD1450 and Q101 were checked on 2026-12-03/04 and not re-read this time.

**MCU map: confirmed.** Every pin number matches the UFQFPN48 bonding, and every function
exists on its pin: ADC1 IN0/1/2/3/6, DAC1_OUT1/OUT2 on PA4/PA5, TIM8_CH3 PB5 (AF13),
TIM8_CH4N PB2 (AF3), USART1 TX/RX PB14/PB15 (AF4), USART2_RX PA12 (AF4), TIM1_CH1 PA8 (AF1),
TRACESWO PB3. TIM8_TRGO and TRGO2 are regular and injected ADC triggers.

**Buck: matches TI Table 8-1 (5 V, 400 kHz)** for L, COUT, RFBT/RFBB, CBOOT, VCC, EN and PG.
VOUT = 1.0 V × (1 + 100/24.9) = 5.02 V. L = 10 µH > LMIN = 0.42 × 5 / 400 k = 5.3 µH.
Ripple 0.99 A pp at 24 V in (the datasheet's own example picks 10 µH too). tON = 520 ns at
24 V, well above the 92 ns minimum; works from about 6 V in.
- TI lists CIN as 2 × 4.7 µF **effective** + 220 nF, for the full 2 A. One 10 µF 50 V 1210 keeps
  about 4-5 µF at 24 V. **Not added (decided 2026-12-16):** real load is about 0.5 A (input RMS
  ≈ 0.2 A), and the board's 24 V rail carries 220 µF + 10 µF bulk. Keep C104/C105 tight at VIN.

**DRV8874: pins, PMODE (high = PWM), IMODE (GND = fixed off-time, auto retry), CVCP 100 nF 16 V
to VM, CFLY 22 nF 50 V, nFAULT pull-up, VREF range (0-3.6 V) all match.** Current path: VM →
OUT1 HS → L → VF → shunts A/B → + rails → car → − rails → RET → OUT2 LS → PGND. IPROPI counts
drain-to-source LS current only, which is OUT2's LS in both drive and brake, so ITRIP sees the
motor current. AIPROPI error ±6 % at 1-2 A, so ITRIP is a backstop, the shunts measure.
- Datasheet: an input edge during tOFF ends tOFF early. At 100 kHz the off-time is therefore
  never 25 µs; the bridge re-drives every period and trips again after tBLK + tDEG ≈ 1.7 µs.
  For a stalled car (τ = L/R ≈ 6 µs) the current decays fast in brake and ITRIP regulates well.
  For a hard rail short (R ≈ 0.3-1 Ω, τ = 50-150 µs) it barely decays, so the current ratchets
  up to OCP (6 A min) and the DRV hiccups at 2 ms. Safe (OCP is built for it, nFAULT tells the
  firmware), but not a clean limit.
- **C206/C306 changed 10 nF → 1 nF (rev 7).** 10 nF with 1.8 kΩ (18 µs) slowed ITRIP. The datasheet
  suggests 10 nF only for motor-terminal transients, which the LC filter keeps away from the DRV.

**INA186A2: pins, gain 50, CM −0.2 to 40 V, 3.3 V supply all match.** The 1 kΩ before the 10 nF
keeps the output under its 1 nF load limit. TI recommends a buffered REF; our 300 Ω divider is
shared by four amplifiers, so crosstalk between channels stays well under 1 LSB.
- **REF changed 0.30 V → 0.99 V (rev 7, R413 100 Ω → 430 Ω):** range −1.3 A to +3.0 A (swing
  VS − 40 mV). Position stays readable while a car brakes (negative current splits the same way),
  and +3.0 A still covers a stall (the measured rails keep stall currents near 1 A anyway).

**Position from two feeds (model, 2026-12-16).** The + rail is a ring fed at A and B through
Rs (shunt + cable + clip, about 50 mΩ). The far half of the ring carries current too (A and B are
not at the same potential once Rs ≠ 0), but the ratio I_B/(I_A + I_B) stays **exactly linear**
in position. Rs only compresses and shifts it, by Rs against the rail. With the measured rails
(22 Nov: 12-93 Ω per rail around the loop) that is negligible: ratio 0.016 … 0.984 at 12 Ω,
0.002 … 0.998 at 93 Ω, and 1 m of extra feed cable (+12 mΩ) moves the midpoint by 0.2 %.
Unequal feed cables do not matter. Rail joints make the real curve non-linear (lane 4 left
especially), so the per-lane learned table stays. Noise: 1 LSB = 1.07 mA, so at 0.5 A one sample
resolves about 0.4 % of the ratio, 64 averaged samples about 0.05 %.

**No current = no position, unless the firmware keeps a little current flowing.** Plain coast
(Hi-Z) gives nothing. "Active coast" (firmware, no hardware change): keep the buck running with
a current loop targeting 0 A (the duty then tracks the car's back-EMF, so it feels like coasting)
and add a small voltage dither, e.g. ±0.5 V at about 1 kHz. The dither current (about 30 mA
through motor + rail) splits between A and B like the DC current; lock-in detection gives the
position every few ms. Braking (brake or regulated) is readable down to −1.3 A.

**Low lane voltage (12-15 V or less): works.** DRV VM ≥ 4.5 V, buck input ≥ about 6 V,
INA CM down to −0.2 V, TIM8 at 100 kHz gives 1440 steps (17 mV at 24 V). With a 24 V PSU and a
12 V cap, the duty is 50 %, the worst case the LC filter was sized for (1.28 A pp). A 15-18 V
PSU would also work unchanged and makes the voltage cap physical.

**What the car sees (estimate, 2026-12-16).** Source resistance of the new path, board to track:
DRV HS + LS about 0.28 Ω hot, L 67 mΩ, shunt, 1 m cables ≈ **0.35 Ω**, against several ohms for
the old transformers. The rails dominate: with two feeds the worst point adds (R_L + R_R)/8, the
lap average about 2/3 of that.

| Lane | Rails (22 Nov) | Worst / avg rail R | Car at worst point, 0.5 A, set 24 V / 14 V |
|---|---|---|---|
| 1 | 18 + 30 Ω | 6.0 / 4.0 Ω | 20.8 / 10.8 V |
| 2 | 16 + 16 Ω | 4.0 / 2.7 Ω | 21.8 / 11.8 V |
| 3 | 19 + 29 Ω | 6.0 / 4.0 Ω | 20.8 / 10.8 V |
| 4 | 93 + 12 Ω | 13.1 / 8.8 Ω | 17.3 / 7.3 V |
| 5 | 50 + 25 Ω | 9.4 / 6.2 Ω | 19.1 / 9.1 V |
| 6 | 25 + 15 Ω | 5.0 / 3.3 Ω | 21.3 / 11.3 V |

At the feed points the car gets the set voltage minus about 0.2 V. So the 24 V PSU can put
17-23 V on a car at full throttle, far above a 12 V motor. The practical cap is likely a set
voltage of 12-16 V; measure it on the track. Rail compensation (V_set = V_target + I × R_rail(x))
needs, for a 12 V target at the worst point: 14-17 V at 0.5 A on lanes 1, 2, 3, 5, 6 and 18.7 V on
lane 4; at 1 A, 16-18 V on lanes 1, 2, 3, 6, 22 V on lane 5, 25 V on lane 4. **So a 20 V PSU is
enough for 12 V motors once lane 4's joints are fixed.** The board works unchanged from about
12 V to 24 V. PSU choice (2026-12-16, not final): start with the 24 V 350 W unit on hand, measure
the voltage the cars want, then decide (20 V, or trim the 24 V unit down if it has a V-adj pot).
Fix lane 4's left rail joints first.

## Power budget

- PSU: 24 V 350 W (14.6 A, user 2026-12-16; earlier plan GST280A24). Measured rails keep stall
  currents near 1 A at 14 V, so 6 stalls fit; the old 6 × 3.4 A = 20 A figure assumed 24 V on a
  bare motor.
- Firmware must stagger the start ramps or lower ITRIP during the start.
- Keep a total budget across the boards, with the control module as arbiter.

## Open items

1. **Controller hub PCB:** next. Inputs for the Märklin 1594 (3 leads, wiring unknown),
   STM32C5, THVD1450 driver, LDL1117 from the 5 V on the cable, RJ45.
   - Measure the 1594 first: ohms between each pair of leads, released / half / full.
     Does any pair short when released (a brake contact)?
   - That decides how to read it, and whether the "drives like today" mode brakes or
     coasts on release.
2. **CubeMX2 check of the pin map** (rev 6: TIM8 CH4N + CH3 for the lanes, USART1 on
   PB14/PB15 AF4). Use the `stm32c542-ioc2` skill once the schematic is final.
3. **PCB:** 100 × 100 mm, 4-layer.
   - Run "Update PCB from schematic": the template PCB still holds C3/C5/C7.
   - Place L201/L301 (AMDLA1306S, 13.5 × 12.6 mm, PersonalLib:L_Abracon_AMDLA1306S)
     and the hybrid cap close to each DRV.
   - Keep the shunt Kelvin pairs short.
   - J401 (male) on the left edge, J402 (female) on the right edge, at the same height,
     origin on Edge.Cuts. Mounting holes at a fixed pitch so the chain lines up.
4. **Before ordering**, check on Mouser:
   - case sizes of EEE-FK1H470P / EEE-FK1H221P;
   - the XAL6060-103 Isat (needs > 3.6 A, the buck's max current limit);
   - the 1210 22 µF / 25 V part number.
5. **D101 position:** the user moved the TVS ahead of F101, to keep ESD from blowing the
   fuse. Claude's view: ESD can't blow a 10 A blade fuse (an 8 kV pulse is about
   1e-4 A²s against the fuse's tens of A²s), and with the TVS ahead of the fuse a TVS
   that fails short (wrong PSU, long overvoltage) shorts the PSU with no fuse to clear
   it. Fuse first, then the TVS, is the usual order. Not decided.
6. **Control module side:**
   - Dupont jumpers from the master's J401 pins 1-8 to J1 + J302 (1×2 and 1×6 housings);
   - a `power_link` node class;
   - time beacons over UART so power-board samples line up with lap crossings;
   - the reflexes in SYSTEM_ARCHITECTURE §12.2.

## BOM (Mouser, per board unless noted)

| Ref (lane x2) | Part | MPN |
|---|---|---|
| U201/U301 | Motor driver | TI DRV8874PWPR |
| L201/L301 | 47 µH, Irms 5.7 A, Isat 6.8 A (-30 %), 67 mΩ max, molded | Abracon AMDLA1306S-470MT |
| R205/206/305/306 | 15 mΩ 1 % 1 W 2512 | Vishay WSL2512R0150FEA |
| U202/203/302/303 | Current-sense amplifier | TI INA186A2IDCKR |
| C203/C303 | 100 µF 50 V hybrid | Panasonic EEH-ZA1H101P |
| C202, C207, C208 (+3xx), C102 | 10 µF 50 V X7R 1210 | Murata GRM32ER71H106KA12L |
| C209/C309 | 47 µF 50 V electrolytic (damper) | Panasonic EEE-FK1H470P (check size) |
| R204/R304 | 1.0 Ω 1206 (damper) | — |
| D201/202/301/302 | TVS 24 V bidirectional, SMA | Littelfuse SMAJ24CA |
| J201/J301, J202/J302 | Track terminals, 2-pole 5.0 mm each: J201 = A+ (FEED_A) / A- (RET), J202 = B+ (FEED_B) / B- (RET) | Same Sky TB002-500-02BE (PersonalLib:CUI_TB002-500-02BE) |
| TP201–203/301–303 | Test points | — |
| TP2–TP5 | Spare-GPIO solder pads, 2.0 mm round SMD (TestPoint_Pad_D2.0mm) | — |
| Q101 | P-FET reverse protection | Infineon IPD50P04P4L11ATMA2 |
| D101 | TVS SMB bidirectional | Littelfuse SMBJ24CA |
| D102 | Zener 12 V SOD-123 | onsemi MMSZ5242BT1G |
| C101 | 220 µF 50 V | Panasonic EEE-FK1H221P (check size) |
| J101 | Power terminal 2-pole 5.0 mm | Same Sky TB002-500-02BE (PersonalLib:CUI_TB002-500-02BE) |
| F101 + fuse | Mini blade holder + 10 A ATM fuse | Keystone 3568 + Littelfuse 0297010.WXNV |
| J401 | 1×15 straight male header 2.54 mm, laid flat (left edge) | any 1×15 straight pin header |
| J402 | 1×15 straight female socket 2.54 mm, laid flat (right edge) | any 1×15 straight socket, 8.5 mm body |
| R415 | 10 k 0402 (CHAIN_IN pull-up) | — |
| D104 / R106 | 24 V present LED, green 0603 + 12 k 0603 (about 1.8 mA, all boards) | Wurth 150060VS75000 |
| TP101-TP104 | THT probe pads 24V, 5V, 3V3, GND (2 mm pad, 1 mm hole, multimeter tip) | — |
| MCU sheet | As the template; C1/C8 2.2 µF | Murata GRM155R61A225KE95D |
| **Master board only** | | |
| U101 | 5 V buck, 2 A | TI LMR36520ADDAR |
| L101 | 10 µH | Coilcraft XAL6060-103MEB (check Isat) |
| C104 / C105 | 10 µF 50 V 1210 / 220 nF 50 V 0603 | Murata GRM32ER71H106KA12L / GRM188R71H224KAC4D |
| C108 / C109 | 22 µF 25 V 1210 | Murata GRM32ER71E226KE15L (check) |
| U102 | 3V3 LDO | ST LDL1117S33R |
| D103 | Schottky 40 V 3 A | Nexperia PMEG4030ER |
| F103 | PTC 0.2 A hold (hub feed) | Bourns MF-NSMF020-2 |
| D401–404, D406 | ESD 5.5 V bidirectional, 0402 (DPY) | TI TPD1E10B06DPYR |
| R404 | 1 k 0402 (RSP pull-up) | — |
| J2 | 2×5 1.27 mm THT male header, ARM Cortex 10-pin SWD (debug) | any 2×5 1.27 mm THT pin header; check the pin pitch and pad size against the chosen part |
| **Hub-port board only** | | |
| J405 | RJ45 (to the hub), unshielded, tab down | Adam Tech MTJ-889X1 (PersonalLib:RJ45_AdamTech_MTJ-889X1_Horizontal) |
| U401 | RS-485 receiver | TI THVD1450DR |
| R409 | 120 Ω 0603 termination | — |

## Pin check (netlist vs datasheet, 2026-12-03)

Every IC pin was checked against the datasheet pin table and application circuit,
not against symbol names:

- DRV8874 (SLVSF66A pin table + Table 1);
- INA186 DCK (SBOS318B Table 5-1: 1 REF, 2 GND, 3 VS, 4 IN+, 5 IN−, 6 OUT;
  IN+ on the bus side for high-side sensing);
- LM5165Y (Table 5-1 + Design 4);
- TMUX1108 (Table 5-1, Table 7-1; VSS to GND for a single supply);
- 74LVC2G08 DCU;
- IPD50P04P4L-11 DPAK (1 G, 2 D tab, 3 S);
- 2026-12-04 additions:
  - LMR36510 (SNVSBD7B Table 5-1: 1 PGND, 2 VIN, 3 EN, 4 PG, 5 FB, 6 VCC, 7 BOOT, 8 SW, plus pad);
  - LMR36520 (SNVSBF0C Table 5-1: identical pinout, so the LMR36510 symbol is reused);
  - LDL1117 (DS12022 Table 1: 1 GND, 2 VOUT/tab, 3 VIN);
  - THVD1450 D package (SLLSEY3E: 1 R, 2 /RE, 3 DE, 4 D, 5 GND, 6 A, 7 B, 8 VCC):
    receiver with /RE = DE = D = GND, driver with /RE = DE = 3V3.

The INA186 symbol is new in PersonalLib (`INA186xxDCK`), built from the datasheet pin
table. The library backup is `PersonalLib.kicad_sym.bak-2026-12-03`.
