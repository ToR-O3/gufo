#!/bin/bash
# Source-only comparison with the original four-output implementation.
set -euo pipefail
cd "$(dirname "$0")/.."
ulimit -c 0
mkdir -p build
exec 9>build/cpu.lock
flock 9
# Verbatim reference from eb8ce1ed, retained without a dependency on that branch.
sed 's/namespace nemosand::projection/namespace full_reference::projection/g' \
  tests/reference/projection_math.hpp > build/full_reference.hpp
nice -n 15 g++ -std=c++20 -O2 -ffp-contract=off -Wall -Wextra -Werror -I. -Ibuild \
  tests/gate_compare.cpp -o build/gate_compare
nice -n 15 build/gate_compare
