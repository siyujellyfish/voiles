#!/bin/sh
# 所有程式及文字素材均使用 UTF-8。
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
sh "$root/tools/bootstrap-stage0.sh" "$work/seed"
src=$root/bootstrap/stage0
"$work/seed/compiler" emit-rust "$root/bootstrap/compiler.voil" > "$work/current.rs"
cmp "$root/bootstrap/compiler_seed.inc" "$work/current.rs"
cat > "$work/app.voil" <<'SOURCE'
fn main()->int{
    if (answer() != 0) {return 40 + answer()} else {return 1}
}
fn answer()->int{return 2}
SOURCE
"$work/seed/voiles" emit-c "$work/app.voil" > "$work/app.c"
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" "$work/app.c" -o "$work/app"
status=0
"$work/app" || status=$?
test "$status" -eq 42
for stage in voiles compiler; do
    "$work/seed/$stage" emit-rust "$work/app.voil" > "$work/$stage.rs"
    for invalid in 'fn main()->int{return missing()}' 'fn main()->int{return 9223372036854775808}' 'fn main()->int{return 0} fn main()->int{return 1}' 'fn main()->int{return host.at_end()}' 'import host fn main()->int{return host.expect()}' ; do
        printf '%s\n' "$invalid" > "$work/bad.voil"
        if "$work/seed/$stage" emit-rust "$work/bad.voil" > "$work/bad.rs" 2>"$work/err"; then exit 1; fi
        test ! -s "$work/bad.rs"
        test -s "$work/err"
    done
done
cmp "$work/voiles.rs" "$work/compiler.rs"
# 相同輸入檔名修改來源後，兩條生成路徑均應隨之改變。
sed 's/return 2}/return 3}/' "$work/app.voil" > "$work/changed.voil"
"$work/seed/voiles" emit-c "$work/changed.voil" > "$work/app.c"
cc -std=c11 -O2 -I"$src" "$work/app.c" -o "$work/app"
status=0
"$work/app" || status=$?
test "$status" -eq 43
"$work/seed/compiler" emit-rust "$work/changed.voil" > "$work/changed.rs"
if cmp -s "$work/changed.rs" "$work/compiler.rs"; then exit 1; fi
