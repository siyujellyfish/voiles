#!/bin/sh
# UTF-8。輸出路徑必須是新目錄；固定名稱的 C 翻譯單元供兩代比較。
set -eu
if [ "$#" != 1 ]; then
    echo "用法：sh tools/bootstrap-stage0.sh 新目錄" >&2
    exit 2
fi
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
out=$1
mkdir -p -- "$(dirname -- "$out")"
mkdir -- "$out"
out=$(CDPATH= cd -- "$out" && pwd)
work=$(mktemp -d "$out/.build-XXXXXX") || { rmdir "$out"; exit 1; }
cleanup() {
    status=$?
    rm -rf -- "$work"
    if [ "$status" != 0 ]; then rmdir -- "$out" || :; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
src=$root/bootstrap/stage0
cc -std=c11 -O2 -Wall -Wextra -Werror "$src/seed.c" -o "$work/seed"
previous=$work/seed
for generation in 1 2; do
    dir=$work/$generation
    mkdir "$dir"
    "$previous" emit-c "$src/parser.voil" > "$dir/parser.c"
    cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" "$dir/parser.c" "$src/stage.c" -o "$dir/voiles"
    previous=$dir/voiles
done
cmp "$work/1/parser.c" "$work/2/parser.c"
cmp "$work/1/voiles" "$work/2/voiles"
"$previous" emit-c "$root/bootstrap/compiler.voil" > "$work/compiler.c"
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" "$work/compiler.c" "$src/compiler_host.c" -o "$work/compiler"
"$work/compiler" emit-rust "$root/bootstrap/compiler.voil" > "$work/from-compiler.rs"
"$previous" emit-rust "$root/bootstrap/compiler.voil" > "$work/from-seed.rs"
cmp "$work/from-compiler.rs" "$work/from-seed.rs"
mv "$work/compiler" "$out/compiler"
mv "$work/2/voiles" "$out/voiles" || { rm -f -- "$out/compiler"; exit 1; }
