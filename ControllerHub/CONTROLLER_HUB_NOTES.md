# Controller Hub — design notes

Started 2026-12-15 (RJ45 only). Schematic and first placement on 2026-12-16, input redesign (passive side boards, switched pull-ups) on 2026-12-19. KiCad project:
`ControllerHubPCB/ControllerHub.kicad_pro`, from the `STM32C5` template.

## What the hub does

- It reads up to six hand controllers at the seats and sends their throttle positions to
  the power board, as RS-485 frames over one 7 m Cat5 cable.
- The controllers are **inputs only**. The power board drives the lanes.

## Boards

- **The same PCB three times, two controllers per board.** It's 100 × 70 mm, centred on
  x = 100, with the bottom edge at y = 150.
- **Master = the middle board.** It is the only board with these parts:
  - U1 (MCU) and its sheet;
  - the RJ45 J101 and the RS-485 driver U101;
  - the 3V3 LDO U102;
  - the ADC filters R231–R236 and C231–C236;
  - all input conditioning: the 100k idle pull-ups, the HOLD 1k pull-ups and the six
    pull-up switch channels (Q201–Q224 with their resistors);
  - test points and the status LED.

  Those parts carry `Populate = MASTER board only`.
- **Side boards are passive (2026-12-19):** only the screw terminals, the TPD1E10B06 ESD
  diodes and the bridged solder jumpers JP1–JP4 are fitted. One side board sits left of the
  master and one right of it. Each connects to the master by a straight male–male cable
  between the side sockets and forwards its raw controller leads.
- **Six lanes is the hard limit** (decided 2026-12-16).

## Bottom edge: three screw terminals (Same Sky TB002-500-02BE)

| Terminal | Position | Pin 1 | Pin 2 |
|---|---|---|---|
| J201 | left, centre x = 62.5 | GND | IN_A (controller A throttle) |
| J202 | centre, x = 100 | HOLD_A (A's third lead) | HOLD_B (B's third lead) |
| J203 | right, centre x = 137.5 | GND | IN_B (controller B throttle) |

The wire entry faces the bottom board edge.

## Inputs: one ADC channel per controller, any controller topology

The Märklin 1594 wiring is unknown (no unit to measure). The 1590/1591 Sprint controllers
are 2-wire rheostats in series with the motor: two wires to the track clip, two to the
transformer. A 3-lead controller is most likely a rheostat plus a brake contact that shorts
the wiper to the brake lead on release.

Per controller (all conditioning on the master, redesigned 2026-12-19):

- **Main terminal:** the two leads that carry the throttle, in either order. Pin 1 = GND,
  pin 2 = IN.
- **IN:** TPD1E10B06 ESD at the terminal (all boards), then on the master a 100k weak pull-up
  (always) and a **switched pull-up**: one DMP2200UDW dual P-FET (SOT-363) per channel,
  source on 3V3, gate straight from an MCU GPIO (low = on), drains through 680R and 330R
  to IN. This replaces the RHEO pin header (JP201 / JP211, removed).
- **Third (brake) lead → HOLD on J202:** ESD at the terminal, 1k to 3V3 on the master.
  - **Never GND.** With HOLD on GND, a brake contact that shorts the wiper to HOLD on
    release would read as **full throttle** in one of the two lead orders.
  - With HOLD on 3V3 through 1k, a released trigger reads idle in either order, and at
    most 3.3 mA flows.

| Gates on | Pull-up on IN | Use |
|---|---|---|
| none | 100k only | potentiometer (end → GND, wiper → IN, other end → HOLD) |
| PU1 | 680 Ω | rheostats around 0.5–1.5 k |
| PU2 | 330 Ω | rheostats around 200–700 Ω |
| both | 222 Ω | low-ohm rheostats (Sprint 0–100 Ω gives about 0–1 V) |

