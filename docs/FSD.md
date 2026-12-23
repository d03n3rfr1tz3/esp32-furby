# Functional Specification Document — ESP32 Furby

**Project:** `esp32-furby` — a 1998 Furby refurbished with an ESP32 brain
**Status:** see the [feature overview](#91-overview-and-status); hardware decisions partly open

---

## 1. Purpose & Scope

### 1.1 What this document is

A living specification of *every* planned feature of the project. It exists so that each
working session can pick **exactly one feature** (or less), plan it in detail, implement it and
test it — without re-deriving the overall design each time.

Features are written **functionally**: what the Furby must do, and how we know it works. The
framework question that used to keep them deliberately unbound is now settled — see
[§5](#5-architecture-decisions) — so a feature carries a single *Implementation note* where the
path is not obvious. The functional wording stays, because it is what the acceptance criteria
are tested against.

### 1.2 What is in scope

- Replacing the original Furby mainboard with an ESP32; driving the original motor, gearbox,
  sensors and switches from it.
- A **voice assistant** front-end for Home Assistant (wake word or push-to-talk → speech to
  text → intent → spoken answer).
- **Reactive phrases** on prepared smart-home events, in three personality modes.
- A useful subset of the original Furby's animatronic and reactive behaviour.

### 1.3 What is explicitly out of scope

| Not doing | Why |
| --- | --- |
| Needs/mood simulation (hunger, tiredness, attention) | Explicitly descoped; the Furby is a reactive character, not a tamagotchi. |
| Furbish → English learning stages | Charming but large; the assistant already speaks German. |
| Pre-rendered on-device voice samples | All speech is live TTS from Home Assistant. |
| Reviving the original Furby ROM or sound chip | The mainboard is removed. |
| Multi-Furby swarm behaviour | Only the IR protocol is implemented; behaviour is single-device. |

### 1.4 How this document is maintained

- **This document describes the current state, never the way there.** When something changes, the
  affected text is rewritten as if it had always read that way. No corrections, no superseded
  sections, no dates in the prose — git holds the history.
- Every feature has a stable ID (`F-nn`). IDs are never reused.
- Decisions get a stable ID (`ARCH-Dn`, `HW-Dn`) and end up as **one line** in
  [§13 Decision Log](#13-open-questions--decision-log). The decision is never dropped; its
  history is never kept.
- When a feature is implemented, its status changes; the description stays as the reference of
  what was agreed.
- Language: this document and all repository content are **English**. The German phrases in
  [Appendix C](#appendix-c--phrase-catalogue) are content, not documentation, and stay German.

---

## 2. Background

### 2.1 The original project

An earlier attempt exists as an Arduino IDE sketch (`SmartFurby.ino` + `config.h`) built around:

- an ESP32 (classic) with hand-rolled WiFi/MQTT/OTA/NTP management,
- a **DFPlayer Mini** MP3 module playing pre-rendered samples from an SD card,
- motor control via LEDC PWM plus two direction pins,
- an IR receiver/transmitter pair with hand-captured raw Furby codes,
- an LDR on an ADC pin, and stubs for the cam position sensor.

It is **not continued**. The requirements moved on: speech should be live TTS driven by Home
Assistant, and the device should be a first-class voice assistant. What remains valuable — the
captured IR codes, the motor drive parameters, the quiet-hours logic and the pin map — is
preserved in [Appendix A](#appendix-a--salvaged-from-the-legacy-sketch).

### 2.2 The reference project

`d03n3rfr1tz3/TTGO.T-Watch.2020` implements a complete Home Assistant voice assistant on an ESP32
without ESPHome — a recording engine with DSP, a PDM microphone driver and an audio output layer.
That it works is a large part of why [ARCH-D1](#51-arch-d1--firmware-framework) went the way it
did, and its microphone, DSP and audio layers transfer directly
([Appendix B](#appendix-b--reusable-from-the-t-watch-project)).

### 2.3 Why a rewrite rather than a port

The old sketch and the new goal share almost no code: the audio subsystem is entirely
different, MQTT is replaced by the Home Assistant native path, and the behaviour engine did not
exist yet. Only the hardware knowledge transfers, and that is what the appendices capture.

---

## 3. Reference — the Furby (1998)

Understanding the original hardware matters because we are reusing its mechanics.

### 3.1 Mechanics

- **A single DC motor** drives *all* movement through a camshaft and gear train: eyelids, ears,
  mouth, and the forward/backward rocking of the body. The original achieves 300+ distinct
  combinations of ear / mouth / eye positions purely by stopping the camshaft at different
  angles.
- **Position sensing** is an LED plus phototransistor reading slots in one of the base gears
  (an optical interrupter). One full camshaft revolution corresponds to ≈ 208 illumination
  changes; counting every state change yields ≈ **416 steps per revolution**.
- **A separate sync switch** provides an absolute reference point, used to calibrate/home the
  camshaft. The original firmware spins clockwise until the sync switch triggers, then advances
  a known offset to reach a named position.
- Named reference positions include the **Sleeping position** and the **New-in-Box / home
  position** (eyes and mouth open, ears up).

> Consequence for us: the camshaft is a *single-axis, position-controlled* actuator. Every pose
> and every animation is "drive the cam to angle X" or "sweep between angles X and Y". This is
> the core abstraction of [F-10](#f-10--motor-control-with-homing) and
> [F-11](#f-11--named-poses-and-animation-sequencer).

### 3.2 Sensors and inputs

| Original sensor | Location | Reused? |
| --- | --- | --- |
| Light sensor (LDR) | Forehead | Yes — [F-21](#f-21--light-sensor) |
| Tilt / ball switch | Body | Yes — [F-20](#f-20--switch-inputs) |
| Tummy switch | Belly | Yes — [F-20](#f-20--switch-inputs) |
| Back switch (petting) | Back | Yes — [F-20](#f-20--switch-inputs) |
| Tongue switch (feeding) | Mouth | Yes — [F-20](#f-20--switch-inputs) |
| Microphone | Front | Yes, as the assistant's microphone — [HW-D2](#hw-d2--microphone) |
| IR emitter + receiver | Forehead, between the eyes | Yes — [F-30](#f-30--infrared-receive), [F-31](#f-31--infrared-transmit) |
| Cam position sensor (optical) | Gearbox | Yes — [F-10](#f-10--motor-control-with-homing) |
| Sync switch | Gearbox | Yes — [F-10](#f-10--motor-control-with-homing) |

### 3.3 The infrared protocol

The protocol is **fully reconstructed and verified** — see
[Appendix A3](#a3-the-infrared-protocol-decoded) for the derivation and the verification. In
short:

**Bit encoding.** Every bit is one or two IR pulses of the same length, distinguished by the gap
that follows:

- a **`1` bit** = pulse, short gap, pulse, short gap  *(two pulses)*
- a **`0` bit** = pulse, long gap  *(one pulse; the long gap is two short gaps in a row)*

**Frame.** A start bit (always `1`) followed by **8 data bits, least significant bit first**. The
data byte carries the message number `N` twice:

```
bit  7 6 5 4 | 3 2 1 0
     ~N      |   N        high nibble = N inverted (a checksum), low nibble = the message number
```

A frame is therefore fully determined by its message number — nothing has to be stored per
message. The transmitter repeats each frame **6 times** with roughly 83 ms between packets.

**Message numbers.** 1998 Furbys understand **16 messages, numbered 0–15**; later models (Furby
Babies, Shelby) add 16 more while remaining backward compatible. Of the 16, **14 were captured**
in the legacy `config.h`, and the remaining two — **#2 and #8** — have been reconstructed from
the encoding rule. Their raw timings are known; what they *mean* is not. See
[Appendix A3](#a3-the-infrared-protocol-decoded) for the full table.

> Consequence for [F-30](#f-30--infrared-receive) / [F-31](#f-31--infrared-transmit): the codec
> is a handful of lines of arithmetic, not a table of 32 raw arrays. Decoding also gets a free
> integrity check — a frame whose high nibble is not the inverse of its low nibble is noise, not
> a Furby.

### 3.4 Original behaviour — what we take and what we leave

| Original behaviour | Our stance |
| --- | --- |
| Reacts to petting, tilting, tummy press, feeding | **Take** — mapped to configurable reactions ([F-51](#f-51--sensor-reaction-mapping)) |
| Falls asleep in darkness, wakes on light | **Take** — [F-52](#f-52--idle-and-ambient-behaviour) |
| Idle chatter, yawning, blinking when left alone | **Take** — [F-52](#f-52--idle-and-ambient-behaviour) |
| Dancing, singing, joke telling | **Take** as canned animation+phrase routines, triggerable from Home Assistant |
| Furby-to-Furby IR chatter | **Take** — receive and transmit, surfaced as smart-home events |
| Furbish, and learning English over four stages | **Leave** — replaced by real speech |
| Hunger / sleepiness / attention state machine | **Leave** — explicitly descoped |
| Overfeeding, hiccups, sickness | **Leave** |

---

## 4. Guiding Principles

1. **Original parts before add-on modules.** If a part of the 1998 Furby can be kept, keep it.
   An added module needs a concrete reason — not merely "it's the usual way".
2. **Framework comfort never outranks an original part.** A framework that would cost us an
   original part is the wrong framework.
3. **Home Assistant owns language.** All text and all voices live in Home Assistant. The device
   holds *behaviour*, not a phrase database. This keeps phrases editable without a reflash.
4. **One feature per session.** Every feature must be independently testable on real hardware.
5. **The Furby must not be annoying.** Quiet hours, motor duty limits and volume scheduling are
   first-class requirements, not polish.
6. **Fail soft.** Losing WiFi or Home Assistant must degrade the Furby, not brick it. It should
   still respond physically to being touched.

---

## 5. Architecture Decisions

| ID | Decision | Outcome |
| --- | --- | --- |
| [ARCH-D1](#51-arch-d1--firmware-framework) | Firmware framework | Custom firmware, no ESPHome |
| [ARCH-D2](#52-arch-d2--home-assistant-voice-transport) | Voice transport | Wyoming satellite |
| [ARCH-D3](#53-arch-d3--framework-flavour-and-toolchain) | Framework flavour and toolchain | PlatformIO + Arduino via `pioarduino` |
| [ARCH-D4](#54-arch-d4--control-and-event-transport) | Control and event transport | MQTT with Home Assistant discovery |

### 5.1 ARCH-D1 — Firmware framework

**Custom firmware.** ESPHome is not used.

Two constraints decided it. A wireless charging circuit ([HW-D5](#hw-d5--power)) consumes the
volume that add-on modules would have needed, and ESPHome mandates a digital microphone and an
I²S amplifier where custom firmware mandates nothing. On top of that, ESPHome's audio stack is
weakest exactly where this project is most demanding: no internal microphone ADC, no internal
DAC.

What it costs:

- **The audio stack is ours** — capture, DSP, playback and their bugs, maintained here forever.
  [Appendix B](#appendix-b--reusable-from-the-t-watch-project) is what makes that affordable.
- **No on-device wake word.** `micro_wake_word` needs ESPHome and an ESP32-S3. Replaced by
  server-side detection ([HW-D7](#hw-d7--wake-word-strategy)), which costs nothing.
- **No free Home Assistant entities** — see [ARCH-D4](#54-arch-d4--control-and-event-transport).

### 5.2 ARCH-D2 — Home Assistant voice transport

**Speak the Wyoming protocol and appear as a real Assist satellite.**

The alternative is the raw `assist_pipeline/run` WebSocket, which the T-Watch project uses. It
works and is not deprecated, but a WebSocket client is a *client*, never a satellite, so the
capabilities that attach to the `assist_satellite` entity — `announce`, `start_conversation`,
timers, the Voice-assistants UI — never reach it. That ceiling is the reason for the choice, and
three of its consequences make Wyoming the better fit rather than merely the safer one:

- Home Assistant **connects to the satellite** over TCP, so the device stores **no access token**
  ([NFR-8](#11-non-functional-requirements)).
- Text-to-speech arrives as **raw PCM**, so no MP3 or WAV decoder is needed for assistant answers
  ([F-40](#f-40--audio-output-chain)).
- [F-61 `speak()`](#f-61--speak-interface) maps onto `assist_satellite.announce`, which carries
  the audio; its priority and animation travel ahead of it over MQTT.

**Scope limit — read this before designing [§10](#10-home-assistant-interface).** Wyoming solves
*voice*, not *integration*. A satellite entity provides `assist_satellite` and a wake-word select
and nothing else: none of the controls in [§10.1](#101-exposed-controls) and none of the events in
[§10.2](#102-emitted-events) come from it.

### 5.3 ARCH-D3 — Framework flavour and toolchain

**PlatformIO with the Arduino-ESP32 3.x core, via the `pioarduino` platform fork.**

Arduino over ESP-IDF because it matches the T-Watch project and brings OTA, mDNS and a file system
ready to use, while the IDF drivers underneath stay accessible for motor, audio and MQTT; the cost
is a dependency on a community fork. The only external library is ArduinoJson.

That fork is not optional and is load-bearing for
[F-02](#f-02--repository-layout-build-and-validation): the official
`platformio/platform-espressif32` still ships the Arduino 2.x core, so `platformio.ini` must name
`pioarduino/platform-espressif32` explicitly to get 3.x on ESP-IDF 5.5.

### 5.4 ARCH-D4 — Control and event transport

**MQTT with Home Assistant discovery.** [ARCH-D2](#52-arch-d2--home-assistant-voice-transport)
covers voice only; MQTT carries the control surface and events of
[§10](#10-home-assistant-interface). Entities appear in Home Assistant without an integration to
write or maintain, and events become topics an automation can trigger on. It costs a dependency on
the broker, which is Home Assistant's own.

The two alternatives lose on upkeep: a custom integration is a second code base to keep in step
with Home Assistant, and REST needs a hand-assembled entity model plus polling or webhooks.

---

## 6. Target Architecture

### 6.1 Logical blocks

```
                    ┌──────────────────────── Home Assistant ────────────────────────┐
                    │  Assist pipeline (STT / intent / TTS)   Phrase catalogue        │
                    │  Voice profiles: normal / cute / evil   Event automations       │
                    └───────────────▲───────────────────────────────▲────────────────┘
                                    │ audio + events                │ speak() / events
    ┌───────────────────────────────┴───────────────────────────────┴────────────────┐
    │                                  ESP32 Furby                                    │
    │                                                                                 │
    │  ┌──────────┐  ┌──────────┐  ┌───────────┐  ┌──────────┐  ┌──────────────────┐  │
    │  │  Sense   │  │ Infrared │  │   Audio   │  │  Voice   │  │     Persona      │  │
    │  │ switches │  │  rx / tx │  │  in / out │  │ assistant│  │ mode + reactions │  │
    │  │  light   │  │          │  │           │  │  client  │  │                  │  │
    │  └────┬─────┘  └────┬─────┘  └─────┬─────┘  └────┬─────┘  └────────┬─────────┘  │
    │       └─────────────┴──────────────┴─────────────┴─────────────────┤            │
    │                                                                    ▼            │
    │                                            ┌───────────────────────────────┐    │
    │                                            │  Motion: cam position control │    │
    │                                            │  poses + animation sequencer  │    │
    │                                            └───────────────┬───────────────┘    │
    │                                                            ▼                    │
    │                                    motor · encoder · sync switch · eye LEDs     │
    └─────────────────────────────────────────────────────────────────────────────────┘
```

### 6.2 Responsibility split

| Concern | Device | Home Assistant |
| --- | --- | --- |
| Phrase text | — | ✅ owns the catalogue |
| Voice / mode rendering | Requests a mode; plays the returned PCM | ✅ picks the TTS voice per mode and renders it |
| Wake word | Streams while docked; push-to-talk otherwise ([HW-D7](#hw-d7--wake-word-strategy)) | ✅ runs the detection (openWakeWord) |
| Speech-to-text, intents | Streams audio | ✅ runs the pipeline |
| Motion, poses, animation | ✅ owns entirely | May request a named animation |
| Mode state (normal/cute/evil) | ✅ owns, persists across reboot | Can set and read it |
| Sensor reactions | ✅ owns the mapping | Can override / extend via events |
| Quiet hours, volume schedule | ✅ enforces | May configure the schedule |
| Event → phrase automations | Emits events | ✅ decides what to say |

**Rationale:** the device must stay useful and physically alive when Home Assistant is
unreachable — it can still move, blink and react to touch. It just goes quiet.

### 6.3 Module boundaries

All modules are plain firmware modules under [ARCH-D1](#51-arch-d1--firmware-framework).

| Module | Responsibility | Implementation |
| --- | --- | --- |
| `furby_core` | Time, ring buffer, mailbox between tasks, logging | No dependencies |
| `furby_config` | Every tunable value with default, bounds and help text; validation; storage | One table drives web page, JSON and checks |
| `furby_motion` | Encoder tracking, homing, cam angle control, safety limits | Ticks every millisecond in its own task |
| `furby_pose` | Named poses, animation sequencer, talk animation | Over `furby_motion` |
| `furby_sense` | Switch gestures, light sensor, dock state, battery | State machines over timestamped samples |
| `furby_eyes` | Eye patterns, layered by importance | See [F-22](#f-22--eye-lighting) |
| `furby_ir` | Furby IR codec on top of raw timings | Arithmetic, see [A3](#a3-the-infrared-protocol-decoded) |
| `furby_audio` | Microphone DSP, resampling, playback, volume, RTTTL tones | Own DSP after [B1](#b1-audio-dsp-parameters) |
| `furby_assist` | Wyoming satellite server and conversation state machine | BSD sockets, runs on the device and on Linux |
| `furby_policy` | What is allowed at this time and in this dock state | The single decision point of [F-71](#f-71--quiet-hours-enforcement) |
| `furby_persona` | Modes, reaction table, idle behaviour | The table is data, not code |
| `furby_link` | Controls, state and events for Home Assistant | MQTT with discovery ([ARCH-D4](#54-arch-d4--control-and-event-transport)) |
| `furby_app` | Behaviour: connects all of the above; JSON interface of the web page | Talks to the board through an interface |
| `furby_system` | Failed-start counter, network supervision | See [F-70](#f-70--update-and-recovery) |

The layer that touches hardware is `firmware/src/`: thin adapters behind the interfaces of these
modules. Motion, audio and the Wyoming connection each have a task of their own; behaviour runs in
the main loop. `firmware/src/main.cpp` lists them.

**Memory** is the scarce resource, not speed. Everything large is created after start-up, the web
page streams what is big, and CI boots the image in an emulator to check what is left before WiFi
takes its share. The diagnostics report the lowest value ever seen.

**Configuration.** Credentials are compiled in from the ignored `config.h`. Everything else — pins,
calibration, schedule, poses, reactions — lives on the device as JSON and is edited on its
password-protected web page. The motor stays locked until it is released there.

**Transport split.** `furby_assist` carries voice and announcements
([ARCH-D2](#52-arch-d2--home-assistant-voice-transport)); `furby_link` carries the controls and
events of [§10](#10-home-assistant-interface). They are separate connections to the same Home
Assistant and must not be conflated.

---

## 7. Hardware Inventory & Open Decisions

### 7.1 Inventory

| Part | Origin | Notes |
| --- | --- | --- |
| DC motor + camshaft gearbox | Original | Single actuator for all movement |
| Optical cam encoder (LED + phototransistor) | Original | ≈ 416 counted steps per revolution |
| Sync switch | Original | Absolute home reference |
| Tummy, back, tongue switches | Original | Simple contacts |
| Tilt switch | Original | Ball/tilt contact |
| Light sensor (LDR) | Original | Forehead, analogue |
| Electret microphone | Original | Preamp was on the removed mainboard |
| Speaker | Original | Impedance and rating to be measured |
| IR LED + IR receiver | Original | Forehead |
| Eye LEDs | Added, already prepared | Red, not addressable; one GPIO, on/off ([HW-D8](#hw-d8--eye-leds)) |
| ESP32 module | Added | See [HW-D1](#hw-d1--mcu-choice) |
| Motor driver | Added | See [HW-D4](#hw-d4--motor-driver) |
| Power supply | Added | See [HW-D5](#hw-d5--power) |

### 7.2 Open decisions

Each decision lists options, the trade-off, a recommendation, and — where relevant — a
**measurement task** to perform on the real Furby before deciding.

#### HW-D1 — MCU choice

**ESP32 classic, WROOM-class module.** Chosen because the parts are on hand and familiar and the
legacy pin map in [Appendix A1](#a1-legacy-pin-map) transfers unchanged — not for any technical
edge over the S3.

The S3 buys little here. Its PSRAM is barely needed (Wyoming streams PCM in chunks, so no
complete audio file is ever buffered, and the T-Watch runs this audio stack in 520 KB while also
driving a display), and its on-device wake word is redundant now that detection runs on the
server ([HW-D7](#hw-d7--wake-word-strategy)). What it genuinely offers is native USB with CDC and
JTAG — convenient for a device sewn into plush, though OTA covers the normal case.

**ADC2 trap.** On the classic, ADC2 is unavailable while WiFi is active, so the light sensor
([F-21](#f-21--light-sensor)) must sit on **ADC1 (GPIO32–39)**, of which GPIO34–39 are
input-only. Binding on the pin map in [HW-D6](#hw-d6--gpio-budget).

**Reopening clause.** If [HW-D2](#hw-d2--microphone) and [HW-D3](#hw-d3--speaker-and-amplifier)
both land on digital parts, the classic has no technical edge left at all. The choice would still
stand on familiarity and stock, but re-confirm it deliberately rather than by assumption.

#### HW-D2 — Microphone

| Option | Pros | Cons |
| --- | --- | --- |
| **Original electret + small preamp** (MAX9814 / MAX4466) | Keeps an original part. Preamp boards are tiny. | ESP32 classic **only**, custom firmware **only**. Noise floor of a 1998 electret is unknown. Needs a preamp because the original one is gone. |
| **PDM MEMS mic** (e.g. SPM1423, as in the T-Watch) | 2 pins only. Driver already written in the T-Watch project. Very small. | Original part removed. |
| **I²S MEMS mic** (INMP441 / ICS-43434) | Best noise performance. Works on every framework and both MCUs. | 3 pins. Original part removed. Board is ~15 × 18 mm. |

**Measurement task:** identify the electret's type and check whether it still works; record a
sample through a bench preamp and judge whether speech at ~1 m is usable. Judge it **twice**:
close-talk (push-to-talk) and far-field (always-on wake word) are different bars.

**Estimate, pending measurement** — reasoning from specifications, not a result:

| Question | Estimate | Confidence |
| --- | --- | --- |
| Original electret for **push-to-talk**? | Plausible. A typical electret capsule sits near −44 dBV/Pa, and the ageing failure mode is gradual loss of sensitivity rather than outright failure. Close-talk through a MAX9814 plus the DSP chain in [B1](#b1-audio-dsp-parameters) should carry it. | medium |
| Original electret for **always-on wake word**? | Probably not. Far-field is unforgiving, and the classic's internal ADC is the bottleneck — nominally 12 bit but realistically ~9–10 ENOB and non-linear, needing calibration. A 1998 toy capsule plus a cheap preamp plus a weak ADC is the wrong chain for continuous listening. An I²S MEMS part (~61–65 dB SNR) bypasses both the preamp and the ADC. | medium-high |

**Recommendation:** if [HW-D7](#hw-d7--wake-word-strategy)'s docked wake-word mode is wanted — and
it is — plan for an **I²S MEMS microphone** and treat the original electret as the pleasant
surprise rather than the baseline. Note that the T-Watch's gain table reaching **+42 dB** shows
that heavy gain plus DSP is normal in this class of device — see
[Appendix B](#b1-audio-dsp-parameters).

The firmware supports all three, plus either speaker path of [HW-D3](#hw-d3--speaker-and-amplifier);
choosing is a setting. Three of the drivers — PDM microphone, analogue microphone, internal DAC —
need the same peripheral, I2S0. The Furby therefore never records while it plays, which it could not
make use of anyway without echo cancellation.

#### HW-D3 — Speaker and amplifier

| Option | Pros | Cons |
| --- | --- | --- |
| **Original speaker + internal DAC + small amp** (PAM8403 / LM4871) | Keeps the original signal path character. Frees three I²S pins. | ESP32 classic only. Internal DAC is 8-bit, with DC offset — speech without dithering is audibly grainy. |
| **Original speaker + I²S amp** (MAX98357A) | Keeps the transducer; clean digital path; works on every MCU. | One added module (~16 × 14 mm), 3 pins. |
| **New speaker + I²S amp** | Best audio quality. | Loses an original part; the Furby's speaker cavity constrains size anyway. |

**A DAC pin cannot drive an 8 Ω speaker** — it sources a few milliamps, so the internal-DAC path
needs an amplifier exactly like the I²S path does. Likewise the original electret needs a
preamplifier, because the original one left with the mainboard. Module count is therefore
effectively the same in every variant (~2 small boards); the internal DAC saves two GPIOs, not a
module. It exists on **GPIO 25 and 26 only**, which carry the tummy and tongue switches, so choosing
it means moving one of them.

**Measurement task:** measure the original speaker's DC resistance to infer impedance, then drive
it from a bench amplifier with a TTS sample. **Judge intelligibility, not fidelity** — a Furby is
allowed to sound like a toy, but the assistant's answers must be understandable.

**Estimate, pending measurement:** keep the transducer (a ~36 mm mylar cone has nothing below its
resonance, but 1–3 kHz — where consonants are discriminated — is its best region, so TTS will be
thin and tinny yet intelligible), and drive it from a **MAX98357A-class I²S amplifier**. Both
judgements are high confidence. The I²S route also shares a clock domain with the microphone if
[HW-D2](#hw-d2--microphone) lands on a digital part.

#### HW-D4 — Motor driver

**An Adafruit TB6612 breakout, channel A.** PWMA on GPIO13, AIN1 on GPIO12, AIN2 on GPIO14 —
the three logic pins of [A1](#a1-legacy-pin-map), now with names. A MOSFET bridge rather than a
bipolar one, which is what [HW-D5](#hw-d5--power) needs on a battery rail: an L298N-class part
would have dropped roughly 2 V of a 3.0–4.2 V cell across its output stage.

**Its STBY pin is unconnected in the plan**, and the driver stays in standby while that pin is
low. It has to go somewhere, and a GPIO is the better answer than a tie to 3V3: it gives
[F-72](#f-72--motor-safety-limits) a hard cut that does not depend on the PWM pin behaving. The
pin budget in [HW-D6](#hw-d6--gpio-budget) has room for it. Tracked as `docs/hardware-todo.md`
items 2.2 and 4.4.

**Two things the driver being known does not settle:**

- **Stall and no-load current still need measuring**, but for [HW-D5](#hw-d5--power) rather than
  for the driver: they size the Qi budget, the battery's buffering role and the bulk capacitance.
  "It ran cleanly" was on a bench supply; the new load case is motor inrush **plus** WiFi transmit
  **plus** a 5 W wireless source.
- **Closed-loop positioning is not solved.** The legacy sketch carried only *stubs* for the cam
  position sensor ([§2.1](#21-the-original-project)), so encoder counting, homing against the sync
  switch and stall detection were never implemented — the hard part of
  [F-10](#f-10--motor-control-with-homing) is entirely ahead of us. The sketch saves us the motor
  drive, not the motion control.

#### HW-D5 — Power

**Li-ion battery with a wireless (Qi) charging circuit. Operating model — the Furby sits on its
charging base most of the time.**

The motor's inrush current is the classic cause of ESP32 brownouts in this kind of build, and the
operating model changes what the battery is *for*:

- **The battery is primarily a peak buffer, not an energy store.** A Qi receiver in the baseline
  profile delivers 5 W; motor start or stall current plus WiFi transmit can exceed that. The
  battery absorbs exactly those peaks, which means it is **not optional even while docked** — it
  is the actual brownout protection. It also means capacity requirements are modest, so the cell
  can be small, which is what the space budget needs.
- **A separate motor rail with ≥ 470 µF of bulk capacitance at the driver stays mandatory**, from
  day one.
- **Two operating states, not one.** Docked, power is not the constraint and only the mechanical
  duty limit of [F-72](#f-72--motor-safety-limits) applies. Undocked, runtime becomes a quantity
  someone cares about — see [F-45](#f-45--volume-and-quiet-hours) and
  [F-72](#f-72--motor-safety-limits).
- **A dock / charge-state signal is required, not optional.** Without it the device can neither
  distinguish the two states nor trigger the `003-Low-Battery` phrase from
  [Appendix C1](#c1-system) sensibly. Budget 1–2 GPIOs in [HW-D6](#hw-d6--gpio-budget) and expose
  it via [F-63](#f-63--diagnostics).

**Open sub-questions:**

- Whether the charging circuit is a 5 W (BPP) or 15 W (EPP) receiver. This sets the headroom the
  battery has to cover and should be settled with the part choice.
- **The build does not yet implement the separate motor rail.** The TB6612's Vmotor shares one
  net with the ESP32's VIN, and there is no bulk capacitance anywhere. This is the requirement
  above, unmet — `docs/hardware-todo.md` item 4.3.

**Risk to design against — permanent charging.** A Li-ion cell held at charge-termination voltage
indefinitely, next to a Qi coil's waste heat, inside a closed plush enclosure, is the worst case
for cell ageing. The charger needs proper CC/CV termination and a recharge threshold rather than
an indefinite float. This is stated as a risk, not as a solved problem — the part choice is a
hardware decision to be made deliberately.

**Measurement tasks:** motor stall and start currents (from HW-D4); total idle draw with WiFi
active; **battery temperature under continuous charging inside the closed enclosure**.

**Mechanical consequence:** the resting position on the charging base fixes the coil alignment,
and therefore the pose the Furby normally sits in. An enclosure constraint, not a firmware one.

#### HW-D6 — GPIO budget

**The WROOM module has enough pins. No port expander.** The full map is in `docs/hardware.md §2`;
this is what it adds up to.

Thirteen GPIOs are already assigned, and dropping the DFPlayer returns three. Against the seven
unrestricted output-capable pins that leaves, the outstanding work needs six: the TB6612's STBY
([HW-D4](#hw-d4--motor-driver)), four for an I²S microphone and amplifier sharing BCLK and WS,
and one if [HW-D9](#hw-d9--a-second-eye-colour-channel) adds an eye channel. One pin spare, plus
GPIO15 in reserve.

That works because the two remaining *inputs* — the tilt switch and the dock/charge signal — go
on GPIO36 and GPIO39, which are input-only and otherwise wasted. The cost is an external pull-up
each, since GPIO34–39 have no internal ones. It is a resistor, not a pin.

**What still binds:**

- **ADC1 only for the light sensor.** ADC2 is unusable while WiFi is active on the ESP32 classic.
  The plan already has it on GPIO34, which is correct ([HW-D1](#hw-d1--mcu-choice)).
- **An analogue microphone loosens everything.** It costs one ADC1 pin instead of three, which
  turns the tight fit above into a comfortable one — worth remembering when
  [HW-D2](#hw-d2--microphone) is settled, though it is not a reason to choose one.
- **Space, not pins, is the real limit.** The wireless charging circuit from
  [HW-D5](#hw-d5--power) competes for the same volume as any add-on board. The pin count is no
  longer what constrains this build; the enclosure is.

#### HW-D7 — Wake word strategy

**Two trigger modes, selected by dock state.**

| Dock state | Trigger |
| --- | --- |
| **Docked** | Continuous audio stream to Home Assistant with the pipeline started at `wake` stage; openWakeWord detects on the server. Hands-free. |
| **Undocked** | Push-to-talk on the tummy switch only. No streaming, no wake word. |

Server-side detection costs the device nothing — it only streams 16 kHz PCM, no PSRAM and no
on-device model — but it requires a continuous stream, which is why it is confined to the docked
state where power and bandwidth are free. On-device detection is excluded anyway: `micro_wake_word`
and `esp-sr` need ESPHome and an ESP32-S3. **Push-to-talk is built first**, being a prerequisite
for testing everything else, and pressing the Furby's tummy to talk to it is arguably the most
Furby-like of the options.

**Wake word phrase: "Hey Furby".** Custom models are the normal path, not an exception — Home
Assistant publishes a training notebook, Piper generates the synthetic clips, and background
noise and room reverb are mixed in. The model lives on the server, so changing the phrase is a
file, not a reflash.

**Not "Ok Furby".** The household already runs "Ok Nabu" in the same room. The two phrases share
the entire "Ok" prefix, the medial /b/, the syllable count and the stress pattern, leaving two
vowels to tell them apart — a strong recipe for cross-triggering, where saying "Ok Nabu" also
wakes the Furby. Dropping the shared prefix is the cheapest large improvement. A Furbish-flavoured
phrase would be even more distinctive, if a more distinctive one is wanted later.

**Verification task:** with both models enabled, say "Ok Nabu" twenty times in the same room and
count how often the Furby reacts. Do this before committing to the phrase — it is cheap, and the
phrase is trivially replaceable.

**Dependency:** wake-word quality rides on the microphone, not on the MCU. Far-field detection is
the demanding case in [HW-D2](#hw-d2--microphone), and it is the reason that decision leans
towards a MEMS part.

#### HW-D8 — Eye LEDs

**Red LEDs on a single GPIO, switched on or off.** Not addressable. Whether the pin drives them
directly or through a MOSFET is unrecorded and does not matter to the firmware — either way the
pin goes high or low.

The consequence runs deeper than one line of driver code: **the eyes carry one bit, not a
colour.** Everything the eyes express has to be expressed in *time* — steady, pulsing, blinking
fast — which is what [F-22](#f-22--eye-lighting) and [F-44](#f-44--assistant-state-feedback) are
written against. That the LEDs happen to be red keeps the Furby's most recognisable visual note
available; it just cannot be switched off in favour of another colour.

Brightness is a possibility, not a promise: PWM on the same pin should dim them, and the bench
prototype confirms it dims smoothly and without visible flicker before
[F-22](#f-22--eye-lighting) relies on it.

#### HW-D9 — A second eye colour channel

**Open.** [HW-D8](#hw-d8--eye-leds) leaves the eyes with a single red channel, which is enough
for state and mode *patterns* but cannot distinguish modes by colour. A second channel — one
more GPIO driving a differently coloured LED, or replacing both eyes with WS2812 — would restore
that, at the cost of soldering inside a finished head.

Two things gate it, and neither is a matter of opinion:

- **A free GPIO** — answered. [HW-D6](#hw-d6--gpio-budget) has one to spare for it.
- **Physical space in the head**, which already holds the IR pair, the light sensor and whatever
  [HW-D2](#hw-d2--microphone) lands on. Still open, and answered by looking; `docs/hardware.md §7`
  is where the answer goes.

**Resolve before [M4](#8-milestones)** — [F-50](#f-50--mode-manager) is the first feature that
would use a colour distinction, and it is an M4 feature. [F-22](#f-22--eye-lighting) is built
single-channel in M2 regardless; a second channel extends it rather than changing it.

---

## 8. Milestones

| ID | Milestone | Contents | Exit criterion |
| --- | --- | --- | --- |
| **M0** | Decisions & measurements | ARCH-D1/D2/D3/D4 ✅, HW-D1/D4/D5/D6/D7/D8 ✅; remaining: HW-D2, HW-D3, HW-D9. Includes the **bench prototype** in [§8.1](#81-the-bench-prototype-m0) | All decisions resolved and recorded in §13, each measurement-gated one backed by a number from the bench |
| **M1** | Foundation | F-01, F-02 | Device boots, is reachable, can be updated over the air |
| **M2** | Motion | F-10, F-11, F-20, F-21, F-22 | The Furby homes, holds named poses, and reacts physically to touch |
| **M3** | Audio & voice | F-40, F-41, F-42, F-45 | The Furby is a Wyoming satellite in Home Assistant and a full voice interaction works end to end, push-to-talk and docked wake word |
| **M4** | Personality | F-12, F-44, F-50, F-51, F-52 | Modes, talk animation and idle behaviour work together |
| **M5** | Smart home | F-60, F-61, F-62, F-63 | Prepared events produce the right phrase in the right mode |
| **M6** | Polish & robustness | F-30, F-31, F-70, F-71, F-72 | IR works; the device survives abuse and long uptimes |

IR (F-30/F-31) is deliberately late: it is delightful but not on the critical path.

### 8.1 The bench prototype (M0)

Three decisions — [HW-D2](#hw-d2--microphone), [HW-D3](#hw-d3--speaker-and-amplifier) and
[HW-D5](#hw-d5--power) — are gated on numbers that no specification can supply, and the estimates
recorded against them are reasoning, not results. So M0 gets a deliverable of its own: **a
deliberately crude rig on the bench, built to answer those questions and then thrown away.**

It is *not* the Furby. Nothing is mounted, nothing is tidy, no enclosure is involved. It exists to
produce measurements.

| It must be able to | So that we can settle |
| --- | --- |
| Capture from a microphone and report the level in dBFS, with switchable gain | [HW-D2](#hw-d2--microphone) — record the original electret through a preamp, close-talk **and** at ~1 m, and compare it against an I²S MEMS part on the same rig |
| Play an audio file through a speaker | [HW-D3](#hw-d3--speaker-and-amplifier) — judge a TTS sample through the original transducer for *intelligibility*, and compare the internal-DAC path against an I²S amplifier |
| Drive the motor with the [A2](#a2-motor-drive-parameters) parameters while current is measured | [HW-D5](#hw-d5--power) — no-load, running and stall current, plus the inrush peak with WiFi transmitting. These size the Qi budget, the battery's buffering role and the bulk capacitance |
| Read the cam encoder and the sync switch and count edges | Confirm the ≈ 416 steps per revolution from [§3.1](#31-mechanics) and that the sync switch gives a repeatable zero — the one thing the legacy sketch never proved |

**Deliverable:** the numbers, written into `docs/hardware.md`, and the three decisions closed in
[§13](#13-open-questions--decision-log) on the strength of them. Prototype code is throwaway and
does not have to meet [F-02](#f-02--repository-layout-build-and-validation); it should live
clearly separated from the firmware so nobody mistakes it for the real thing.

**Sequence note.** The rig needs a working build first, so a minimal
[F-02](#f-02--repository-layout-build-and-validation) skeleton comes before it — but only the
skeleton. Everything else in M1 waits until M0's numbers are in, because
[HW-D1](#hw-d1--mcu-choice)'s reopening clause and the pin map both depend on them.

---

## 9. Feature Catalogue

Each feature: **Goal** — one sentence. **Description** — what it does. **Acceptance** — how we
know it works. **Depends on** — prerequisites.

### 9.1 Overview and status

⬜ planned · 🟨 partly implemented · 🟩 software complete, acceptance on the device outstanding ·
✅ accepted

|  | ID | Feature | Milestone | Outstanding |
| :---: | --- | --- | --- | --- |
| 🟩 | [F-01](#f-01--base-node) | Base node | M1 | Access-point power cycle, OTA update, ten minutes without WiFi |
| ✅ | [F-02](#f-02--repository-layout-build-and-validation) | Repository layout, build and validation | M1 | — |
| 🟩 | [F-10](#f-10--motor-control-with-homing) | Motor control with homing | M2 | Repeatability, stall by hand, same zero after a power cycle; steps per revolution, duty, braking |
| 🟩 | [F-11](#f-11--named-poses-and-animation-sequencer) | Named poses and animation sequencer | M2 | The pose table: every angle has to be calibrated on the real gearbox |
| 🟩 | [F-12](#f-12--talk-animation) | Talk animation | M4 | Mouth poses; look of a spoken sentence |
| 🟩 | [F-20](#f-20--switch-inputs) | Switch inputs | M2 | Tilt switch is not wired; an hour of idling without phantom triggers |
| 🟩 | [F-21](#f-21--light-sensor) | Light sensor | M2 | Thresholds against the real LDR |
| 🟩 | [F-22](#f-22--eye-lighting) | Eye lighting | M2 | Distinguishable across a room; whether PWM dims without flicker |
| 🟩 | [F-30](#f-30--infrared-receive) | Infrared receive | M6 | A second Furby or a captured code; a household remote |
| 🟩 | [F-31](#f-31--infrared-transmit) | Infrared transmit | M6 | A second Furby; loopback; meaning of #2 and #8 |
| 🟩 | [F-40](#f-40--audio-output-chain) | Audio output chain | M3 | HW-D3; intelligibility at listening distance |
| 🟩 | [F-41](#f-41--microphone-chain) | Microphone chain | M3 | HW-D2; level at 1 m; motor noise |
| 🟩 | [F-42](#f-42--voice-assistant-pipeline) | Voice assistant pipeline | M3 | HW-D2, HW-D3; the dock signal is not wired; a "Hey Furby" model |
| 🟩 | [F-43](#f-43--mode-dependent-voice) | Mode-dependent voice | M4 | Three pipelines with fitting voices in Home Assistant |
| 🟩 | [F-44](#f-44--assistant-state-feedback) | Assistant state feedback | M4 | Distinguishable across a room |
| 🟩 | [F-45](#f-45--volume-and-quiet-hours) | Volume and quiet hours | M3 | The dock signal is not wired; night volume by ear |
| 🟩 | [F-50](#f-50--mode-manager) | Mode manager | M4 | Effect on the device |
| 🟩 | [F-51](#f-51--sensor-reaction-mapping) | Sensor reaction mapping | M4 | Effect on the device |
| 🟩 | [F-52](#f-52--idle-and-ambient-behaviour) | Idle and ambient behaviour | M4 | Natural look; darkness threshold |
| 🟩 | [F-60](#f-60--phrase-catalogue) | Phrase catalogue | M5 | Automations for the household's own devices |
| 🟩 | [F-61](#f-61--speak-interface) | Speak interface | M5 | Voice and movement on the device |
| 🟩 | [F-62](#f-62--events-to-home-assistant) | Events to Home Assistant | M5 | Events from the real sensors |
| 🟨 | [F-63](#f-63--diagnostics) | Diagnostics | M5 | Charge state has no signal of its own; dashboard on the device |
| 🟩 | [F-70](#f-70--update-and-recovery) | Update and recovery | M6 | OTA from the normal state; recovery from a deliberately broken build |
| 🟩 | [F-71](#f-71--quiet-hours-enforcement) | Quiet-hours enforcement | M6 | Boundary times on the device |
| 🟩 | [F-72](#f-72--motor-safety-limits) | Motor safety limits | M6 | Limits that suit the measured motor; five minutes of talking |

### Foundation

#### F-01 — Base node

- **Goal:** a reliably reachable, updatable ESP32 that survives network trouble.
- **Description:** WiFi with two configured networks and automatic reconnection; NTP-backed
  local time with timezone; logging; over-the-air update; a recovery/safe mode; a watchdog. A
  connection loss must never leave the device wedged — the legacy sketch's escalating
  retry-then-restart strategy is the reference behaviour.
- **Acceptance:** device reconnects automatically after the access point is power-cycled;
  an OTA update succeeds; local time is correct after a cold boot; killing WiFi for 10 minutes
  and restoring it recovers without a manual reset.
- **Depends on:** ARCH-D1, HW-D1.
- **Milestone:** M1.

#### F-02 — Repository layout, build and validation

- **Goal:** anyone can build, test and check the firmware with one command.
- **Description:** a documented repository layout, a reproducible PlatformIO build, secrets kept
  out of version control, a **host-run unit-test suite**, and a CI job that compiles the
  firmware and runs the suite on every push. `platformio.ini` must pin the `pioarduino`
  platform fork explicitly — see [ARCH-D3](#53-arch-d3--framework-flavour-and-toolchain).
  The suite runs on the development machine, not the device, which puts a design constraint on
  every module that follows: hardware-independent logic lives in its own `lib/` module and does
  not include `Arduino.h`, so a test can link it directly. `firmware/test/README.md` holds the
  convention. The same CI run checks formatting and static analysis (`scripts/lint.sh`), repeats
  the suite under sanitizers and holds the firmware to a size budget.
- **Acceptance:** a clean checkout builds; the test suite runs without an ESP32 attached; CI
  fails both on a deliberately broken build and on a failing test; no credentials are present
  in the repository.
- **Depends on:** ARCH-D1, ARCH-D3.
- **Milestone:** M1.

### Motion

#### F-10 — Motor control with homing

- **Goal:** drive the camshaft to any commanded angle, reliably and safely.
- **Description:** the core motion primitive. Drives the motor forwards/backwards under PWM,
  counts cam encoder edges, and uses the sync switch as the absolute reference. On boot (and on
  demand) the device **homes**: it drives in a defined direction until the sync switch triggers,
  zeroes the position counter, and records the steps-per-revolution actually observed. The
  commanded unit is a **cam angle** in encoder steps (0 … ~415).
  Safety is part of this feature, not an afterthought: a maximum continuous run time, a stall
  detection (motor commanded but no encoder edges within a timeout) that cuts drive and raises a
  fault, and a re-home after any fault or missed step.
- **Acceptance:** after homing, commanding the same angle ten times in a row lands within a
  defined tolerance every time; blocking the gearbox by hand raises a stall fault within the
  timeout and stops the motor; power-cycling and re-homing reproduces the same zero point.
- **Depends on:** F-01, HW-D4, HW-D5.
- **Implementation note:** plain C++ with an interrupt-driven encoder counter; the legacy sketch's
  LEDC parameters and the direction-change guard in
  [Appendix A2](#a2-motor-drive-parameters) are the starting point — but they were tuned for
  open-loop running, so two things have to be settled here. **Braking versus coasting** at the
  target angle: A2 stops by coasting, which lets the camshaft overshoot, so the repeatability
  criterion above is the test for whether braking is needed. And the **usable duty range**, since
  A2's value was deliberately slow.
- **Milestone:** M2.

#### F-11 — Named poses and animation sequencer

- **Goal:** turn raw cam angles into a vocabulary of expressions and movements.
- **Description:** a table mapping **named poses** (`sleep`, `home`, `eyes_open`, `eyes_closed`,
  `mouth_open`, `mouth_closed`, `ears_up`, `ears_down`, `lean_forward`, `lean_back`, …) to cam
  angles, calibrated once against the real gearbox. On top of it, an **animation sequencer**
  plays named sequences of poses with durations and repeat counts (`blink`, `nod`, `shake`,
  `yawn`, `dance`, `startle`, `sneeze`). Animations are interruptible and have priorities, so a
  reaction can pre-empt idle behaviour.
- **Acceptance:** each named pose visibly produces the expected face; `blink` looks like a blink
  at normal speed; starting a new animation mid-flight cleanly interrupts the previous one; the
  pose table is editable without touching code.
- **Depends on:** F-10.
- **Milestone:** M2.

#### F-12 — Talk animation

- **Goal:** the mouth moves while the Furby speaks.
- **Description:** while audio is playing, an envelope follower on the outgoing audio opens and
  closes the mouth, so that it tracks the syllables. Must respect the motor
  duty-cycle limits from [F-72](#f-72--motor-safety-limits) — a long answer must not run the
  motor continuously.
- **Acceptance:** a spoken sentence produces mouth movement that starts and stops with the
  audio; a 30-second answer does not exceed the motor duty limit; muting the speaker also stops
  the mouth.
- **Depends on:** F-11, F-40.
- **Milestone:** M4.

### Sensing

#### F-20 — Switch inputs

- **Goal:** the four original switches produce clean, debounced events.
- **Description:** tummy, back (petting), tongue (feeding) and tilt switches are read with
  debouncing. Beyond raw press/release, the layer derives higher-level events that the reaction
  table can use: short press, long press, repeated press, and — for the back switch —
  *stroking*, i.e. repeated actuation within a window.
- **Acceptance:** no phantom triggers over an hour of idling; a deliberate stroke of the back is
  distinguished from a single press; the tilt switch reports orientation changes reliably when
  the Furby is picked up and tipped.
- **Depends on:** F-01.
- **Milestone:** M2.

#### F-21 — Light sensor

- **Goal:** know whether it is bright or dark, and notice sudden changes.
- **Description:** the forehead LDR is sampled continuously and exposed as a smoothed level plus
  two derived events: *got significantly brighter* and *got significantly darker*. The legacy
  sketch's threshold — a change of more than 10 % within one second — is the starting point.
  A slow ambient drift over the day must **not** fire the events.
- **Acceptance:** covering the forehead with a hand fires "darker"; switching the room light on
  fires "brighter"; a sunset does not fire anything; the level reading is stable enough not to
  oscillate at a fixed light level.
- **Depends on:** F-01.
- **Milestone:** M2.

#### F-22 — Eye lighting

- **Goal:** the eyes light up, and say something by *how* they light up.
- **Description:** the eyes are one red channel on one GPIO ([HW-D8](#hw-d8--eye-leds)), exposed
  as a switchable light. Because there is no colour to vary, the expressive vocabulary is
  temporal: **off, steady, slow pulse, double blink, fast blink**, and a named pattern is what the rest of the
  firmware asks for — never a colour. The assistant states of
  [F-44](#f-44--assistant-state-feedback) and the modes of [F-50](#f-50--mode-manager) each map
  onto one pattern, and the mapping is a table, not code.
  Quiet hours must reach the eyes: if PWM dimming proves usable
  ([HW-D8](#hw-d8--eye-leds)) the night level is a dim one, otherwise it is off.
- **Acceptance:** each named pattern is distinguishable from the others across a room; a pattern
  keeps running unattended without drift or flicker; the eyes can be switched from Home
  Assistant; the quiet-hours level takes effect at the configured time.
- **Depends on:** F-01, HW-D8.
- **Implementation note:** [HW-D9](#hw-d9--a-second-eye-colour-channel) may later add a second
  colour channel. Keep the pattern table the interface, so that a second channel becomes a new
  column rather than a rewrite.
- **Milestone:** M2.

### Infrared

#### F-30 — Infrared receive

- **Goal:** recognise Furby-to-Furby messages from another Furby.
- **Description:** raw IR timings are captured and **decoded**, not pattern-matched: classify each
  gap as short or long, assemble the start bit plus 8 data bits, and validate that the high
  nibble is the inverse of the low nibble ([§3.3](#33-the-infrared-protocol)). The result is a
  message number 0–15, surfaced as a named event. A failed checksum means "not a Furby" and is
  discarded. Only the short/long gap threshold needs tuning against the real receiver.
- **Acceptance:** a second Furby (or a replay of a captured code) is recognised by its message
  number and name; ordinary household remotes are rejected by the checksum rather than
  mis-recognised; all 16 numbers decode, including the two that were never captured.
- **Depends on:** F-01.
- **Milestone:** M6.

#### F-31 — Infrared transmit

- **Goal:** send Furby messages to another Furby.
- **Description:** transmit any of the 16 messages on the forehead IR LED, **generated from its
  number** rather than replayed from a stored array, repeated 6 times as the original does.
  Triggerable from Home Assistant and from the reaction table.
- **Acceptance:** a second Furby reacts to a transmitted greeting; our own receiver
  ([F-30](#f-30--infrared-receive)) recognises our own transmission in a loopback test; all 16
  numbers transmit, which is also the opportunity to discover what messages **#2 and #8** mean.
- **Depends on:** F-30 (shares the codec).
- **Milestone:** M6.

### Audio & Voice

#### F-40 — Audio output chain

- **Goal:** the Furby can play arbitrary audio through its speaker at a controlled volume.
- **Description:** the output path from an audio stream to the speaker, including volume control
  with minimum/maximum limits, mute, and ducking so a spoken answer can talk over other audio.
  Must be able to play a stream received from Home Assistant (a TTS response) as well as a
  locally generated tone for diagnostics.
- **Acceptance:** a TTS response plays intelligibly at a normal listening distance; volume
  changes take effect immediately; a diagnostic tone confirms the path without any network.
- **Depends on:** F-01, HW-D1, HW-D3.
- **Implementation note:** assistant answers and announcements arrive as **raw PCM chunks** over
  Wyoming ([ARCH-D2](#52-arch-d2--home-assistant-voice-transport)), so no decoder is needed; they
  are resampled to 16 kHz. Signals and diagnostic tones are RTTTL, rendered by `furby_audio`.
- **Milestone:** M3.

#### F-41 — Microphone chain

- **Goal:** capture clean 16 kHz mono speech suitable for a speech-to-text pipeline.
- **Description:** microphone capture at **16 kHz, 16-bit, mono**, with the conditioning that
  makes a cheap microphone usable: a high-pass to remove rumble, gain, and a look-ahead limiter
  to stop clipping when someone speaks close to the toy. A level readout in dBFS is required for
  diagnostics and for tuning gain. The T-Watch parameters in
  [Appendix B](#b1-audio-dsp-parameters) are the starting values.
- **Acceptance:** speech at 1 m lands in a healthy level range without clipping; the motor
  running does not render speech unintelligible (or, if it does, this is documented and the
  motor is muted during listening); the level readout responds correctly to silence and to
  loud speech.
- **Depends on:** F-01, HW-D2.
- **Milestone:** M3.

#### F-42 — Voice assistant pipeline

- **Goal:** talk to the Furby and get a spoken answer from Home Assistant.
- **Description:** the full interaction: trigger → listen → stream audio → receive the
  transcript, the answer text, and the spoken answer → play it. Two triggers, selected by dock
  state ([HW-D7](#hw-d7--wake-word-strategy)): **docked**, the device streams continuously and
  Home Assistant detects the wake word; **undocked**, push-to-talk on the tummy switch only.
  Push-to-talk is built first — it is a prerequisite for testing everything else. The pipeline
  must handle errors visibly (see [F-44](#f-44--assistant-state-feedback)) and time out rather
  than hang. Home Assistant keeps the conversation context and resets it after its own timeout.
- **Acceptance:** press tummy → speak a command → Home Assistant executes it → the Furby speaks
  the answer; **while docked, saying the wake word starts the same interaction hands-free, and
  while undocked it does not**; a network failure mid-request produces a visible error state and
  returns to idle; the device recovers without a reboot.
- **Depends on:** F-40, F-41, F-20, F-63 (dock state).
- **Implementation note:** the device is a **Wyoming satellite**
  ([ARCH-D2](#52-arch-d2--home-assistant-voice-transport)): it listens on a TCP port, Home
  Assistant finds it by zeroconf and connects to it. It requests pipeline runs and handles the audio and pipeline
  events of the protocol. No access token is stored on the device. The T-Watch assist client is
  *not* the reference here; its capture and playback layers
  ([B1](#b1-audio-dsp-parameters), [B2](#b2-microphone-and-speaker-drivers)) still are.
- **Milestone:** M3.

#### F-43 — Mode-dependent voice

- **Goal:** the Furby's voice matches its mode.
- **Description:** normal, **cute** (high, childlike) and **evil** (low, sinister) are rendered
  by Home Assistant using different TTS voices or pitch settings. The device only communicates
  *which mode it is in*; the mapping from mode to voice lives in Home Assistant so it can be
  changed without a reflash. A voice belongs to an Assist pipeline, so there is one pipeline per
  mode, and `script.furby_voice` selects it for the satellite. A phrase may borrow another mode's
  voice; afterwards the voice of the current mode returns. Changing the pipeline ends Home
  Assistant's wake word run without a word, so an automation reports it (`set/voice_changed`) and
  the device starts a new one.
- **Acceptance:** the same sentence spoken in all three modes is audibly distinct; switching
  mode changes the voice of the very next utterance.
- **Depends on:** F-42, F-50.
- **Milestone:** M4.

#### F-44 — Assistant state feedback

- **Goal:** you can see what the Furby is doing without listening.
- **Description:** the assistant's states drive the eyes and the body: *listening* (e.g. ears up,
  eyes wide, a distinct eye pattern per [F-22](#f-22--eye-lighting)), *thinking*, *speaking*
  (mouth animation via
  [F-12](#f-12--talk-animation)), *error* (a visible, unmistakable signal). Feedback must
  degrade gracefully during quiet hours — visual only, no motor.
- **Acceptance:** an observer can tell listening from thinking from speaking across a room; an
  error is obvious; during quiet hours the same states are conveyed without motor noise.
- **Depends on:** F-22, F-11, F-42.
- **Milestone:** M4.

#### F-45 — Volume and quiet hours

- **Goal:** the Furby is loud enough by day and unobtrusive at night.
- **Description:** a time-of-day schedule controls speaking volume, whether the motor may run,
  and whether the Furby may speak unprompted at all. The legacy sketch's behaviour is the
  starting point: motor allowed 08:00–20:00, speech allowed 08:00–22:00, volume 75 % between
  09:00 and 19:00, 50 % at the shoulders and 25 % otherwise. Explicitly requested interactions
  (someone pressed the tummy and asked a question) must still work outside those windows, just
  quietly — the restriction applies to *unprompted* output. A phrase the
  Furby asks for because someone touched it, such as the announcement of a new mode, counts as
  requested.
  The schedule is not the only gate: **dock state matters too**
  ([HW-D5](#hw-d5--power)). Docked, power is free and only the mechanical duty limit of
  [F-72](#f-72--motor-safety-limits) applies. Undocked, unprompted output should also be
  restrained to protect runtime.
- **Acceptance:** an event-triggered phrase at 23:00 does not play; a direct voice request at
  23:00 is answered quietly; volume steps correctly at the schedule boundaries; the schedule is
  configurable from Home Assistant; undocked, unprompted output is measurably rarer than docked.
- **Depends on:** F-01, F-40, F-63 (dock state).
- **Milestone:** M3.

### Personality

#### F-50 — Mode manager

- **Goal:** the Furby has three personalities, and remembers which one it is in.
- **Description:** a mode of `normal`, `cute` or `evil`, settable from Home Assistant and from
  physical interaction, persisted across reboots. Changing mode has an immediate visible and
  audible effect: **evil mode lights the eyes and keeps them lit**, where the other modes leave
  them to the assistant states, and the mode change is announced with the corresponding phrase
  from the catalogue (`002-Cute-Mode` / `002-Evil-Mode`). Mode influences the TTS voice
  ([F-43](#f-43--mode-dependent-voice)), the eye pattern, the reaction table and the phrase
  variant chosen for an event.
- **Acceptance:** setting evil mode lights the eyes, announces it, and the next phrase uses the
  evil voice; leaving evil mode returns the eyes to the normal behaviour; the mode survives a
  power cycle; every mode has a defined eye pattern.
- **Depends on:** F-22, F-42, ARCH-D4.
- **Milestone:** M4.

#### F-51 — Sensor reaction mapping

- **Goal:** touching the Furby makes it react like a Furby.
- **Description:** a **configurable table** mapping an input event (tummy press, back stroke,
  tongue press, tilt, sudden light change, IR message received) to a reaction: an animation, a
  phrase request, an eye effect, or a combination. Entries are mode-dependent — evil mode reacts
  differently to being stroked than cute mode. The table must be editable without a firmware
  change; reactions have cooldowns so repeated poking does not produce a machine-gun of phrases.
- **Acceptance:** stroking the back produces a visible, mode-appropriate reaction; poking ten
  times in five seconds produces at most the configured number of reactions; changing an entry
  in the table takes effect without recompiling.
- **Depends on:** F-20, F-21, F-11, F-50.
- **Milestone:** M4.

#### F-52 — Idle and ambient behaviour

- **Goal:** the Furby feels alive when nobody is talking to it.
- **Description:** when idle, the Furby blinks and shifts occasionally at randomised intervals.
  In darkness it goes to sleep — moving into the sleeping pose, closing its eyes and going quiet
  — and wakes on light or on touch, with an appropriate animation. Idle behaviour respects quiet
  hours and yields immediately to any real interaction.
- **Acceptance:** left alone in a lit room, the Furby blinks at irregular, natural-looking
  intervals; covering it makes it fall asleep within a defined time; uncovering or touching it
  wakes it; during quiet hours it stays still.
- **Depends on:** F-11, F-21, F-45.
- **Milestone:** M4.

### Smart Home Integration

#### F-60 — Phrase catalogue

- **Goal:** prepared events produce funny, varied, mode-appropriate phrases.
- **Description:** the catalogue of ~52 prepared phrases ([Appendix C](#appendix-c--phrase-catalogue))
  lives in **Home Assistant**, not on the device. It is structured by trigger, with two
  modifiers already present in the source material:
  - **`-Serious` variants** — a second, escalated line, used when the event repeats or persists.
  - **`Variant-*` entries** — interchangeable alternatives, picked at random so the Furby does
    not repeat itself.

  Selection logic: pick the entry for the trigger, apply the escalation rule if the event is a
  repeat, choose randomly among variants, avoid repeating the most recent choice, then send it
  to the device with the current mode.
- **Acceptance:** each prepared event produces its phrase; a repeated event within the
  escalation window produces the `-Serious` line; triggering an event with variants five times
  does not repeat the same line twice in a row; adding a phrase requires no firmware change.
- **Depends on:** F-61, F-43.
- **Implementation note:** `script.furby_phrase` in `homeassistant/packages/furby.yaml`. A repetition
  within ten minutes escalates; a caller can also ask for the `-Serious` line explicitly, or rule it
  out, which covers both readings of [§13.2](#132-open-questions).
- **Milestone:** M5.

#### F-61 — Speak interface

- **Goal:** Home Assistant can make the Furby say anything, with expression.
- **Description:** a single call the device exposes: **speak(text, mode, animation, priority)**.
  The device requests the spoken rendering in the given mode, plays it, animates accordingly,
  and enforces quiet hours and volume. Priority decides what happens when something is already
  playing: queue, interrupt, or drop. An alarm-class phrase (fire, water, intruder) must
  interrupt and must ignore the quiet-hours suppression.
  `assist_satellite.announce` carries nothing but audio, and Home Assistant refuses a second one
  while the first is playing. The work is therefore split:

  | Part | Where |
  | --- | --- |
  | Text → audio in the mode's voice ([F-43](#f-43--mode-dependent-voice)) | Home Assistant, `script.furby_speak` |
  | Queue of normal phrases | Home Assistant, by the script's `mode: queued` |
  | Priority and animation | A hint over MQTT (`set/speak_hint`), valid for the announcement that follows |
  | Interrupting for an alarm | The device cuts its playback short and reports it as played, so that Home Assistant lets the alarm through; `script.furby_alarm` repeats until it is |
  | Quiet hours, volume, movement | The device. A suppressed announcement is swallowed silently |
- **Acceptance:** calling it from Home Assistant makes the Furby speak with the right voice and
  movement; a normal phrase during an ongoing utterance queues rather than overlapping; an
  alarm-class phrase interrupts immediately and plays even at night.
- **Depends on:** F-40, F-45, F-50, F-11.
- **Milestone:** M5.

#### F-62 — Events to Home Assistant

- **Goal:** everything the Furby notices is available for automation.
- **Description:** the device emits events for sensor triggers (tummy, back, tongue, tilt, light
  change), IR messages received, mode changes, assistant lifecycle, and faults. Event names are
  stable and documented, so automations do not break.
- **Acceptance:** every event appears in Home Assistant with a stable name and useful payload; an
  automation can be built on each of them; the naming is documented in this FSD.
- **Depends on:** F-20, F-21, F-30, F-50.
- **Milestone:** M5.

#### F-63 — Diagnostics

- **Goal:** the Furby's health is visible without opening it.
- **Description:** exposed diagnostics: uptime, WiFi signal, free memory, current cam position
  and homing status, motor fault counters and duty usage, last assistant error, microphone
  level, current mode and volume, plus **dock state, charge state and battery voltage**
  ([HW-D5](#hw-d5--power)). One input is planned for the charger's two status outputs, which is
  enough for the dock state; telling "charging" from "full" takes a second one. Dock state is not merely diagnostic — it selects the trigger mode in
  [F-42](#f-42--voice-assistant-pipeline) and gates unprompted output in
  [F-45](#f-45--volume-and-quiet-hours) — and battery voltage is what triggers the
  `003-Low-Battery` phrase from [Appendix C1](#c1-system).
- **Acceptance:** a Home Assistant dashboard shows all of them; a deliberately induced motor
  stall increments the fault counter visibly; the homing status correctly reads "not homed"
  after a fault; lifting the Furby off its base changes the dock state within a second.
- **Depends on:** F-10, F-42, ARCH-D4.
- **Milestone:** M5.

### Operations

#### F-70 — Update and recovery

- **Goal:** the Furby can always be recovered without disassembly.
- **Description:** over-the-air updates, plus a safe mode that comes up with networking and
  update capability only, entered automatically after repeated boot failures. Physical
  disassembly must never be the only recovery path.
- **Acceptance:** an OTA update succeeds from the normal state; deliberately flashing a broken
  build results in safe mode, from which a good build can be flashed over the air.
- **Depends on:** F-01.
- **Milestone:** M6.

#### F-71 — Quiet-hours enforcement

- **Goal:** the quiet-hours policy is enforced consistently everywhere.
- **Description:** a single policy point that every output path consults — speech, motor,
  eye brightness, idle behaviour. Not a rule re-implemented per feature. Includes the alarm-class
  override from [F-61](#f-61--speak-interface).
- **Acceptance:** each output type is verifiably suppressed or attenuated at the boundary time;
  an alarm-class phrase overrides it; there is exactly one place in the code where the policy
  is decided.
- **Depends on:** F-45.
- **Milestone:** M6.

#### F-72 — Motor safety limits

- **Goal:** the 28-year-old gearbox survives.
- **Description:** a maximum continuous run time, a duty-cycle limit over a rolling window, a
  cool-down after heavy use, and a hard stop plus fault on stall. Talk animation
  ([F-12](#f-12--talk-animation)) and idle behaviour are the main consumers and must both be
  throttled by this budget.
  The budget is **mechanical, and applies in both dock states**. Undocked, a second and stricter
  budget applies on top of it to protect runtime ([HW-D5](#hw-d5--power)) — the mechanical limit
  is never relaxed just because the Furby is on its charger.
- **Acceptance:** a five-minute continuous talk animation stays within the duty budget by
  thinning out movement rather than running the motor constantly; a stall stops the motor
  within the timeout; the fault is visible in diagnostics and clears on a successful re-home;
  the mechanical limit is identical docked and undocked.
- **Depends on:** F-10, F-63 (dock state).
- **Milestone:** M6.

---

## 10. Home Assistant Interface

This contract is carried by **two separate transports**, and it matters which one carries what:

- **Voice and announcements** go over the Wyoming satellite connection
  ([ARCH-D2](#52-arch-d2--home-assistant-voice-transport)). That gives an `assist_satellite`
  entity and a wake-word select — and nothing below.
- **Everything below** — every control in §10.1 and every event in §10.2 — is carried by
  `furby_link` over MQTT ([ARCH-D4](#54-arch-d4--control-and-event-transport)).

### 10.1 Exposed controls

| Control | Entity | Purpose |
| --- | --- | --- |
| Mode | `select` | `normal` / `cute` / `evil` |
| Volume | `number` (%) | Current speaking volume; holds until the schedule's next step |
| Eyes | `light` | Manual override of the eye pattern ([F-22](#f-22--eye-lighting)) until the mode changes; brightness if PWM proves usable; no colour, see [HW-D8](#hw-d8--eye-leds) |
| Quiet hours | `switch` | Master switch for the schedule |
| Schedule | `text` (HH:MM), `number` (%) | The windows and volumes of [A5](#a5-quiet-hours-and-volume-schedule) |
| Animation | `select` | Plays the chosen one and returns to `idle` |
| Infrared message | `select` | Sends the chosen one ([F-31](#f-31--infrared-transmit)) and returns to `idle` |
| Re-home, Restart | `button` | |
| Docked, Assistant | `binary_sensor`, `sensor` | State only |
| Speak | `script.furby_speak`, `script.furby_alarm` | The [F-61](#f-61--speak-interface) entry points |
| Diagnostics | `sensor`, `binary_sensor` | [F-63](#f-63--diagnostics) |

Topics live under `furby/<device>/`: `availability`, `state` and `diagnostics` are retained,
`event/<name>` and `set/<control>` are not.

### 10.2 Emitted events

Each is an `event` entity and an MQTT topic. Names are stable. The payload carries `event`,
`event_type`, `source` and `timestamp`, plus the members listed.

| Event | Fired when | Event types |
| --- | --- | --- |
| `furby.touched` | A switch produced a derived event (`which`, `kind`, `count`) | `tummy_press`, `back_stroke`, `tongue_long_press`, `tilt_tipped`, … |
| `furby.light_changed` | Significant brightness change (`direction`, `level`) | `brighter`, `darker` |
| `furby.ir_received` | A Furby IR message was recognised (`message`, `number`, `own` for our own echo) | The 16 message names |
| `furby.mode_changed` | Mode changed (`from`, `to`) | The new mode |
| `furby.assist` | Assistant lifecycle transition (`state`, `code` for errors) | `idle`, `listening`, `thinking`, `speaking`, `announcing`, `error`, `timer_finished`, `offline` |
| `furby.fault` | A motor fault (`kind`, `count`) | `stall`, `sync_missing`, `lost_position` |
| `furby.dock_changed` | Placed on or lifted off the charging base (`docked`) | `docked`, `undocked` |
| `furby.phrase_requested` | The Furby wants something said (`phrase`, `mode`): start-up, new mode, empty battery, reaction table | `requested` |

### 10.3 Naming conventions

- Device/host name: `d03n3rFurby` (carried over from the legacy project). The Wyoming satellite
  advertises itself under the same name, so both transports present one device.
- Entities are prefixed with the device name by the integration; feature IDs are **not** part of
  entity names.
- Event names are lower snake case under the `furby.` namespace.

---

## 11. Non-functional Requirements

| ID | Requirement |
| --- | --- |
| NFR-1 | **Mechanical safety.** The motor must never run continuously beyond its configured limit, and a stall must stop drive within a bounded time. |
| NFR-2 | **Graceful degradation.** Without WiFi or Home Assistant, the Furby still moves, blinks and reacts to touch. It only loses speech. |
| NFR-3 | **Recoverability.** Firmware recovery never requires opening the Furby. |
| NFR-4 | **Quiet by default.** No unprompted noise or movement outside the configured windows, except alarm-class events. |
| NFR-5 | **Stability.** The device runs for at least a week without a reboot, memory leak or degraded response. |
| NFR-6 | **Latency.** Push-to-talk to "listening" feedback is perceptually immediate; the end-to-end voice interaction is not noticeably slower than a comparable Home Assistant voice satellite. |
| NFR-7 | **Editability.** Phrases, the pose table and the reaction table can all be changed without recompiling firmware. |
| NFR-8 | **No secrets in the repository.** Credentials and tokens come from an ignored local file. |
| NFR-9 | **Testability.** Logic that does not touch hardware is a `lib/` module free of `Arduino.h`, covered by unit tests that run on the host. CI runs them on every push ([F-02](#f-02--repository-layout-build-and-validation)). |

---

## 12. Repository Layout

```
esp32-furby/
├── README.md
├── .github/workflows/          ← CI: lint, tests, simulator, firmware build on every push
├── docs/
│   ├── FSD.md                  ← this document
│   ├── commissioning.md        ← from the first flash to a calibrated Furby
│   ├── hardware.md             ← pin map, wiring, measurements — what the device is
│   ├── hardware-todo.md        ← rework, inspections and measurements still outstanding
│   ├── SmartFurby.fzz          ← the circuit design the pin map is read from
│   └── decisions/              ← one file per resolved decision, if they grow
├── firmware/                   ← PlatformIO project (ARCH-D3)
│   ├── platformio.ini          ← pins the pioarduino platform fork; one environment per purpose
│   ├── src/                    ← the layer that touches hardware
│   ├── lib/                    ← one library per module from §6.3, free of Arduino.h
│   ├── web/                    ← the page the device serves
│   ├── test/                   ← host-run unit tests and benchmarks
│   ├── simulator/              ← the whole firmware minus src/ as a Linux program, and its tests
│   └── config.example.h        ← template; the real config.h is git-ignored
├── homeassistant/
│   ├── packages/furby.yaml     ← phrase catalogue, speak scripts, voice per mode
│   ├── blueprints/             ← "Furby comments on an event"
│   └── tests/                  ← against a real Home Assistant core
└── scripts/                    ← linters and size check, the same locally and in CI
```

Credentials live only in the ignored `firmware/config.h`
([NFR-8](#11-non-functional-requirements)). The legacy `config.h` in the project history was
deliberately emptied before sharing and stays that way.

---

## 13. Open Questions & Decision Log

### 13.1 Open decisions

| ID | Decision | Blocks | Status |
| --- | --- | --- | --- |
| [HW-D2](#hw-d2--microphone) | Original electret vs. MEMS microphone | F-41 | Open — measurement pending; estimate favours MEMS given HW-D7 |
| [HW-D3](#hw-d3--speaker-and-amplifier) | Speaker and amplifier path | F-40 | Open — measurement pending; estimate favours original transducer + I²S amp |
| [HW-D9](#hw-d9--a-second-eye-colour-channel) | A second eye colour channel | F-50 (colour as a mode signal) | Open — a GPIO is available; now gated only on space in the head. Resolve before M4 |

### 13.2 Open questions

1. **`-Serious` semantics.** Does it mean *"the event repeated, so escalate"*, or is it — as
   `AirQuality-Serious` and `ClimateWarning-Serious` read — a *reply to an announcement another
   system just made*? Both work ([F-60](#f-60--phrase-catalogue)); which one an entry needs is
   decided by the automation that calls it.
2. **Cam position table.** The named poses in [F-11](#f-11--named-poses-and-animation-sequencer)
   must be calibrated against the actual gearbox. Is a reference table from the original
   available, or do we measure all of them empirically during M2?
3. **Second Furby.** Is one available for testing [F-30](#f-30--infrared-receive) /
   [F-31](#f-31--infrared-transmit), or do we test against recorded codes only?
4. **Meaning of IR messages #2 and #8.** Their frames are known and reproducible
   ([A3](#a3-the-infrared-protocol-decoded)), but not what they say. Two ways to find out:
   transmit them at a real Furby and watch, or mine the original source listing
   ([A8](#a8-sources)) once it is reachable.
5. **Wake word cross-triggering.** Does "Hey Furby" false-trigger on "Ok Nabu" in the same room?
   The verification task is in [HW-D7](#hw-d7--wake-word-strategy): say "Ok Nabu" twenty times
   with both models enabled and count. The phrase itself is agreed; this checks it in practice
   and is cheap to redo if it fails.

### 13.3 Resolved decisions

| Decision | Resolution | Date |
| --- | --- | --- |
| Speech source | All speech is live Home Assistant TTS; no pre-rendered on-device samples | 2026-09-04 |
| Behaviour depth | Reactions, animations and modes; **no** needs/mood simulation | 2026-09-04 |
| Motion sensing | Original gearbox retained, using **both** the optical encoder and the sync switch | 2026-09-04 |
| Documentation language | English, except the German phrase content | 2026-09-04 |
| [ARCH-D1](#51-arch-d1--firmware-framework) | **Custom firmware**, no ESPHome — space budget for add-on modules and the audio stack decided it | 2026-09-07 |
| [ARCH-D2](#52-arch-d2--home-assistant-voice-transport) | **Wyoming satellite** rather than the raw Assist WebSocket — above the `assist_satellite` feature ceiling, no token on the device, TTS as raw PCM | 2026-09-07 |
| [ARCH-D3](#53-arch-d3--framework-flavour-and-toolchain) | **PlatformIO + Arduino-ESP32 3.x via the `pioarduino` platform fork** | 2026-09-07 |
| [ARCH-D4](#54-arch-d4--control-and-event-transport) | **MQTT with Home Assistant discovery** for controls and events — no integration to maintain, the broker is already there | 2026-12-22 |
| Satellite discovery | **Zeroconf** — the device announces `_wyoming._tcp`, which survives a DHCP change | 2026-12-22 |
| Tunable values | **Settings on the device, edited on its web page** — a measurement becomes a number in a form, not a reflash | 2026-12-22 |
| Audio hardware support | **All paths of HW-D2 and HW-D3 are built in** and selected by a setting, so that the bench decides, not the schedule | 2026-12-22 |
| [F-61](#f-61--speak-interface) split | **Audio by `announce`, priority and animation by an MQTT hint**, queueing in Home Assistant | 2026-12-22 |
| [HW-D1](#hw-d1--mcu-choice) | **ESP32 classic**, WROOM-class module — on hand, familiar, legacy pin map transfers; the S3 buys nothing once wake word runs server-side | 2026-09-07 |
| [HW-D5](#hw-d5--power) | **Li-ion + wireless charging, mostly docked.** The battery is a peak buffer for motor inrush, not an energy store | 2026-09-07 |
| [HW-D7](#hw-d7--wake-word-strategy) | **Two trigger modes by dock state:** docked → continuous stream with server-side wake word; undocked → push-to-talk. Phrase **"Hey Furby"** — "Ok Furby" would collide with "Ok Nabu" in the same room | 2026-09-07 |
| [HW-D8](#hw-d8--eye-leds) | **Red LEDs, one GPIO, on/off** — not addressable. The eyes carry a pattern, never a colour; F-22, F-44 and F-50 are written against that | 2026-09-08 |
| [HW-D4](#hw-d4--motor-driver) | **Adafruit TB6612**, channel A, on the legacy three pins — a MOSFET bridge, which is what a battery rail needs. Its STBY pin goes on a GPIO. *Pin-level detail is from the circuit design, not yet from the board* | 2026-09-12 |
| [HW-D6](#hw-d6--gpio-budget) | **The WROOM module suffices; no port expander.** The tilt switch and the dock signal go on the input-only GPIO36/39 with external pull-ups. *Rests on the same pin map* | 2026-09-12 |

---

## Appendix A — Salvaged from the legacy sketch

Preserved from `SmartFurby.ino` and `config.h` because it encodes real hardware knowledge.

### A1. Legacy pin map

| Signal | GPIO | Notes |
| --- | --- | --- |
| Status LED | 2 | On-board LED |
| Light sensor (LDR) | 34 | Input-only pin, ADC |
| Cam position sensor | 18 | `INPUT_PULLUP` — the optical encoder |
| IR receiver (head) | 19 | `INPUT_PULLUP` |
| IR transmit LED (head) | 27 | |
| Motor PWM | 13 | LEDC |
| Motor forward | 12 | |
| Motor backward | 14 | |
| MP3 module RX / TX | 16 / 17 | Obsolete — the DFPlayer is dropped |

**This is what the sketch used, not what the device has.** The working map is
`docs/hardware.md §2`. Three rows above are actively misleading if carried across:

- **GPIO2 is not a status LED.** It drives the eye LEDs through Q2.
- **GPIO18 wants a pull-down, not `INPUT_PULLUP`.** The phototransistor feeds the pin from 3V3.
  The sketch only ever had a stub there, so the value was never exercised.
- **The sync switch is missing here.** It is on GPIO32.

### A2. Motor drive parameters

```
LEDC channel      1
PWM frequency     12000 Hz
PWM resolution    8 bit
Running duty      150 / 255   (~59 %)
```

The duty is a **conservative starting point, not a characterised nominal**: it was chosen to run
the gearbox deliberately slowly under supervision, with no position feedback and a hand on the
power. The usable range is unmeasured — a bench-prototype task ([§8.1](#81-the-bench-prototype-m0)).

Direction change procedure, worth keeping — it prevents shoot-through and gearbox shock:

1. Stop: both direction pins LOW, duty 0.
2. Wait 10 ms.
3. Set the new direction pin HIGH (the other stays LOW).
4. Apply the running duty.

Step 1 is **coast**, not brake. Correct for a direction change; probably wrong for stopping at a
commanded angle, where a coasting camshaft overshoots. Braking (both direction pins HIGH) is the
open design point in [F-10](#f-10--motor-control-with-homing).

### A3. The infrared protocol, decoded

The legacy `config.h` held 14 raw timing arrays with no explanation of what they encoded. They
have since been decoded completely, and the protocol is now specified rather than copied.

**How it was derived.** `mrtee/furby-ir` (see [Sources](#a8-sources)) contains a PIC assembly
transmitter for this protocol. Its bit routine emits a pulse, sleeps, conditionally emits a
second pulse, then sleeps again — which makes a `1` two pulses separated by one sleep, and a `0`
one pulse followed by two sleeps. The frame is a start bit plus 8 bits shifted out right-first
(`rrf`), i.e. LSB first, and the byte is built by taking the message number, swapping the
nibbles, inverting the upper four bits and OR-ing them back in — producing `~N` in the high
nibble as a checksum. Each frame is sent 6 times.

**How it was verified.** Applying that rule to all 14 captured arrays yields a valid checksum
(`high == ~low`) in **14 of 14** cases, and re-encoding each message number reproduces the
captured array **byte for byte**. Independently, message #5 decodes to `PARTY2`, matching the
documented fact that message #5 is "Party!". The chance of 14 independent arrays satisfying a
4-bit checksum by luck is 16⁻¹⁴.

**Generating a frame** for message number `N` (0–15):

```
byte  = ((~N & 0x0F) << 4) | (N & 0x0F)
frame = [1] + [ (byte >> i) & 1  for i in 0..7 ]     # start bit, then LSB first
raw   = for each bit:  1 -> mark, short gap, mark, short gap
                       0 -> mark, long gap
```

Drop the trailing gap: a receiver ends the capture on timeout, so a captured frame is 27
entries — 14 marks and 13 gaps. In the captured data a mark and a short gap are ~275 µs and a
long gap ~850 µs; treat these as *observed* values and re-measure rather than hard-coding them,
since only the short/long ratio is structural.

**The message table.** Numbers and checksums are derived; the names come from the legacy
capture; the meaning column is what the name implies, not independently confirmed.

| # | Byte | Legacy name | Presumed meaning |
| ---: | --- | --- | --- |
| 0 | `0xF0` | `HELLO3` | Greeting |
| 1 | `0xE1` | `HELLO1` | Greeting |
| 2 | `0xD2` | *(reconstructed)* | **Unknown** |
| 3 | `0xC3` | `HELLO2` | Greeting |
| 4 | `0xB4` | `PARTY1` | Party |
| 5 | `0xA5` | `PARTY2` | Party — confirmed as "Party!" by an external source |
| 6 | `0x96` | `DANCE1` | Dance |
| 7 | `0x87` | `DANCE2` | Dance |
| 8 | `0x78` | *(reconstructed)* | **Unknown** |
| 9 | `0x69` | `MESING1` | "Me sing" |
| 10 | `0x5A` | `JOKE1` | Joke |
| 11 | `0x4B` | `YOUSING1` | "You sing" |
| 12 | `0x3C` | `HIDE2` | Hide and seek |
| 13 | `0x2D` | `HIDE1` | Hide and seek |
| 14 | `0x1E` | `YAWN1` | Yawn |
| 15 | `0x0F` | `SLEEP1` | Sleep |

**The two previously missing codes.** Generated from the rule above and therefore as reliable as
the 14 that round-trip exactly — but **their meaning is unknown**, and they have never been sent
at a real Furby. Verify before relying on them.

```c
// message #2 — byte 0xD2, frame 1 01001011
const uint16_t irUNKNOWN2[] PROGMEM = { 275U, 275U, 275U, 275U, 275U, 850U, 275U, 275U, 275U, 275U, 275U, 850U, 275U, 850U, 275U, 275U, 275U, 275U, 275U, 850U, 275U, 275U, 275U, 275U, 275U, 275U, 275U };

// message #8 — byte 0x78, frame 1 00011110
const uint16_t irUNKNOWN8[] PROGMEM = { 275U, 275U, 275U, 275U, 275U, 850U, 275U, 850U, 275U, 850U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U, 275U };
```

Note that #2 sits between two greetings (#1 and #3) and #8 between the dance and sing groups, so
both plausibly belong to those clusters — but that is inference from neighbours, not evidence.

The original 14 arrays remain in the legacy `config.h` in the project history; they are no
longer worth carrying forward, since any of the 16 frames is now generated from its number.

### A4. Infrared matching

The legacy matcher slid the candidate pattern along the captured buffer and accepted a timing
within a tolerance window:

```
tolerance = expected * 30 %      (but never less than 100 µs)
match     = expected - tolerance < actual < expected + tolerance
```

On a mismatch the match index reset to zero and the scan continued — a sliding-window matcher
that tolerates a noisy leading edge. It is robust and cheap, but obsolete: now that the frame
format is known ([A3](#a3-the-infrared-protocol-decoded)), the receiver should classify each gap
as short or long, assemble the 9 bits, and validate the nibble checksum. That is cheaper, works
for all 16 messages without a table, and rejects non-Furby signals outright.

### A5. Quiet hours and volume schedule

```
motor allowed     08:00 – 20:00
speech allowed    08:00 – 22:00
volume            75 %   09:00 – 19:00
                  50 %   08:00 – 09:00 and 19:00 – 20:00
                  25 %   otherwise
```

### A6. Light sensor threshold

The LDR was sampled continuously and evaluated once per second; a change of more than **10 % of
the current reading** within that second counted as a significant brightening or darkening.
(The legacy implementation had the two branches inverted relative to their comments — worth
noting so the bug is not reproduced.)

### A7. Deliberately dropped

| Legacy element | Why dropped |
| --- | --- |
| DFPlayer Mini + SD card samples | Replaced by live Home Assistant TTS |
| MQTT topic scheme | The scheme is dropped; MQTT itself is the transport of [ARCH-D4](#54-arch-d4--control-and-event-transport) |
| Hand-rolled WiFi scan/connect logic | Provided by the framework |
| Daily scheduled restart | A workaround for leaks; NFR-5 requires fixing the cause instead |
| `setCpuFrequencyMhz(80)` | Audio work needs the headroom |

### A8. Sources

External material this document draws on, so the reasoning can be re-checked later.

| Source | Used for |
| --- | --- |
| [Furby 1998 source code](https://archive.org/details/furby-source) — the original SPC81A assembly listing by David Hampton and Wayne Schulz, scanned by Sean Riddle (also as [PDF](https://www.seanriddle.com/furbysource.pdf) and as [plain text](https://archive.org/stream/furby-source/furbysource_djvu.txt)) | The authoritative reference for original firmware behaviour. **Not yet consulted** — archive.org is unreachable from the development session's network, which is restricted to GitHub and a few other hosts. Worth mining later for cam positions, sensor timings and the meaning of IR messages #2 and #8. |
| [`mrtee/furby-ir`](https://github.com/mrtee/furby-ir) — PIC assembly transmitter for the Furby IR protocol | The bit encoding, frame layout, nibble checksum and repeat behaviour that made [A3](#a3-the-infrared-protocol-decoded) possible. |
| [`d03n3rfr1tz3/TTGO.T-Watch.2020`](https://github.com/d03n3rfr1tz3/TTGO.T-Watch.2020) | The voice assistant building blocks in [Appendix B](#appendix-b--reusable-from-the-t-watch-project). |
| [ESPHome documentation](https://esphome.io) (`esphome/esphome-docs`) | The audio-stack constraints weighed in [ARCH-D1](#51-arch-d1--firmware-framework): no internal microphone ADC, no internal DAC. |
| [`home-assistant/core`](https://github.com/home-assistant/core) — `components/assist_pipeline/websocket_api.py` and `components/wyoming/assist_satellite.py` | The evidence behind [ARCH-D2](#52-arch-d2--home-assistant-voice-transport): `assist_pipeline/run` is alive and undeprecated, and the Wyoming integration builds a full `assist_satellite` entity with `announce` implemented. |
| [`pioarduino/platform-espressif32`](https://github.com/pioarduino/platform-espressif32) | The toolchain constraint in [ARCH-D3](#53-arch-d3--framework-flavour-and-toolchain): Arduino-ESP32 3.x on ESP-IDF 5.5 comes from this fork, not from the official PlatformIO platform. |
| [Wake words for Assist](https://www.home-assistant.io/voice_control/create_wake_word/) | The custom wake word training path in [HW-D7](#hw-d7--wake-word-strategy) — Piper-generated synthetic clips, trained in a published notebook. |

---

## Appendix B — Reusable from the T-Watch project

Source: `d03n3rfr1tz3/TTGO.T-Watch.2020` — the microphone, DSP and audio layers transfer directly.
Its assist client does not: that project talks to the raw Assist WebSocket, which
[ARCH-D2](#52-arch-d2--home-assistant-voice-transport) replaced with the Wyoming satellite. The
sample format is the same either way — signed 16-bit little-endian mono at 16 kHz.

### B1. Audio DSP parameters

`src/app/assist/assist_stream.{h,cpp}` — good starting values for [F-41](#f-41--microphone-chain):

| Parameter | Value | Purpose |
| --- | --- | --- |
| Ring buffer | 64 KB (~2 s) | Headroom against a stalling WiFi link |
| Block size | 512 samples | Per microphone read |
| High-pass | 250 Hz Butterworth at 16 kHz | Removes rumble and handling noise |
| Limiter ceiling | −12 dBFS | Prevents clipping on close speech |
| Limiter look-ahead | 160 samples (10 ms) | Gain is in place before the peak arrives |
| Limiter attack / release | ~4 ms / ~90 ms | Fast enough to catch plosives without pumping |
| Gain options | off, +18, +30, +36, +42 dB | Default +36 dB — speech at a few cm lands near −20 dBFS |
| Hard cap | 15 s | The reader stops itself |

### B2. Microphone and speaker drivers

- `src/hardware/micctl.{h,cpp}` — PDM MEMS microphone (SPM1423HM4H-B) via ESP32 I²S **PDM RX**
  (available on I2S0 only), 16 kHz / 16-bit, two pins (clock + data), with a deferred-stop
  mechanism so brief UI transitions do not tear the microphone down.
- `src/hardware/sound.{h,cpp}` — ESP8266Audio (earlephilhower): `AudioOutputI2S` plus generators
  for MP3, WAV and RTTTL, and sources for SPIFFS, PROGMEM and RAM. Under
  [ARCH-D2](#52-arch-d2--home-assistant-voice-transport) none of its decoders is needed; RTTTL as a
  cheap way to jingles and diagnostic tones is reproduced in `furby_audio`.

---

## Appendix C — Phrase catalogue

The 52 prepared phrases, in German. Lives in Home Assistant per
[F-60](#f-60--phrase-catalogue).

**Conventions:** `-Serious` marks an escalated/follow-up line for the same trigger (see
[§13.2](#132-open-questions)). `Variant-*` entries are interchangeable alternatives chosen at random;
each can also be requested by its full key, which suits the console-specific RetroPie lines.

### C1. System

| Key | Phrase |
| --- | --- |
| `001-Cute-Boot` | Förby einsatzbereit! |
| `001-Evil-Boot` | Förby einsatzbereit! |
| `002-Cute-Mode` | Zerstörungsmodus, deaktiviert! |
| `002-Evil-Mode` | Zerstörungsmodus, aktiviert! |
| `003-Low-Battery` | Förby nach Hause transportieren! |

### C2. House and doorbells

| Key | Phrase |
| --- | --- |
| `DoorBell` | Mach doch mal einer die Tür auf! |
| `DoorBell-Serious` | Alter, ist da jemand auf der Klingel eingeschlafen? |
| `Door-Open-from-Outside` | Willkommen zu Hause, Bewohner! |
| `MailBell` | Wer hat denn nun schon wieder was in den Briefkasten geworfen? |
| `MailBell-Serious` | Alter, wie lange kann man denn brauchen um etwas in den Briefkasten zu legen? |
| `PhoneBell` | Seid ihr taub? Das Telefon hat gebimmelt! |
| `PhoneBell-Serious` | Seid ihr taub? Das Telefon hat ganz schön lange gebimmelt! |
| `PrinterBell` | Hui, da liegt was neues im 3D Drucker! |
| `WashBell` | Die Wäsche ist fertig gewaschen. Kümmer sich doch mal einer darum! |
| `DishBell` | Hey, der Spüli ist fertig! |
| `BirdBell` | Heeh? Wenn dann hast du hier einen Vogel! |

### C3. Climate and air

| Key | Phrase |
| --- | --- |
| `AirQuality` | Bah, hier ist dicke Luft! |
| `AirQuality-Serious` | Ihr habt die Frau gehört, jetzt macht doch endlich mal! |
| `AirQuality-OpenWindow` | Ja verdammt, machen wir doch schon! |
| `AirHumidity` | Heul doch! |
| `AirHumidity-Serious` | Ich schick dich gleich in die Wüste? |
| `ClimateWarning` | Panik, Panik! |
| `ClimateWarning-Serious` | Klingt schlau was die Frau da sagt. |
| `Balcony-Open-Cold` | Pass auf, es ist kalt draußen! |
| `Balcony-Open-Hot` | OMG, was tust du? Es ist viel zu warm draußen! |

### C4. Weather

| Key | Phrase |
| --- | --- |
| `WeatherWarning-Rain` | Ach, wir sind doch nicht aus Zucker! |
| `WeatherWarning-Rain-Serious` | Bestimmt nur bisschen Nieselregen! |
| `WeatherWarning-Sun` | Genau, sonst verbrennst du dich! |
| `WeatherProbe` | Hui, da bin ich schon ganz aufgeregt! |
| `WeatherProbe-Serious` | Schnell, schnapp sie dir! |

### C5. Alarms

These are the **alarm class** referenced in [F-61](#f-61--speak-interface): they interrupt and
override quiet hours.

| Key | Phrase |
| --- | --- |
| `FireAlarm` | FEUER, FEUER, FEUER! Alle raus hier! |
| `WaterAlarm` | Ohje, da ist Wasser, wo es nicht hingehört! |
| `IntruderAlarm` | Oh, hallo lieber Einbrecher. Bitte freundlich lächeln für die Kamera! |

### C6. Media and gaming

| Key | Phrase |
| --- | --- |
| `Kodi-Movie-Start` | Ist der Film auf deutsch? Weil, my english is not the yellow from the egg. |
| `Kodi-Music-Start` | Yeah, machen wir jetzt eine PAAHRTYYYY?? |
| `Kodi-Show-Start` | Oh supi, die Folge hab ich lange nicht mehr gesehen! |
| `Twitch-Start` | Ist das dieses Schtreaming von dem immer alle reden? |
| `Twitch-Stop` | Das war ein schöner Stream heute. |
| `RetroPie-Start` | Ich möchte ein Spiel spielen! |
| `RetroPie-Stop` | Och, noch fünf Minuten bitte! |
| `RetroPie-Variant-GB` | Hach, der GameBoy, mein alter Kumpel |
| `RetroPie-Variant-N64` | Ein bisschen Nintento 64 geht immer! |
| `RetroPie-Variant-PSX` | Jaa, lass uns PlayStation spielen! |
| `RaidLog` | Und, bist du Top DPS? |
| `RocketLog` | Und, hast du gewonnen? |

### C7. Presence (PaxCount)

| Key | Phrase |
| --- | --- |
| `PaxCount` | Sei doch ruhig da drüben! |
| `PaxCount-Serious` | Ja die sind alle nur hier um mich zu bestaunen! |
| `PaxCount-Variant-Bananen` | Was, Bananen, wo? BANANANA-BANANANANEN, will ich auch! |
| `PaxCount-Variant-Freibier` | Ich würd auch ein Bier nehmen, bitte! |
| `PaxCount-Variant-Party` | Siehst du hier jemanden feiern? |

### C8. Other devices

| Key | Phrase |
| --- | --- |
| `UselessBox-Idle-Pre` | Hey Tucan, alles fit in deiner Kiste? |
| `UselessBox-Idle-Post` | Ganz deiner Meinung, Tucan! |

**Total: 52 phrases.**

---

## Glossary

| Term | Meaning |
| --- | --- |
| **Cam angle** | Position of the camshaft in encoder steps, 0 … ~415. The single coordinate of all Furby movement. |
| **Homing** | Driving the camshaft to the sync switch to establish an absolute zero. |
| **Sync switch** | The original absolute position reference in the gearbox. |
| **Optical encoder** | LED + phototransistor reading slots in a base gear; produces the step count. |
| **Pose** | A named cam angle, e.g. `eyes_closed`. |
| **Animation** | A named sequence of poses with timing. |
| **Mode** | The Furby's personality: `normal`, `cute` or `evil`. |
| **Alarm class** | Phrases that interrupt playback and override quiet hours. |
| **Assist pipeline** | Home Assistant's speech-to-text → intent → text-to-speech chain. |
| **Quiet hours** | Time windows restricting unprompted speech, movement and light. |
| **`-Serious` variant** | An escalated/follow-up phrase for a repeated or persistent event. |
