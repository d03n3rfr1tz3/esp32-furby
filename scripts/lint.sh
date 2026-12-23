#!/usr/bin/env bash
# Checks formatting and runs the static analysers — the same command locally and in CI.
#
#   pip install -r scripts/requirements.txt
#   scripts/lint.sh          report problems
#   scripts/lint.sh --fix    apply formatting fixes first
set -euo pipefail
cd "$(dirname "$0")/.."

mapfile -t cpp < <(git ls-files --cached --others --exclude-standard \
  'firmware/*.h' 'firmware/*.cpp' | grep -v '^firmware/config.h$')
mapfile -t units < <(printf '%s\n' "${cpp[@]}" | grep '^firmware/\(lib\|simulator\)/.*\.cpp$')

if [[ "${1:-}" == "--fix" ]]; then
  clang-format -i "${cpp[@]}"
  ruff format .
  ruff check --fix .
fi

echo "== clang-format"
clang-format --dry-run --Werror "${cpp[@]}"

echo "== ruff"
ruff format --check .
ruff check .

echo "== yamllint"
yamllint --strict $(git ls-files --cached --others --exclude-standard '*.yaml' '*.yml')

echo "== clang-tidy"
# The analyser needs the third-party headers PlatformIO fetches.
json=firmware/.pio/libdeps/native/ArduinoJson/src
[[ -d $json ]] || pio pkg install --project-dir firmware -e native > /dev/null
includes=(-isystem "$json" -Ifirmware/include)
for dir in firmware/lib/*/src; do includes+=("-I$dir"); done
tidy() {
  # Its summary of suppressed third-party warnings is noise; findings go to stdout.
  clang-tidy --quiet "$1" -- -std=gnu++20 "${@:2}" 2> /dev/null
}
export -f tidy
printf '%s\n' "${units[@]}" |
  xargs -P "$(nproc)" -I{} bash -c 'tidy "$@"' _ {} "${includes[@]}"
echo "all clean"
