#!/bin/sh
# UTF-8。Linux x86-64 GNU 公開 CLI 候選版。
set -eu
if [ "$#" != 1 ]; then echo '用法：sh tools/bootstrap-cli.sh 新目錄' >&2; exit 2; fi
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
out=$1
mkdir -p -- "$(dirname -- "$out")"
mkdir -- "$out"
out=$(CDPATH= cd -- "$out" && pwd)
cleanup() {
    status=$?
    if [ "$status" != 0 ]; then rm -rf -- "$out"; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
sh "$root/tools/bootstrap-stage0.sh" "$out/stage0"
"$out/stage0/compiler" emit-c "$root/bootstrap/cli/main.voil" > "$out/cli.c"
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$out/stage0" "$out/cli.c" "$root/bootstrap/cli/platform.c" -o "$out/voiles"
rm -- "$out/cli.c" "$out/stage0/voiles"
for file in "$out/stage0/"*; do mv -- "$file" "$out/"; done
rmdir "$out/stage0"
