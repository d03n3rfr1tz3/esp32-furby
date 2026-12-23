# esp32-furby

Furby (1998) refurbished with an ESP32 running custom firmware (PlatformIO / Arduino-ESP32),
speaking to Home Assistant as a Wyoming voice satellite.

The original mainboard is replaced by an ESP32 that drives the original motor, gearbox, sensors
and switches. The goal is a subset of the original Furby's animatronic behaviour combined with a
Home Assistant voice assistant, plus reactive phrases on prepared smart-home events in three
personality modes (normal, cute, evil).

## Status

The [feature overview](docs/FSD.md#91-overview-and-status) shows what is implemented and what
still needs its acceptance test on the device. Several hardware decisions wait for bench
measurements; everything they affect is a setting, not code.

## Building

The firmware is a PlatformIO project. `platformio.ini` pins the `pioarduino` platform fork,
which is what provides the Arduino-ESP32 3.x core.

```sh
cp firmware/config.example.h firmware/config.h   # then fill it in
pio run --project-dir firmware                   # build
pio run --project-dir firmware --target upload   # flash over USB
pio test --project-dir firmware -e native        # run the unit tests on the host
scripts/lint.sh                                  # formatting and static analysis
```

`scripts/requirements.txt` lists the tools with their pinned versions.

`firmware/config.h` holds every credential and is git-ignored. It never gets committed.

None of the tests needs an ESP32; CI runs them on every push alongside the build. The whole
behaviour also runs as a simulator on Linux, including the web page.
[firmware/test/README.md](firmware/test/README.md) explains the layout and the design
convention that keeps logic testable off the device.

## Documentation

- **[docs/hardware.md](docs/hardware.md)** — the pin map, the installed parts and the
  measurements taken on the real device. Anything the FSD marks "to be measured" is answered
  here. The circuit it derives from is [docs/SmartFurby.fzz](docs/SmartFurby.fzz), a Fritzing
  design.
- **[docs/commissioning.md](docs/commissioning.md)** — from the first flash to a calibrated
  Furby, and what to do when something goes wrong.
- **[homeassistant/README.md](homeassistant/README.md)** — the phrase catalogue, scripts and
  blueprint for Home Assistant.
- **[docs/hardware-todo.md](docs/hardware-todo.md)** — what still has to be done to the physical
  device: circuit rework, things to look at with the case open, and the bench measurements the
  open decisions wait on.
- **[docs/FSD.md](docs/FSD.md)** — the Functional Specification Document. It holds every planned
  feature, the open hardware and architecture decisions, the phrase catalogue, and the knowledge
  salvaged from the earlier Arduino sketch. Development proceeds one feature at a time from this
  document.