- Two resistors can't give three widely spaced values (span = 1 + R1/R2), and a pull-up
  within about 2× of the rheostat's maximum costs little resolution, so the window sits low
  for motor-current rheostats. The values are only resistors and can change after the 1594
  is measured.
- **The pull-up is chosen in the laptop GUI.** The power board stores it and sends it to the
  hub over the return channel at boot and on change, so the hub firmware stays stateless.
- **No gate pull-ups:** in reset the gates float, but a FET that turns on can only pull IN
  toward 3V3 (= released), and the hub sends no frames in reset, so the power board keeps
  the lanes off.
- Worst case all six channels at 222 Ω, full throttle: 6 × 15 mA = 90 mA from the LDO.
- **Idle is the open / 3.3 V end of the scale.** An unplugged controller, an empty socket
  and a released trigger all read idle, so every fault means coast.
- **Firmware calibrates per lane:** "squeeze fully, release" learns both endpoints and the
  direction.
- **Setup must show the live raw value**, and the lane is not armed unless "released"
  reads idle.
- Discussed and not done: auto-detecting miswired leads (full version needs every terminal
  switchable to GND / pull-up / sense: 54–72 FETs and 18 ADC inputs). The cheap middle
  ground (also sense HOLD with the ADC, then diagnose swaps) is still possible later.

## Routing jumpers and side sockets

- **Four 3-pad solder jumpers per board, L – own – R:** JP1 = IN_A, JP2 = IN_B,
  JP3 = HOLD_A, JP4 = HOLD_B.
  - **Side board:** bridge all three pads with one blob. The lead goes to both sockets;
    only the socket facing the master is plugged in, so either side board works on either
    side.
  - **Master:** leave open.
  - A 2-pad jumper is not possible: on the master the left and right socket nets are
    different channels and must stay apart.
- **J204 (left) / J205 (right):** female 1x7 laid flat at the edge (`PinHeaderSMD_Side`
  EdgeLeft / EdgeRight).
- Pinout, pin 1 at the top on both edges, so a straight cable connects pin k to pin k:

| Pin | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|
| Net | GND | L_IN_A / R_IN_A | L_HOLD_A / R_HOLD_A | GND | L_IN_B / R_IN_B | L_HOLD_B / R_HOLD_B | GND |

- No 3V3 on the link any more: the side boards have no active parts.
- L_IN_A … R_IN_B each have a 100k pull-up (R221–R224), so an empty socket reads idle.
  The side HOLD lines get their 1k on the master (R225–R228).
- ADC filters (master only): 4.7k + 100 nF, about 340 Hz. Firmware oversamples and sends
  frames at 500 Hz.

## Link to the power board (J101, U101)

- **J101** is an Adam Tech MTJ-889X1. It matches power board J405 1:1 over a straight Cat5:

| Pins | Use |
|---|---|
| 1/2 | THR_A / THR_B |
| 4/7 | 5V_HUB, from the power board's PTC F103 (0.2 A) |
| 5/8 | GND |
| 3/6 | RET_A / RET_B: return channel power → hub (added 2026-12-16) |

- **U101 MaxLinear MXL83112E-ADA-R, transmit only** (2026-12-16: the THVD1450 was out of
  stock and the THVD1410 too expensive; same SOIC-8 pinout, THVD1450D symbol reused; 3-5.5 V,
  500 kbps, advanced fail-safe, ±8 kV IEC contact ESD). DE and RE are tied to 3V3, R is
  unused, and D is driven by USART1_TX on PB14 (AF4).
  - D has no internal pull-up (unlike the THVD14xx), so **R103 10k 0402 pulls THR_TX to
    3V3**: an MCU in reset or unprogrammed leaves the line idle, with A > B. Master only,
    like U101.
- Termination is only at the receiver (power board R409). R101 is an optional source-end
  120R, DNP.
