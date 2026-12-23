# Commissioning

From a bare board to a working Furby, in an order in which nothing can break. The motor stays
locked until the pins have been verified, and every unwired part is simply switched off.

## 1. Flash it

```sh
cp firmware/config.example.h firmware/config.h   # WiFi, admin password, MQTT broker
pio run --project-dir firmware --target upload --target monitor
```

The first flash needs USB. The serial console reports the version, the flash size — at least 4 MB
are required — and every problem it finds in the configuration.

Once the device is online, updates go over the air:

```sh
PLATFORMIO_UPLOAD_FLAGS="--auth=<FURBY_ADMIN_PASSWORD>" \
  pio run --project-dir firmware --target upload --upload-port d03n3rFurby.local
```

## 2. Open the web page

`http://d03n3rFurby.local/`, user `furby`, password `FURBY_ADMIN_PASSWORD`. It stays off while that
password still reads `change-me`. The page is unencrypted HTTP, meant for the home network only.

| Tab | For |
| --- | --- |
| Calibration | Move the shaft step by step, save poses, try animations |
| Settings | Every pin, limit, threshold and time, with its default and explanation |
| Behaviour | The reaction table and the animations as JSON |
| Status | Contradictions in the configuration, live state, diagnostics, test tone, infrared |

A pin of `-1` means "not wired" and switches off whatever depends on it. The *Status* tab lists
contradictions such as a pin used twice, or an input-only pin used as an output.

## 3. Inputs first, motor still locked

1. Compare the `pins` group with the board ([hardware-todo.md](hardware-todo.md), 2.1).
2. Press every switch, cover the light sensor, and watch *Inputs* and *light level* in the *Status*
   tab. A switch that reads the wrong way round: `sense.switches_active_low`.
   *Send infrared* must show up as the last *infrared* message received; an ordinary remote does
   not, because only Furby messages are decoded.
3. *Test tone*, once the amplifier is wired and `audio.speaker` is set.

## 4. Release the motor

Only after the motor pins have been verified and the supply has its bulk capacitance
([hardware-todo.md](hardware-todo.md), 4.3). Keep a hand on the power switch.

1. Set `motion.home_on_boot` off and `motion.enabled` on, save, restart.
2. *Calibration* → `+5`, then `-5`. The count must follow, in the right direction. A stall fault
   although the motor turns means that the encoder is not counting: check `motion.encoder_pull`.
   Turning the wrong way: `motion.inverted`.
3. *Home*. The shaft turns until the sync switch closes. A "sync missing" fault although it passes
   the switch: check `motion.sync_active_low`.
4. Block the gearbox gently by hand. The motor must stop within a fraction of a second.
5. Switch `motion.home_on_boot` back on.

## 5. Enter what was measured

| Measured ([hardware-todo.md](hardware-todo.md)) | Setting |
| --- | --- |
| 3.1 Microphone type and level | `audio.mic`, its pins, `audio.mic_gain_db`, `audio.highpass_hz` |
| 3.2 Speaker path | `audio.speaker`, its pins, `audio.volume_min_pct`, `audio.volume_max_pct` |
| 3.3 Motor currents | `motion.window_max_ms`, `motion.window_max_undocked_ms` |
| 3.6 Encoder edges per revolution | `motion.steps_per_rev` |
| 3.7 Sync repeatability | `motion.tolerance` |
| 3.8 Overshoot and usable duty | `motion.duty`, `motion.stop_mode`, `motion.stop_lead`, `motion.settle_ms` |
| 3.9 Encoder pull direction | `motion.encoder_pull` |
| 3.10 Dimming of the eyes | `eyes.pwm_usable`, `eyes.brightness_pct`, `eyes.night_pct` |
| Battery voltage against a meter | `sense.battery_ratio`, `sense.battery_low_v` |
| Light in the room, dark and bright | `sense.light_dark_pct`, `sense.light_bright_pct` |

Until the dock signal is wired, `sense.dock_assumed` decides whether the Furby considers itself
docked, and with it whether it listens for its wake word.

## 6. Calibrate the poses

Home the shaft, jog until the Furby looks right, *Save here*. For five minutes after each step
nothing but an alarm moves the shaft, so there is time to look. Poses without a position are skipped
by the animations, so the table can grow one by one. Changing `motion.steps_per_rev` or
`motion.duty` afterwards shifts the poses; do those first.

## 7. Connect Home Assistant

See [homeassistant/README.md](../homeassistant/README.md).

## 8. Watch the reserves

After a day of use, look at *Lowest free memory* (should stay above 30 KB), *Lowest free stack*
(above 500 B), *Audio dropouts* and *Longest loop* in the diagnostics. The numbers depend on WiFi and
on the chosen microphone and speaker, so no test on a computer can give them.

## When something goes wrong

| Symptom | What happens and what to do |
| --- | --- |
| It keeps restarting | Four starts in a row that do not survive their first minute lead to **safe mode**: only the network, the update service and a small page to reset the stored settings. Fix, then restart |
| An update does not reach the network | The bootloader rolls back to the previous image at the next reset |
| The motor refuses to move | *Status* names the fault. A stall or a lost position is cleared by *Home*; an exhausted running budget recovers by itself |
| The page is unreachable | The serial console reports the address and every problem at 115200 baud |
