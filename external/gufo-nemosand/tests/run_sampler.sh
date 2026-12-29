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
if ! command -v cargo >/dev/null; then
  export PATH="$HOME/.rustup/toolchains/1.92.0-x86_64-unknown-linux-gnu/bin:$PATH"
fi
RUSTC="${RUSTC:-rustc}"
export RUSTC
"$RUSTC" --version
sm="$I/src/runtime/sampling"
json="$I/src/formats/json"
constraint="$I/src/runtime/constraint"
icu=(-licuuc)
if [[ -d build/icu/usr/include/unicode ]]; then
  icu=(-Ibuild/icu/usr/include -l:libicuuc.so.74)
fi
nice -n 15 cargo build --locked --manifest-path "$I/Cargo.toml" --target-dir "$work" \
  -p gufo-logit-sampler -p gufo-json -p gufo-json-schema
echo 'extern crate gufo_logit_sampler; extern crate gufo_json; extern crate gufo_json_schema;' | \
  nice -n 15 "$RUSTC" --edition=2024 --crate-name local_cpu --crate-type=staticlib \
  --extern gufo_logit_sampler="$work/debug/libgufo_logit_sampler.rlib" --extern gufo_json="$work/debug/libgufo_json.rlib" \
  --extern gufo_json_schema="$work/debug/libgufo_json_schema.rlib" \
  -L dependency="$work/debug/deps" -o "$work/liblocal_cpu.a" -
nice -n 15 g++ -O0 -std=c++23 -Wall -Wextra -Wno-missing-field-initializers -I. -I"$I" -I"$I/include" \
    -I"$sm/logit_sampler/include" -I"$json/include" "$sm/sampling.cpp" "$json/cpp/json.cpp" \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -I"$constraint/json_schema/include" \
    "$constraint"/{json_constraint,json_constraint_forced,json_constraint_state,json_constraint_reasoning,json_schema_lexeme,json_schema_regex,json_tool_syntax,json_tool_tags}.cpp \
    tests/sampler_test.cpp "$work/liblocal_cpu.a" "${icu[@]}" -ldl -pthread -o "$work/test"
nice -n 15 "$work/test"
