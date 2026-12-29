#!/bin/bash
# Project-local unit tests only. No server, accelerator, models, network or containers.
set -euo pipefail
cd "$(dirname "$0")/.."
export PYTHONDONTWRITEBYTECODE=1
ulimit -c 0
mkdir -p build
I="$(cd ../.. && pwd)"
exec 9> build/cpu.lock
flock 9
nice -n 15 python3 tests/assets_test.py
nice -n 15 python3 tests/effort_test.py
nice -n 15 python3 tests/hc_test.py
cxx=(nice -n 15 g++ -std=c++20 -O0 -Wall -Wextra -Werror -I. -Ibuild/base -I"$I/include" -I"$I")
for name in temperature rows batch projection; do
  "${cxx[@]}" tests/"${name}"_test.cpp -o build/"${name}"_test
  nice -n 15 build/"${name}"_test
done
icu=(-licuuc)
if [[ -d build/icu/usr/include/unicode ]]; then
  icu=(-Ibuild/icu/usr/include -l:libicuuc.so.74)
fi
"${cxx[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections tests/vocab_test.cpp nemosand/vocab{,_gguf}.cpp \
  build/base/text/nemochonk_unicode{,_tables}.cpp "${icu[@]}" -o build/vocab_test
nice -n 15 build/vocab_test
"${cxx[@]}" -O2 -ffp-contract=off tests/k2v_test.cpp -o build/k2v_test
nice -n 15 build/k2v_test
"${cxx[@]}" -fsyntax-only nemosand/assets.cpp
printf '%s\n' '#include "nemosand/temperature_sampler.hpp"' | \
  "${cxx[@]}" -x c++ -fsyntax-only -
printf 'PASS CPU unit tests and host header checks\n'
