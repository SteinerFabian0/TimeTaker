# Controller Hub — design notes

Started 2026-12-15 (RJ45 only). Schematic and first placement on 2026-12-16. KiCad project:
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
  - test points and the status LED.

  Those parts carry `Populate = MASTER board only`.
- **Side boards:** one sits left of the master and one sits right of it. Each connects to
  the master by a straight male–male cable between the side sockets.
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

Per controller:

- **Main terminal:** the two leads that carry the throttle, in either order. Pin 1 = GND,
  pin 2 = IN.
- **IN:** TPD1E10B06 ESD, a 100k weak pull-up (always fitted), and a 1k pull-up through
  jumper **RHEO** (JP201 / JP211).
- **Third (brake) lead → HOLD on J202:** 1k to 3V3, plus ESD.
  - **Never GND.** With HOLD on GND, a brake contact that shorts the wiper to HOLD on
    release would read as **full throttle** in one of the two lead orders.
  - With HOLD on 3V3 through 1k, a released trigger reads idle in either order, and at
    most 3.3 mA flows.

| Controller type | Wiring | RHEO jumper | Reads |
|---|---|---|---|
| 2-wire rheostat (1590/1591) | both leads in the main terminal | fitted | full = 0 V, released (open) = 3.3 V idle |
| Rheostat + brake (3 leads) | throttle pair in main, brake lead in HOLD | fitted | as above; release = idle in either lead order |
| Potentiometer (3 leads) | end → GND, wiper → IN, other end → HOLD (1k to 3V3) | **removed** | 0 … about 3.0 V |
| Electronic (needs supply) | not supported | — | — |

- **Idle is the open / 3.3 V end of the scale.** An unplugged controller, an empty socket
  and a released trigger all read idle, so every fault means coast.
- 0–100 Ω across the 1k pull-up gives 0–0.3 V, which is a few hundred ADC counts and plenty
  for a throttle.
- **Firmware calibrates per lane:** "squeeze fully, release" learns both endpoints and the
  direction.
- **Setup must show the live raw value**, and the lane is not armed unless "released"
  reads idle.

## Routing jumpers and side sockets

- **JP202 (A) and JP212 (B), 1x3 each, kept apart so a jumper can't bridge A to B:**
  - 1-2 = to the LEFT socket;
  - 2-3 = to the RIGHT socket;
  - open = this board's own MCU (master).
- The shared middle pin means only one direction can be fitted at a time.
- **Side boards jumper toward the master:** the left board uses 2-3 (right), the right
  board uses 1-2 (left).
- **J204 (left) / J205 (right):** female 1x7 laid flat at the edge (`PinHeaderSMD_Side`
  EdgeLeft / EdgeRight).
- Pinout, pin 1 at the top on both edges, so a straight cable connects pin k to pin k:

| Pin | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|
| Net | GND | L_A / R_A | GND | L_B / R_B | GND | 3V3 | GND |

- The side boards get their 3V3 from the master's LDO through these sockets.
- L_A, L_B, R_A and R_B each have a 100k pull-up (R221–R224), so an empty socket reads idle.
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
  - Load is about 80 mA worst case: MCU about 15 mA, driver into 120 Ω about 25 mA, six
    1k pull-ups at full throttle about 20 mA, HOLD paths up to 20 mA.
- **Hot-plug:** the 7 m cable (a few µH) into 10 µF is overdamped by F103 plus the cable
  resistance (several Ω), so 5V_HUB doesn't overshoot past the LDO's 6.5 V.

## MCU pin map (STM32C542, QFN-48, template placement)

| Pin | Port | Net | Function |
|---|---|---|---|
| 10–15 | PA0–PA5 | ADC_CA, ADC_CB, ADC_LA, ADC_LB, ADC_RA, ADC_RB | ADC1 IN0–IN5 |
| 27 | PB14 | THR_TX | USART1_TX, AF4 |
| 28 | PB15 | RET_RX | USART1_RX, AF4, from U103 through R104 47R |
| 29 | PA8 | LED_STATUS | Output, through R102 1k to D101 |
| 34/37/39/7 | PA13/PA14/PB3/NRST | SWD | J1 Tag-Connect + J2 10-pin 1.27 mm (copied from the power board) |

Change the pin map after placement, to get the fewest crossings, as was done on the power
board.

## Open items

1. **Placement and routing.** The terminals and side sockets are placed. Everything else
   is staged to the right of the board outline. The template's leftover C3/C5/C7 were
   removed.
2. **The 1594:** measure it when one is available. Then check the brake-lead assumption and
   the 1k pull-up value. If the rheostat is under about 50 Ω, fit 470 Ω instead.
3. **The frame format:** 6 × 12 bit + sequence number + CRC at 500 Hz. Define it with the
   power board's `power_link` work.
4. **Silkscreen:** "A", "B", "BRAKE A | B" at the terminals; arrows L / R at the route
   jumpers; "MASTER = middle".
5. Run a CubeMX2 check of the pin map once placement is final.
