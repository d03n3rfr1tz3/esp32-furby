"""Boots the built firmware in Espressif's QEMU and fails if it does not get through setup().

    python scripts/boot_test.py path/to/qemu-system-xtensa

The host tests run the same behaviour on a machine with plenty of memory and no drivers. This one
finds what only shows on the chip: running out of heap, a driver refusing its configuration, a
crash before the first line of output. QEMU has no radio, so the test ends where WiFi begins.
"""

import pathlib
import re
import subprocess
import sys
import tempfile

IMAGE = pathlib.Path(__file__).parent.parent / "firmware/.pio/build/furby/firmware.factory.bin"
FLASH_SIZE = 4 << 20
TIMEOUT_S = 60
READY = re.compile(r"(\d+) bytes of heap left before the network starts")
MIN_HEAP = 120_000  # WiFi, its buffers, the web server and MQTT still have to fit in
FATAL = re.compile(r"abort\(\) was called|assert failed|Guru Meditation|Backtrace")
# An error report of ours, or of the Arduino core.
PROBLEM = re.compile(r"\] E \w+:|\]\[E\]\[")


def boot(qemu: str, flash: str) -> tuple[list[str], str]:
    """Run until the network would start; return the output and what went wrong."""
    command = [qemu, "-nographic", "-machine", "esp32", "-m", "4M"]
    command += ["-drive", f"file={flash},if=mtd,format=raw"]
    command += ["-global", "driver=timer.esp32.timg,property=wdt_disable,value=true"]
    output = []
    with subprocess.Popen(
        ["timeout", str(TIMEOUT_S), *command],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        errors="replace",
    ) as process:
        try:
            for line in process.stdout:
                output.append(line.rstrip())
                if FATAL.search(line) or PROBLEM.search(line):
                    return output, line.strip()
                if match := READY.search(line):
                    heap = int(match[1])
                    return output, "" if heap >= MIN_HEAP else f"only {heap} bytes of heap left"
        finally:
            process.terminate()
    return output, "setup() did not finish"


def main() -> int:
    """Boot a copy of the image, because the firmware writes to its flash."""
    with tempfile.TemporaryDirectory() as directory:
        flash = pathlib.Path(directory) / "flash.bin"
        flash.write_bytes(IMAGE.read_bytes().ljust(FLASH_SIZE, b"\xff"))
        output, problem = boot(sys.argv[1], str(flash))
    print("\n".join(output))
    print(f"FAILED: {problem}" if problem else "booted")
    return 1 if problem else 0


if __name__ == "__main__":
    sys.exit(main())
