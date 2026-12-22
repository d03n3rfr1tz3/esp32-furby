"""Fails when the firmware outgrows its budget.

The limits leave room for the heap the audio stream and WiFi need at run time; they are a tripwire
for accidental growth, not the size of the partition.
"""

import re
import sys

MAX_FLASH = 1_700_000
MAX_STATIC_RAM = 90_000


def main() -> int:
    """Read `pio run` output from stdin, echo it and check the totals."""
    used = {}
    for line in sys.stdin:
        print(line, end="")
        if match := re.match(r"(RAM|Flash):.*\(used (\d+) bytes", line):
            used[match[1]] = int(match[2])
    if used.keys() != {"RAM", "Flash"}:
        print("no size summary found, did the build fail?", file=sys.stderr)
        return 1
    over = [
        f"{name}: {used[name]} bytes, budget {limit}"
        for name, limit in (("Flash", MAX_FLASH), ("RAM", MAX_STATIC_RAM))
        if used[name] > limit
    ]
    print("\n".join(over) or "size within budget", file=sys.stderr if over else sys.stdout)
    return 1 if over else 0


if __name__ == "__main__":
    sys.exit(main())
