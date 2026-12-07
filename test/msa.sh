#!/bin/sh
# Microsoft account sign-in (src/msa.c) against fake servers, on Linux.
#     test/msa.sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
gcc -O1 -g -Wall -Wextra -fsanitize=address,undefined -I"$HERE/host" \
    -o "$OUT/msatest" "$HERE/msatest.c" "$HERE/../src/msa.c" "$HERE/../src/json.c"
TMPDIR=$OUT "$OUT/msatest"
