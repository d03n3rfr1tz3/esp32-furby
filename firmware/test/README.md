# Tests

Run the host suite with:

```sh
pio test --project-dir firmware -e native
```

It needs no ESP32 attached, and CI runs it on every push. The framework is Unity, which
PlatformIO supplies. `-e native_sanitize` runs the same suite under the address and
undefined-behaviour sanitizers, `-f test_motion` a single one.

## Layout

One directory per suite, each named `test_*`, each with its own `main()`. PlatformIO builds
and runs them separately, so a crash in one suite does not hide the others. `support/` holds the
fakes they share, among them a gearbox with inertia, contact bounce and a hand that can block it.

| Beyond the unit tests | Command | What it covers |
| --- | --- | --- |
| Benchmarks, `test_bench` | `pio test --project-dir firmware -e bench -vv` | Code that runs continuously, against loose limits |
| Simulator | `pio run --project-dir firmware -e simulator`, then `pytest` | The whole firmware minus `src/` as a Linux program with a simulated gearbox, driven by the official Wyoming client. Built with the thread sanitizer |
| Boot test | `python scripts/boot_test.py <qemu-system-xtensa>` after a build | The real image in [Espressif's QEMU](https://github.com/espressif/qemu/releases) up to where WiFi starts: drivers accept their configuration and enough heap is left |
| Web page | `python firmware/simulator/serve.py` | The device's page on `http://localhost:8080`, backed by the simulator, for trying out by hand |
| Home Assistant package | See [homeassistant/README.md](../../homeassistant/README.md#tests) | Scripts and catalogue in a real Home Assistant core |

Host benchmarks catch a change that makes something many times slower. How long things take on the
ESP32 is in the device's diagnostics: audio time per block, loop time, free heap and stack.

## The convention that keeps tests possible

**Hardware-independent logic goes into `lib/<module>/` and does not include `Arduino.h`.**
A native test links such a module directly. `src/` holds only the thin layer that actually
touches a pin, a peripheral or the network — the part a host cannot run.

Concretely, for the modules of FSD §6.3: the IR codec is arithmetic, the pose table is a
lookup, debouncing and the light-sensor thresholds are state machines over timestamped
samples, and the quiet-hours schedule is a function of the clock. All of that belongs in
`lib/` and is testable here. Reading the pin does not.

Where a module must talk to hardware, the test seam is an injected interface — the module
takes something it can call, and the test passes a fake.

## Reading a red run

A failing assertion shows up as `[FAILED]` with the file, line and message, and the suite is
then reported `ERRORED` rather than `FAILED`, usually alongside a `SIGHUP` line. That is how
PlatformIO's native runner reports a test binary that exits non-zero; it is not a crash. The
`[FAILED]` line above it is the real finding.

## On-device tests

Some things only prove themselves on the real Furby: encoder counts, homing repeatability,
stall detection. Those are the acceptance criteria in the FSD and are checked by hand on the
bench, not here. If they ever become automated, they get their own environment — the `native`
suite stays host-only.
