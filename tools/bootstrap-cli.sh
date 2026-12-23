#!/bin/sh
# UTF-8。Linux x86-64 GNU 公開 CLI 候選版。
set -eu
parent=
if [ "$#" = 3 ] && [ "$1" = --from ] && [ -n "$2" ]; then
    parent=$(CDPATH= cd -- "$2" && pwd)
    shift 2
elif [ "$#" != 1 ] || [ "$1" = --from ]; then
    echo '用法：sh tools/bootstrap-cli.sh [--from 上代目錄] 新目錄' >&2
    exit 2
fi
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
if [ -n "$parent" ]; then
    sh "$root/tools/bootstrap-stage0.sh" --from "$parent" "$out/stage0"
    first=$parent/compiler
else
    sh "$root/tools/bootstrap-stage0.sh" "$out/stage0"
    first=$out/stage0/voiles
fi
source=$root/bootstrap/cli/main.voil
mkdir -- "$out/rebuilt"
"$first" emit-c "$source" > "$out/cli.c"
"$out/stage0/lexer" "$source" --compact > "$out/rebuilt/cli.tokens"
"$out/stage0/compiler" emit-c "$source" --tokens "$out/rebuilt/cli.tokens" > "$out/rebuilt/cli.c"
cmp "$out/cli.c" "$out/rebuilt/cli.c"
for generation in "$out" "$out/rebuilt"; do
    (cd "$generation" && cc -std=c11 -O2 -Wall -Wextra -Werror -I"$out/stage0" cli.c "$root/bootstrap/cli/platform.c" -o voiles)
done
cmp "$out/voiles" "$out/rebuilt/voiles"
mv -- "$out/rebuilt/voiles" "$out/voiles"
rm -- "$out/cli.c" "$out/rebuilt/cli.c" "$out/rebuilt/cli.tokens"
if [ -z "$parent" ]; then rm -- "$out/stage0/voiles"; fi
rmdir "$out/rebuilt"
for file in "$out/stage0/"*; do mv -- "$file" "$out/"; done
rmdir "$out/stage0"
