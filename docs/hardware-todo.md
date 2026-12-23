# Hardware to-do

The work list for the physical device. [hardware.md](hardware.md) is the answer sheet — what the
Furby *is*; this is the question list — what still has to be done to it, and where each answer
goes when it comes back.

Grouped by the tool in your hand, because that is how the work actually batches: an afternoon at
the computer, an afternoon with the case open, an afternoon at the bench. Items disappear from
this file when they are done; the result lives in `hardware.md`.

---

## 1. At the computer — rework the Fritzing design

The design is a *transcription* of the built circuit, and transcription slips have already shown
up. Reworking it is worth doing before it is trusted any further.

| # | Task | Why |
| --- | --- | --- |
| 1.1 | **Remove the DFPlayer Mini** and everything that only serves it | Dropped by [ARCH-D1](FSD.md#51-arch-d1--firmware-framework); all speech is live TTS. Frees GPIO 5, 16, 17 |
| 1.2 | **Fix the battery divider transcription** — Bat R1's upper end belongs on GPIO 35, not on the positive terminal | The circuit is correct on the board; only the drawing is wrong, and a wrong drawing is worse than none |
| 1.3 | **Reconnect the speaker** once [HW-D3](FSD.md#hw-d3--speaker-and-amplifier) is decided — it currently hangs on the DFPlayer's SPK1/SPK2 | Falls out of 1.1 |
| 1.4 | **Export a PNG or SVG alongside the `.fzz`** | A reviewer can see a picture; nobody can read a zip in a diff |

## 2. With the case open — things you only have to look at

No meter needed for most of these. Each closes or unblocks something.

| # | Task | Answer goes to |
| --- | --- | --- |
| 2.1 | **Verify the pin map against the board.** Every row in `hardware.md §2` is marked *plan*, and the plan is a transcription — a continuity check per pin is the only thing that turns them into fact | `hardware.md §2`, changing rows from *plan* to *measured* |
| 2.2 | **The TB6612's STBY pin** — is it tied high on the breakout, on a GPIO, or floating? | `hardware.md §1`, and it settles a loose end of [HW-D4](FSD.md#hw-d4--motor-driver) |
| 2.3 | **The ESP32 module and its flash size** — read it off the can | `hardware.md §1`. The partition table of [F-70](FSD.md#f-70--update-and-recovery) needs at least 4 MB; the serial console reports the size at start-up |
| 2.4 | **The Qi receiver** — 5 W (BPP) or 15 W (EPP)? | `hardware.md §5.1`, an open sub-question of [HW-D5](FSD.md#hw-d5--power) |
| 2.5 | **Space left in the head**, alongside the IR pair, the light sensor and a microphone-to-be. Is a second LED reachable without taking the head further apart? | `hardware.md §7`. This is the **last gate on [HW-D9](FSD.md#hw-d9--a-second-eye-colour-channel)** — the GPIO is already available |
| 2.6 | **Is there a MOSFET on the eye LEDs, and which part?** Q2 with a 10 kΩ gate pull-down says yes | `hardware.md §1`. Does not affect firmware; worth recording while the case is open |

## 3. At the bench — measurements

The rig from [FSD §8.1](FSD.md#81-the-bench-prototype-m0). These are the numbers three decisions
are waiting on, and none of them can be reasoned out.
[commissioning.md](commissioning.md#5-enter-what-was-measured) says which setting each one becomes.

| # | Measure | Settles |
| --- | --- | --- |
| 3.1 | Microphone level in dBFS, close-talk **and** at ~1 m, original electret through a preamp versus an I²S MEMS part on the same rig | [HW-D2](FSD.md#hw-d2--microphone) |
| 3.2 | Speaker DC resistance, then a TTS sample through it — judge *intelligibility*, not fidelity | [HW-D3](FSD.md#hw-d3--speaker-and-amplifier) |
| 3.3 | Motor currents: no-load, running under gearbox load, stall, and the inrush peak with WiFi transmitting | [HW-D5](FSD.md#hw-d5--power) — sizes the Qi budget, the battery's buffering role and the bulk capacitance |
| 3.4 | Idle draw with WiFi active and the motor off | [HW-D5](FSD.md#hw-d5--power) |
| 3.5 | Battery temperature under continuous charging, inside the closed enclosure | The cell-ageing risk in [HW-D5](FSD.md#hw-d5--power) |
| 3.6 | Encoder edges per revolution — [§3.1](FSD.md#31-mechanics) expects ≈ 416 | [F-10](FSD.md#f-10--motor-control-with-homing) |
| 3.7 | Sync switch repeatability: spread of the zero point over ten homing runs | [F-10](FSD.md#f-10--motor-control-with-homing) |
| 3.8 | Coast overshoot at the running duty, and the usable PWM duty range | Decides braking versus coasting in [F-10](FSD.md#f-10--motor-control-with-homing) |
| 3.9 | GPIO 18 pull direction — confirm the phototransistor's orientation | The firmware needs a pull-**down**, not the legacy sketch's pull-up |
| 3.10 | Whether PWM dims the eye LEDs smoothly and without visible flicker | [F-22](FSD.md#f-22--eye-lighting)'s quiet-hours level |

## 4. With a soldering iron — rework the circuit

Each of these is a requirement the FSD already states, with nothing in the build answering it.
None are urgent before M2, but all of them are cheaper while the Furby is already open.

| # | Add | Required by |
| --- | --- | --- |
| 4.1 | **Tilt switch** — absent from the design entirely. Goes on GPIO 36 or 39 with an external pull-up, since those pins have no internal ones | [F-20](FSD.md#f-20--switch-inputs); [§3.2](FSD.md#32-sensors-and-inputs) lists it as reused |
| 4.2 | **Dock / charge state signal** — the TP4056's status outputs go nowhere. The other of GPIO 36/39, also with a pull-up | [HW-D5](FSD.md#hw-d5--power) calls it required, not optional; [F-42](FSD.md#f-42--voice-assistant-pipeline) and [F-45](FSD.md#f-45--volume-and-quiet-hours) both branch on it |
| 4.3 | **Separate motor rail with ≥ 470 µF at the driver.** Vmotor currently shares one net with the ESP32's VIN, and the design has no capacitor anywhere | [HW-D5](FSD.md#hw-d5--power), "mandatory, from day one" — this is the brownout protection |
| 4.4 | **STBY on a GPIO** if 2.2 finds it floating | [HW-D4](FSD.md#hw-d4--motor-driver). A GPIO beats a tie to 3V3: it gives [F-72](FSD.md#f-72--motor-safety-limits) a hard cut that does not depend on the PWM pin behaving |
| 4.5 | **Microphone**, once [HW-D2](FSD.md#hw-d2--microphone) is settled | [F-41](FSD.md#f-41--microphone-chain) |
| 4.6 | **Amplifier**, once [HW-D3](FSD.md#hw-d3--speaker-and-amplifier) is settled. The internal-DAC variant needs GPIO 25 or 26, so the tummy or tongue switch has to move | [F-40](FSD.md#f-40--audio-output-chain) |
| 4.7 | **Second eye colour channel** — only if 2.5 finds room | [HW-D9](FSD.md#hw-d9--a-second-eye-colour-channel) |

Spare capacity worth remembering: **channel B of the TB6612 is entirely unused**, a free second
motor output.
