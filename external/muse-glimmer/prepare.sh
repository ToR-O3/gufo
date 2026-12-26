#!/usr/bin/env bash
# Prepare the pinned Glimmer extension without editing the upstream checkout.
set -euo pipefail
if [[ $# != 2 ]]; then
  echo "usage: $0 UPSTREAM_CHECKOUT NEW_OUTPUT_DIRECTORY" >&2
  exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
revision=d13081140a96c32a291b989871da3e7aee9a6361
git -C "$1" cat-file -e "$revision^{commit}"
mkdir -- "$2"
git -C "$1" archive "$revision" | tar -x -C "$2"
for change in "$here"/*.patch; do
  patch -d "$2" -p1 --batch --forward --fuzz=0 <"$change"
done