- **U103 MXL83112E, return channel receiver (added 2026-12-16), master only.** /RE, DE
  and DI tied to GND. A/B from J101 pins 3/6 with R105 120R termination here. RO goes
  through R104 47R to RET_RX = PB15 (USART1_RX, AF4), so USART1 is now full duplex: TX
  throttle frames out, RX return data (e.g. LED commands for the controllers) in.
  The receiver's fail-safe keeps RO high with the cable unplugged. C104 100 nF.
- **U102 TPS7A2033PDBVR**, the Yuhka hub's LDO:
  - 300 mA, high PSRR, VIN 1.6–6.0 V (6.5 V absolute max). IN and EN are tied together.
  - C102 is 10 µF on 5V_HUB; C103 is 4.7 µF on 3V3. The datasheet asks for an effective
    0.47–200 µF with ESR under 100 mΩ.
  - The LDL1117 was not used: 1.2 A in SOT-223 is far more than the hub needs.
  - Load is about 150 mA worst case: MCU about 15 mA, driver into 120 Ω about 25 mA, six
    switched pull-ups at 222 Ω and full throttle about 90 mA, HOLD paths up to 20 mA.
- **Hot-plug:** the 7 m cable (a few µH) into 10 µF is overdamped by F103 plus the cable
  resistance (several Ω), so 5V_HUB doesn't overshoot past the LDO's 6.5 V.

## MCU pin map (STM32C542, QFN-48, template placement)

| Pin | Port | Net | Function |
|---|---|---|---|
| 10–15 | PA0–PA5 | ADC_CA, ADC_CB, ADC_LA, ADC_LB, ADC_RA, ADC_RB | ADC1 IN0–IN5 |
| 27 | PB14 | THR_TX | USART1_TX, AF4 |
| 28 | PB15 | RET_RX | USART1_RX, AF4, from U103 through R104 47R |
| 29 | PA8 | LED_STATUS | Output, through R102 1k to D101 |
| 1, 2 | PE2, PC13 | PU1_LA, PU2_LA | pull-up gates, left board A (low = on) |
| 3, 4 | PC14, PC15 | PU1_LB, PU2_LB | pull-up gates, left board B |
| 5, 6 | PH0, PH1 | PU1_CA, PU2_CA | pull-up gates, own A (no HSE crystal on the hub) |
| 16, 17 | PA6, PA7 | PU1_CB, PU2_CB | pull-up gates, own B |
| 18, 19 | PB0, PB1 | PU1_RA, PU2_RA | pull-up gates, right board A |
| 20, 21 | PB2, PB10 | PU1_RB, PU2_RB | pull-up gates, right board B |
| 34/37/39/7 | PA13/PA14/PB3/NRST | SWD | J1 Tag-Connect + J2 10-pin 1.27 mm (copied from the power board) |

The gate pins are the 12 free pins on the two QFN edges that face the inputs on the PCB
(lower-left edge: left board + own A, lower-right edge: own B + right board). PC13–PC15
are low-drive backup-domain pins, which is fine for DC gate drive. PU1 = 680R gate,
PU2 = 330R gate.

## Open items

1. **Placement and routing.** The terminals and side sockets are placed. Everything else
   is staged to the right of the board outline. The template's leftover C3/C5/C7 were
   removed.
2. **The 1594:** measure it when one is available. Then check the brake-lead assumption and
   whether 680R / 330R suit it.
3. **PCB after the 2026-12-19 input redesign:** run Update PCB from Schematic. JP201/JP211
   go away; Q201–Q224, R204/R214, R225–R228, R241–R248 and JP3/JP4 are new; R202/R212
   are now 680R. Place the six channels and route the 12 gate lines.
4. **The frame format:** 6 × 12 bit + sequence number + CRC at 500 Hz. Define it with the
   power board's `power_link` work.
5. **Silkscreen:** "A", "B", "BRAKE A | B" at the terminals; "SIDE: bridge all / MASTER:
   open" at JP1–JP4; "MASTER = middle".
6. Run a CubeMX2 check of the pin map once placement is final.
7. Order DMP2200UDW-13 (Mouser), 6 per master. None in the inventory.
