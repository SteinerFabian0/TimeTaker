# Power Module — design notes

Started 2026-12-03, revised 2026-12-04 (master board, controller hub, no AND gates or mux). KiCad project: `PowerModulePCB/PowerModule.kicad_pro`, from the
`STM32C5` user template. The schematic is a first draft: every pin is netted
with a short stub and a label, so the placement still needs tidying. ERC is clean
and the netlist has been checked against each IC's datasheet pin table (see the end of this file).

The 22 Nov chat summary (track measurements, PSU choice) was an input. Each point
below was decided again on the electrical merits.

## What the board does

- **2 lanes per board, 3 boards for 6 lanes.** The boards are identical and the DIP
  switch sets the ID: ID n drives lanes 2n+1 and 2n+2.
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
- **One board is the "master".** The PCBs are identical, but only the master gets these
  populated (parts marked `Populate = MASTER board only`):
  - 5 V buck + 3V3 LDO, whose 3V3 feeds all three boards over the board bus;
  - 5 V and the UART/EN/FAULT link to the control module;
  - the hub RJ45 with the RS-485 receiver.

## Sheets

| Sheet | File | Content |
|---|---|---|
| MCU | `stm32c542.kicad_sch` | Template MCU, decoupling per the new rule, pin labels |
| Power | `power.kicad_sch` | 24 V in, fuse, TVS, reverse-polarity P-FET, bulk, VM sense; master only: 5 V buck, 3V3 LDO, 5 V to the control module and the hub |
| Lane 1 / Lane 2 | `lane.kicad_sch` (**one file, two instances**) | DRV8874 buck, LC filter + damper, 2× shunt + INA186, TVS, terminals, test points |
| Bus, links and IO | `io.kicad_sch` | 2×6 board bus in/out, control module headers, hub RJ45 + RS-485, DIP ID, LED, INA reference, NTC (no fan, removed 2026-12-04) |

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
  **Firmware caps ITRIP at 3.5 A** (rev 4): the 47 µH inductor is sized for that peak.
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
  - Peak current is ITRIP + 0.64 A ≈ 4.1 A at the 3.5 A firmware cap, under Isat.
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
  footprint already has them). TH1 sits between the two drivers.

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
- **Shunt: 15 mΩ, 1 W, 2512.** With G = 50 that is 0.75 V/A. **REF = 0.30 V**, so the
  range is −0.4 A to +3.9 A, with 1 LSB ≈ 1.1 mA. At 4 A the shunt dissipates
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
- The DRV nFAULT (OCP or thermal) and the chopping flag go to EXTI.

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

- Each board has 4 shunt amplifiers, VM, an NTC, 2 DACs, 4 PWM/IN lines,
  2 fault lines and the ITRIP loop. All of it stays local. Only UARTs leave the board.
- One master STM would have to send PWM and microvolt-level analog over cables to
  the other boards.
- The C5's ADC is full with 2 lanes (next point).
- Identical boards are interchangeable spares.

### ADC budget (STM32C5, 48-pin)

The C5 has **one ADC with only 8 external channels** on 48 pins: IN0–IN7. PB0/PB1
duplicate IN6/IN7. The DAC outputs take PA4/PA5. With the mux gone this is all of it:

