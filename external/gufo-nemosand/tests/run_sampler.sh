#!/bin/bash
# Isolated CPU unit, compiling only the sampler and JSON dependencies.
set -euo pipefail
cd "$(dirname "$0")/.."
ulimit -c 0
I="$(cd ../.. && pwd)"
work="$PWD/build/sampler"
mkdir -p "$work"
exec 9>build/cpu.lock
flock 9
RUSTC="${RUSTC:-rustc}"
if [[ "$RUSTC" == rustc ]] && ! command -v rustc >/dev/null; then
  RUSTC="$HOME/.rustup/toolchains/1.92.0-x86_64-unknown-linux-gnu/bin/rustc"
fi
"$RUSTC" --version
rust=(nice -n 15 "$RUSTC" --edition=2024 -Ccodegen-units=1 --crate-type=rlib --out-dir "$work")
ffi="$I/src/platform/ffi"
sm="$I/src/runtime/sampling"
json="$I/src/formats/json"
constraint="$I/src/runtime/constraint"
icu=(-licuuc)
if [[ -d build/icu/usr/include/unicode ]]; then
  icu=(-Ibuild/icu/usr/include -l:libicuuc.so.74)
fi
"${rust[@]}" --crate-name gufo_ffi "$ffi/src/lib.rs"
"${rust[@]}" --crate-name gufo_json "$json/src/lib.rs" --extern gufo_ffi="$work/libgufo_ffi.rlib"
"${rust[@]}" --crate-name gufo_logit_sampler "$sm/logit_sampler/src/lib.rs" --extern gufo_ffi="$work/libgufo_ffi.rlib"
"${rust[@]}" --crate-name gufo_json_schema "$constraint/json_schema/src/lib.rs" --extern gufo_ffi="$work/libgufo_ffi.rlib"
echo 'extern crate gufo_logit_sampler; extern crate gufo_json; extern crate gufo_json_schema;' | \
  nice -n 15 "$RUSTC" --edition=2024 --crate-name local_cpu --crate-type=staticlib \
  --extern gufo_logit_sampler="$work/libgufo_logit_sampler.rlib" --extern gufo_json="$work/libgufo_json.rlib" \
  --extern gufo_json_schema="$work/libgufo_json_schema.rlib" \
  -L dependency="$work" -o "$work/liblocal_cpu.a" -
nice -n 15 g++ -O0 -std=c++23 -Wall -Wextra -Wno-missing-field-initializers -I. -I"$I" -I"$I/include" \
    -I"$sm/logit_sampler/include" -I"$json/include" "$sm/sampling.cpp" "$json/cpp/json.cpp" \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -I"$constraint/json_schema/include" \
    "$constraint"/{json_constraint,json_constraint_state,json_constraint_reasoning,json_schema_lexeme,json_schema_regex,json_tool_syntax,json_tool_tags}.cpp \
    tests/sampler_test.cpp "$work/liblocal_cpu.a" "${icu[@]}" -ldl -pthread -o "$work/test"
nice -n 15 "$work/test"