| Pin | Signal | Rate |
|---|---|---|
| PA0 / PA1 | L1 I_A / I_B | Fast, triggered from TIM1 at mid-PWM |
| PA2 / PA3 | L2 I_A / I_B | Fast |
| PA7 | VM_SNS | Fast (regeneration backstop) |
| PA6 | NTC (between the drivers) | Slow (derating before the DRV's thermal shutdown) |
| PA4 / PA5 | DAC → L1 / L2 VREF (ITRIP) | — |

No longer measured (no channel left):

- **Lane voltage:** VOUT ≈ duty × VM − I × 0.2 Ω, and VM is measured.
- **IPROPI:** the DRV still uses it for ITRIP. The shunts measure the current, and TP1 is
  there for checking it on the bench.
- **INA_REF:** offsets are calibrated in coast instead.

### MCU pin map (preliminary, to be checked in CubeMX2)

| Function | Pins |
|---|---|
| Lane control | IN2 (PWM) = PA9 TIM1_CH2 (L1), PA10 TIM1_CH3 (L2). IN1 = PA8 (L1), PA11 (L2) |
| Sleep | **nSLEEP = PB12 (L1), PB13 (L2), driven directly** (no AND gate) |
| Faults | nFAULT PB4 / PB9. LINK_EN in PB14, LINK_FAULT out (open drain) PB15 |
| Control link | USART1: TX PB6 (open drain), RX PB7 |
| Hub link | USART2: **RX PA12 = BUS_THR** (throttle frames, every board), TX PB10 = HUB_TX (master, future seat lights) |
| Board ID | PC13, PC14, PE2 |
| Misc | LED PB2. SWO PB3. PB5 and PA15 are spare (the fan was removed) |
| Spare | PB0, PB1 (they share ADC channels: digital use only), PB8, PC15, PH0, PH1 |

### Board bus, control link and hub link

**Board-to-board bus.** Each board has a 2×6 IDC box header IN and OUT, bussed pin to
pin and joined by short ribbons:

| Pins | Signal |
|---|---|
| 1, 2 | 3V3 (from the master's LDO) |
| 3, 5, 7, 9, 12 | GND |
| 4 | CMD |
| 6 | RSP |
| 8 | THR |
| 10 | EN |
| 11 | FAULT |

Each board keeps its own 24 V input (star wiring from the PSU), so only logic crosses
the ribbon.

**Control module (master board).** J403 is a 1×8 header wired 1:1 to control module
J302:

| J403 pin | Signal |
|---|---|
| 1 | EN |
| 2 | FAULT |
| 3 | GND |
| 4 | RSP → control RX |
| 5 | CMD ← control TX |
| 6 | GND |
| 7, 8 | Not connected |

J404 (1×2) goes to the control module's **J1**: pin 1 GND, pin 2 VBUS_F (after its PTC,
into its LDL1117). So the control module runs from the power module with no USB at
all, and the laptop pairs over BLE.

- **Laptop plugged in as well:** J1 is wired straight to the control module's USB VBUS.
  D103 (Schottky) makes our 5 V arrive about 0.45 V lower, so the laptop's 5 V takes over
  and neither side back-feeds the other.
- **No fuse in this feed (rev 3, 2026-12-04).** The control module's LDL1117 can draw
  1.2 A (lanes, plus anything added to its 3V3 later), and the feed has to pass that.
  A PTC that holds 1.2 A trips at about 2.4 A, which is above the buck's own current
  limit (2.4 A min, 3 A typ), so it could never trip first. The buck's limit protects
  this short cable; a short here stops the race either way. The old 0.75 A PTC (F102)
  is gone.

The link itself:

- TTL UART, multidrop. CMD runs from the control module to all boards. RSP is the
  open-drain USART TX of every board, with a 10 k pull-up per board.
- 100 Ω series resistors and ESD sit on the lines that leave the boards.
- No galvanic isolation: one PSU feeds everything, so the link GND is the only ground
  between the boxes. The old transformers that made isolation necessary are gone.

**No AND gates (decided 2026-12-04).**

- The DRV8874's IN1, IN2 and nSLEEP have internal pull-downs (datasheet), so a board in
  reset, unprogrammed or with a dead MCU keeps its lanes asleep.
- What remains is a firmware bug that drives a lane while the control module says off.
  The worst case is a car at full speed into the first corner, at 24 V SELV.
- Firmware therefore must gate every lane on LINK_EN, and run a watchdog plus a link
  timeout (no CMD or THR frames → coast).
- LINK_EN keeps its 100 k pull-down, so an unplugged cable reads as "off". JP1 =
  standalone (bench) mode.

**Controller hub (master board).** J405 is an RJ45 for a 7 m Cat5 patch cable:

| Pair | Use |
|---|---|
| 1–2 | Throttle frames, hub → power, RS-485 |
| 3–6 | Power → hub, reserved for seat lights (U402 driver DNP) |
| 4–5, 7–8 | 5 V + GND to power the hub, through PTC F103 (0.2 A) |

- **U401 THVD1450:** ±18 kV IEC ESD and internal open/short/idle failsafe, so the
  line needs no bias resistors, only R409 = 120 Ω termination.
- Its output drives BUS_THR to every board's USART2_RX, so one receiver serves all
  three boards.
- **Why RS-485 and not TTL:** 7 m between boxes, ground offset, people touching the
  controllers.
- **Why not Ethernet:** a PHY, magnetics and a network stack to move 70 kbit/s.
- **Frame rate: 500 Hz.** 6 × 12 bit + sequence number + CRC ≈ 14 bytes ≈ 70 kbit/s.
  It adds about 2–3 ms of delay, against up to 20 ms at 50 Hz.

### 24 V input

| Part | Choice and reason |
|---|---|
| Connector | Phoenix MKDS screw terminal, 13.5 A. The PSU is wired in a star from a distribution block, with no pass-through between boards. |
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

VM_SNS = VM / 11 on PA7 costs three parts and gives the firmware three things:

- **"No 24 V / fuse blown" per board.** The slave boards' MCUs run from the bus 3V3, so
  they keep running when their own PSU is off or F101 is blown. Without VM_SNS that
  board would only see lanes that don't move.
- **Regen pump-up.** Braking cars push energy back into the bus; firmware coasts the
  lanes before the TVS starts clamping.
- **Lane voltage** = duty × VM, which tracks PSU sag under load.

### Schematic conventions (rev 3, from the user's rework)

- Capacitors carry their rating in a separate, visible **Voltage** field, under the value.
- Power nets are named **24V, 5V, 3V3** (no "+", no DVDD: there is no analog domain).
- Net classes colour the wires: **GND black, supplies red** (24V, 5V, 3V3, 5V_CM, 5V_HUB,
  VIN_RAW, VIN_F).
- Real wires, left-to-right signal flow, one dashed box per function group with a title
  and a short note; title block with a 4-line sheet description.
- The schematic files in the repo are the source now: the generator scripts are retired.

## Power budget

- The PSU (GST280A24, 11.67 A) cannot stall 6 cars at once (6 × 3.4 A = 20 A).
- Firmware must stagger the start ramps or lower ITRIP during the start.
- Keep a total budget across the boards, with the control module as arbiter.

## Open items

1. **Controller hub PCB:** next. Inputs for the Märklin 1594 (3 leads, wiring unknown),
   STM32C5, THVD1450 driver, LDL1117 from the 5 V on the cable, RJ45.
   - Measure the 1594 first: ohms between each pair of leads, released / half / full.
     Does any pair short when released (a brake contact)?
   - That decides how to read it, and whether the "drives like today" mode brakes or
     coasts on release.
2. **CubeMX2 check of the pin map.** Use the `stm32c542-ioc2` skill once the
   schematic is final.
3. **PCB:** 100 × 100 mm, 4-layer.
   - Run "Update PCB from schematic": the template PCB still holds C3/C5/C7.
   - Place L201/L301 (AMDLA1306S, 13.5 × 12.6 mm, PersonalLib:L_Abracon_AMDLA1306S)
     and the hybrid cap close to each DRV.
   - Keep the shunt Kelvin pairs short.
   - Put the IDC IN/OUT headers on opposite edges so the boards chain side by side.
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
   - a cable from J403/J404 to J302/J1;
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
| J201/J301 | Track terminal 4-pole 5.08 | Phoenix 1715747 |
| TP201–203/301–303 | Test points | — |
| Q101 | P-FET reverse protection | Infineon IPD50P04P4L11ATMA2 |
| D101 | TVS SMB bidirectional | Littelfuse SMBJ24CA |
| D102 | Zener 12 V SOD-123 | onsemi MMSZ5242BT1G |
| C101 | 220 µF 50 V | Panasonic EEE-FK1H221P (check size) |
| J101 | Power terminal 2-pole 5.08 | Phoenix 1715721 |
| F101 + fuse | Mini blade holder + 10 A ATM fuse | Keystone 3568 + Littelfuse 0297010.WXNV |
| J401/J402 | 2×6 IDC box header (bus in/out) | Amphenol T821112A1S100CEU (or any 2×6 shrouded) |
| D401–404 | ESD | onsemi ESD9B5.0ST5G |
| SW401 | DIP 3 | CTS 219-3MST |
| TH401 | NTC 10 k 0603 | Murata NCP18XH103F03RB |
| MCU sheet | As the template; C1/C8 2.2 µF | Murata GRM155R61A225KE95D |
| **Master board only** | | |
| U101 | 5 V buck, 2 A | TI LMR36520ADDAR |
| L101 | 10 µH | Coilcraft XAL6060-103MEB (check Isat) |
| C104 / C105 | 10 µF 50 V 1210 / 220 nF 50 V 0603 | Murata GRM32ER71H106KA12L / GRM188R71H224KAC4D |
| C108 / C109 | 22 µF 25 V 1210 | Murata GRM32ER71E226KE15L (check) |
| U102 | 3V3 LDO | ST LDL1117S33R |
| D103 | Schottky 40 V 3 A | Nexperia PMEG4030ER |
| F103 | PTC 0.2 A hold (hub feed) | Bourns MF-NSMF020-2 |
| J403 / J404 | 1×8 / 1×2 pin header (to control J302 / J1) | — |
| J405 | RJ45 (to the hub) | Amphenol 54602-908LF |
| U401 (U402 DNP) | RS-485 receiver (driver) | TI THVD1450DR |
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
