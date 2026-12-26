#!/bin/sh
# 所有程式及文字素材均使用 UTF-8。
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
# 只交付建置所需原始碼，將受比對的舊種子留在測試端。
mkdir -p "$work/source/tools" "$work/source/bootstrap" "$work/bin"
mkdir -p "$work/source/src/struct_stage"
cp "$root/src/grapheme_data.rs" "$root/src/Unicode-License.txt" "$work/source/src/"
cp "$root/src/struct_stage/native_os.c" "$root/src/struct_stage/native_collection.c" "$root/src/struct_stage/native_scalar.c" "$root/src/struct_stage/native_decimal.c" "$root/src/struct_stage/native_text.c" "$work/source/src/struct_stage/"
cp "$root/VERSION" "$work/source/"
cp -R "$root/bootstrap/lexer" "$root/bootstrap/stage0" "$work/source/bootstrap/"
cp "$root/bootstrap/compiler.voil" "$root/bootstrap/digits.voil" "$work/source/bootstrap/"
cp "$root/tools/bootstrap-stage0.sh" "$work/source/tools/"
# 乾淨引導不能從測試用的完整 C 對照取得任何功能。
rm "$work/source/bootstrap/stage0/seed.c"
for tool in cc as ld sh cmp mktemp mkdir mv dirname rm rmdir cp; do
    ln -s "$(command -v "$tool")" "$work/bin/$tool"
done
env -i PATH="$work/bin" sh "$work/source/tools/bootstrap-stage0.sh" "$work/seed"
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
    for invalid in 'fn main()->int{return missing()}' 'fn if()->int{return 0} fn main()->int{return 0}' 'fn main()->int{return 9223372036854775808}' 'fn main()->int{return 0} fn main()->int{return 1}' 'fn main()->int{return host.at_end()}' 'import host fn main()->int{return host.expect()}' ; do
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

# 宿主副作用需由左至右執行；checked_add 發生溢位後的呼叫不得發生。
cat > "$work/ordered.voil" <<'SOURCE'
import host
fn main()->int{
    if(host.at("ready") != 0){
        return host.emit("A") + host.emit("B") + host.emit("C")
    }else{return 0}
}
SOURCE
"$work/seed/voiles" emit-c "$work/ordered.voil" > "$work/ordered.c"
cat > "$work/host.c" <<'SOURCE'
#include "seed_runtime.h"
#include <string.h>
extern int64_t voiles_seed_entry(SeedMachine *);
static int64_t host(void *ctx,const char *op,const char *arg) {
    if(!strcmp(op,"at")) return 1;
    if(strcmp(op,"emit")) exit(99);
    fputs(arg, stdout);
    return ctx && !strcmp(arg,"A") ? INT64_MAX : 1;
}
int main(int argc,char **argv) {
    SeedMachine s={.context=argc>1 ? argv[1] : NULL,.host=host};
    return (int)voiles_seed_entry(&s);
}
SOURCE
cc -std=c11 -O2 -I"$src" "$work/ordered.c" "$work/host.c" -o "$work/ordered"
status=0
"$work/ordered" > "$work/actual" || status=$?
test "$status" -eq 3
test "$(cat "$work/actual")" = ABC
status=0
"$work/ordered" overflow > "$work/actual" 2>"$work/err" || status=$?
test "$status" -eq 1
test "$(cat "$work/actual")" = AB
test -s "$work/err"

for mode in build pack; do
    exe="$work/$mode 結果"
    "$work/seed/voiles" "$mode" "$work/changed.voil" -o "$exe"
    status=0
    "$exe" || status=$?
    test "$status" -eq 43
    if "$work/seed/voiles" "$mode" "$work/app.voil" -o "$exe" 2>"$work/err"; then exit 1; fi
    status=0
    "$exe" || status=$?
    test "$status" -eq 43
    if "$work/seed/voiles" "$mode" "$work/bad.voil" -o "$work/invalid" 2>"$work/err"; then exit 1; fi
    test ! -e "$work/invalid"
done

example="$root/examples/入門/基本加法.voil"
"$work/seed/voiles" emit-rust "$example" > "$work/small.rs"
"$work/seed/compiler" emit-rust "$example" > "$work/full.rs"
cmp "$work/small.rs" "$work/full.rs"
env -i PATH="$work/bin" "$work/seed/voiles" pack "$example" -o "$work/intro"
status=0
"$work/intro" || status=$?
test "$status" -eq 5

# 加減同級左結合，涵蓋初始化、比較兩側及返回式。
cat > "$work/sub.voil" <<'SOURCE'
fn main()->int{
    const n:int = 10 - 4 - 2
    if(n - 1 == 4 - 1){return 50 - n + 1}else{return 0}
}
SOURCE
"$work/seed/compiler" emit-rust "$work/sub.voil" > "$work/compiler.rs"
"$work/seed/voiles" emit-rust "$work/sub.voil" > "$work/small.rs"
cmp "$work/compiler.rs" "$work/small.rs"
"$work/seed/voiles" build "$work/sub.voil" -o "$work/sub"
status=0
"$work/sub" || status=$?
test "$status" -eq 47
printf '%s\n' 'fn main()->int{return 0 - 9223372036854775807 - 1 - 1}' > "$work/sub.voil"
"$work/seed/voiles" build "$work/sub.voil" -o "$work/underflow"
status=0
"$work/underflow" 2>"$work/err" || status=$?
test "$status" -eq 1
grep -q '整數溢位' "$work/err"

for op in '<' '<=' '>' '>='; do
    case "$op" in
        '<') expected=1 ;;
        '<=') expected=3 ;;
        '>') expected=4 ;;
        '>=') expected=6 ;;
    esac
    cat > "$work/order.voil" <<SOURCE
fn main()->int{return smaller() + equal() + greater()}
fn smaller()->int{if(0 - 1 $op 0){return 1}else{return 0}}
fn equal()->int{if(0 $op 0){return 2}else{return 0}}
fn greater()->int{if(1 $op 0){return 4}else{return 0}}
SOURCE
    "$work/seed/compiler" emit-rust "$work/order.voil" > "$work/compiler.rs"
    "$work/seed/voiles" emit-rust "$work/order.voil" > "$work/small.rs"
    cmp "$work/compiler.rs" "$work/small.rs"
    "$work/seed/voiles" build "$work/order.voil" -o "$work/order"
    status=0
    "$work/order" || status=$?
    test "$status" -eq "$expected"
    rm "$work/order"
done

printf '%s\n' 'fn main()->int{if(not false and true or false){return 7}else{return 3}}' > "$work/bool.voil"
"$work/seed/compiler" emit-rust "$work/bool.voil" > "$work/bool.rs"
grep -Fq 'if !(false) && true || false {' "$work/bool.rs"
printf '%s\n' 'fn main()->int{if(trueValue){return 7}else{return 3}}' > "$work/bool.voil"
if "$work/seed/compiler" emit-rust "$work/bool.voil" > "$work/bool.rs" 2>"$work/err"; then exit 1; fi
test ! -s "$work/bool.rs"

cat > "$work/bool.voil" <<'SOURCE'
fn main()->int{
    const initial:bool = true
    var flag:bool = false
    flag = initial
    if(flag){const branch:bool = flag return 7}else{const branch:bool = false return 3}
}
SOURCE
"$work/seed/compiler" emit-rust "$work/bool.voil" > "$work/bool.rs"
grep -Fq 'let mut v_flag = false;' "$work/bool.rs"
grep -Fq 'v_flag = v_initial;' "$work/bool.rs"
for body in 'const b:bool=true b=false return 1' 'var b:bool=b return 1' 'var b:bool=true const b:int=2 return b' 'var b:int=2 const b:bool=true return 0' 'var b:bool=true return b' 'var b:int=2 var x:bool=b return 0' 'if(true){var b:bool=true return 0}else{if(b){return 1}else{return 2}}'; do
    printf 'fn main()->int{%s}\n' "$body" > "$work/bool.voil"
    if "$work/seed/compiler" emit-rust "$work/bool.voil" > "$work/bool.rs" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/bool.rs"
done

cat > "$work/bool.voil" <<'SOURCE'
fn main()->int{var flag:bool=true if(flag and predicate()){return 7}else{return 3}}
fn predicate()->bool{return not false and count() > 1}
fn count()->int{return 2}
SOURCE
"$work/seed/compiler" emit-rust "$work/bool.voil" > "$work/generated.rs"
if command -v rustc >/dev/null; then
    cat > "$work/runner.rs" <<'RUST'
struct Machine;
#[derive(Debug)] enum Fault { Overflow }
type R=Result<i64,Fault>;
impl Machine {fn enter(&mut self,_:usize)->Result<(),Fault>{Ok(())}}
include!("generated.rs");
fn main(){assert_eq!(v_main(&mut Machine,0).unwrap(),7);}
RUST
    rustc "$work/runner.rs" -o "$work/runner"
    "$work/runner"
fi
for program in 'fn main()->bool{return true}' 'fn main()->int{return b()} fn b()->bool{return true}' 'fn main()->int{if(n()){return 0}else{return 1}} fn n()->int{return 1}' 'fn main()->int{if(missing()){return 0}else{return 1}}'; do
    printf '%s\n' "$program" > "$work/bool.voil"
    if "$work/seed/compiler" emit-rust "$work/bool.voil" > "$work/bool.rs" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/bool.rs"
done

cat > "$work/native-bool.voil" <<'SOURCE'
fn main()->int{
    var enabled:bool=false
    const selected:bool=true
    enabled=selected
    if(enabled){if(forward()){return 7}else{return 8}}else{return 3}
}
fn forward()->bool{return flag()}
fn flag()->bool{return true}
SOURCE
"$work/seed/compiler" emit-rust "$work/native-bool.voil" > "$work/compiler.rs"
"$work/seed/voiles" emit-rust "$work/native-bool.voil" > "$work/small.rs"
cmp "$work/compiler.rs" "$work/small.rs"
for mode in build pack; do
    for value in true false; do
        sed "s/fn flag()->bool{return true}/fn flag()->bool{return $value}/" "$work/native-bool.voil" > "$work/variant.voil"
        exe="$work/bool-$mode-$value"
        env -i PATH="$work/bin" "$work/seed/voiles" "$mode" "$work/variant.voil" -o "$exe"
        status=0
        "$exe" || status=$?
        if [ "$value" = true ]; then test "$status" -eq 7; else test "$status" -eq 8; fi
    done
done
for program in 'fn main()->int{return b()} fn b()->bool{return true}' 'fn main()->int{if(n()){return 1}else{return 0}} fn n()->int{return 1}' 'fn main()->int{const b:bool=true b=false return 0}' 'fn main()->int{if(true){const b:bool=true return 1}else{if(b){return 2}else{return 3}}}'; do
    printf '%s\n' "$program" > "$work/invalid.voil"
    if "$work/seed/voiles" build "$work/invalid.voil" -o "$work/bad-bool"; then exit 1; fi
    test ! -e "$work/bad-bool"
done

cat > "$work/short.voil" <<'SOURCE'
fn main()->int{var selected:bool=false and recurse() selected=(check() or recurse()) and not selected if((false or selected) and not ((true or recurse()) and false)){return 13}else{return 1}}
fn check()->bool{return (false and recurse() or not not true) or recurse()}
fn recurse()->bool{return recurse()}
SOURCE
"$work/seed/compiler" emit-rust "$work/short.voil" > "$work/compiler.rs"
"$work/seed/voiles" emit-rust "$work/short.voil" > "$work/small.rs"
cmp "$work/compiler.rs" "$work/small.rs"
for mode in build pack; do
    env -i PATH="$work/bin" "$work/seed/voiles" "$mode" "$work/short.voil" -o "$work/short-$mode"
    status=0
    "$work/short-$mode" || status=$?
    test "$status" -eq 13
done

cat > "$work/mixed.voil" <<'SOURCE'
fn main()->int{
    if(2 < 1 or test() and 3 + 2 >= 5 or bomb()){return 19}else{return 1}
}
fn test()->bool{return false and bomb() or not 1 + 2 < 3 and 4 != 5}
fn bomb()->bool{return bomb()}
SOURCE
"$work/seed/compiler" emit-rust "$work/mixed.voil" > "$work/compiler.rs"
"$work/seed/voiles" emit-rust "$work/mixed.voil" > "$work/small.rs"
cmp "$work/compiler.rs" "$work/small.rs"
for mode in build pack; do
    env -i PATH="$work/bin" "$work/seed/voiles" "$mode" "$work/mixed.voil" -o "$work/mixed-$mode"
    status=0
    "$work/mixed-$mode" || status=$?
    test "$status" -eq 19
done

cat > "$work/grouped.voil" <<'SOURCE'
fn main()->int{
    var selected:bool=1 < 2 and (false or true)
    selected=selected and (true or bomb())
    if((true or bomb()) and not selected){return 1}else{return 23}
}
fn bomb()->bool{return bomb()}
SOURCE
"$work/seed/compiler" emit-rust "$work/grouped.voil" > "$work/compiler.rs"
"$work/seed/voiles" emit-rust "$work/grouped.voil" > "$work/small.rs"
cmp "$work/compiler.rs" "$work/small.rs"
for mode in build pack; do
    env -i PATH="$work/bin" "$work/seed/voiles" "$mode" "$work/grouped.voil" -o "$work/grouped-$mode"
    status=0
    "$work/grouped-$mode" || status=$?
    test "$status" -eq 23
done


# run 的分隔符不屬於程式引數，後續空字串、空白及第二個 -- 都要保留。
printf 'fn main()->int{ return argc() }\n' > "$work/run-args.voil"
for driver in voiles compiler; do
    env -i PATH="$work/bin" VOILES_PUBLIC_CLI=1 "$work/seed/$driver" run "$work/run-args.voil" > "$work/actual"
    test "$(cat "$work/actual")" = 0
    env -i PATH="$work/bin" VOILES_PUBLIC_CLI=1 "$work/seed/$driver" run "$work/run-args.voil" -- > "$work/actual"
    test "$(cat "$work/actual")" = 0
done
cat > "$work/run-args.voil" <<'SOURCE'
fn main()->int{
    const a:str = arg(0)
    const b:str = arg(1)
    const c:str = arg(2)
    const d:str = arg(3)
    stdout(a)
    stdout("|")
    stdout(b)
    stdout(c)
    stdout(d)
    return argc()
}
SOURCE
for driver in voiles compiler; do
    env -i PATH="$work/bin" VOILES_PUBLIC_CLI=1 "$work/seed/$driver" run "$work/run-args.voil" -- "" "甲 乙" -- "Ω" > "$work/actual"
    test "$(cat "$work/actual")" = '|甲 乙--Ω4'
done

env -i PATH="$work/bin" PYTHONUTF8=1 "$(command -v python3)" "$root/tools/核對種子原生建置.py" "$work/seed/voiles" "$work/seed/compiler"

# 移走小型解析器後，編譯器仍可直接產生 C、建置及靜態封裝。
mv "$work/seed/voiles" "$work/standalone-parser"
env -i PATH="$work/bin" PYTHONUTF8=1 "$(command -v python3)" "$root/tools/核對初代種子.py" "$work/standalone-parser" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 "$(command -v python3)" "$root/tools/盤點編譯器來源.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
env -i PATH="$work/bin" PYTHONUTF8=1 "$(command -v python3)" "$root/tools/核對編譯器重建.py" "$work/seed"
for mode in build pack; do
    env -i PATH="$work/bin" "$work/seed/compiler" "$mode" "$work/grouped.voil" -o "$work/compiler-$mode"
    status=0
    "$work/compiler-$mode" || status=$?
    test "$status" -eq 23
done

# 詞法器已在掃描時直接分類。保留純量函式呼叫、短路與邊界的獨立回歸。
cat > "$work/predicates.voil" <<'SOURCE'
fn letter(b:int)->bool{
    return b >= 65 and b <= 90 or b >= 97 and b <= 122 or b == 95
}
fn digit(b:int)->bool{
    return b >= 48 and b <= 57
}
fn keyword(key:int)->bool{
    if(key < 307){return key == 206 or key == 294}
    else{return key == 307 or key == 498 or key == 1476}
}
fn main()->int{
    const b:int=57
    if(letter(65) and not letter(64) and digit(b) and not digit(58) and keyword(206) and not keyword(205)){
        return echo(b)
    }else{return 1}
}
fn echo(n:int)->int{return n}
SOURCE
for driver in "$work/standalone-parser" "$work/seed/compiler"; do
    "$driver" emit-rust "$work/predicates.voil" > "$work/$(basename "$driver").rs"
done
cmp "$work/standalone-parser.rs" "$work/compiler.rs"
for mode in build pack; do
    env -i PATH="$work/bin" "$work/seed/compiler" "$mode" "$work/predicates.voil" -o "$work/pred-$mode"
    status=0
    "$work/pred-$mode" || status=$?
    test "$status" -eq 57
done
for program in 'fn main()->int{return f()} fn f(n:int)->int{return n}' 'fn main()->int{return f(1)} fn f()->int{return 2}' 'fn main()->int{const flag:bool=true return f(flag)} fn f(n:int)->int{return n}'; do
    printf '%s\n' "$program" > "$work/bad-args.voil"
    for driver in "$work/standalone-parser" "$work/seed/compiler"; do
        if "$driver" emit-rust "$work/bad-args.voil" > "$work/bad.rs" 2>"$work/err"; then exit 1; fi
        test ! -s "$work/bad.rs"
    done
done

# 交換宣告順序，確認數字核心 ABI 依欄位名稱綁定。
sed -e 's/var value:int = 0/var swap:int = 0/' -e 's/var digit:int = 0/var value:int = 0/' \
    -e 's/var swap:int = 0/var digit:int = 0/' "$root/bootstrap/digits.voil" > "$work/digits.voil"
"$work/seed/compiler" emit-digits-c "$work/digits.voil" > "$work/digits.c"
cat > "$work/probe.c" <<'C'
#include <stdint.h>
int64_t seed_digit_binary(int64_t,int64_t);
int64_t seed_digit_octal(int64_t,int64_t);
int64_t seed_digit_decimal(int64_t,int64_t);
int64_t seed_digit_hexadecimal(int64_t,int64_t);
int main(void) {
    return seed_digit_binary(2,1)!=5 || seed_digit_octal(4,2)!=34 ||
        seed_digit_decimal(4,2)!=42 || seed_digit_hexadecimal(3,15)!=63;
}
C
env -i PATH="$work/bin" cc -std=c11 -Wall -Wextra -Werror -I"$work/seed" "$work/digits.c" "$work/probe.c" -o "$work/digit-probe"
"$work/digit-probe"
for mode in build pack; do
    env -i PATH="$work/bin" "$work/seed/compiler" "$mode" "$root/bootstrap/digits.voil" -o "$work/kernel-$mode"
    status=0
    "$work/kernel-$mode" || status=$?
    test "$status" -eq 42
done

for body in 'return consume(pair.move()) + pair.value' 'return consume(2)' 'return scalar(pair.move())' 'return pair.missing'; do
    printf '%s\n' 'struct Pair{var value:int}' 'fn consume(p:Pair)->int{return p.value}' 'fn scalar(n:int)->int{return n}' \
        "fn main()->int{var pair:Pair=Pair(value=42) $body}" > "$work/invalid-record.voil"
    if "$work/seed/compiler" emit-c "$work/invalid-record.voil" > "$work/bad.c" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/bad.c"
done

# 編譯完整模組。對清單與串流分別核對手算的半開位元組區間。
scanner=$root/bootstrap/lexer/scanner.voil
for driver in "$work/standalone-parser" "$work/seed/compiler"; do
    env -i PATH="$work/bin" "$driver" emit-c "$scanner" > "$driver.scanner.c"
done
cmp "$work/standalone-parser.scanner.c" "$work/seed/compiler.scanner.c"
# 檢查掃描器自己的格式字串。兩代都要消耗完整的字串記號並還原外層記號流。
"$work/seed/lexer" "$scanner" --compact > "$work/scanner.tokens"
sed 's/{kind} {start} {i}/{kind} {start}/' "$scanner" > "$work/short-row.voil"
"$work/seed/lexer" "$work/short-row.voil" --compact > "$work/short-row.tokens"
for driver in "$work/standalone-parser" "$work/seed/compiler"; do
    "$driver" emit-c "$scanner" --tokens "$work/scanner.tokens" > "$work/from-scanner.c"
    cmp "$driver.scanner.c" "$work/from-scanner.c"
    if "$driver" emit-c "$work/short-row.voil" --tokens "$work/short-row.tokens" > "$work/bad.c" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/bad.c"
    grep -q '需要空白分隔' "$work/err"
done
cat > "$work/seed/scan_probe.c" <<'C'
#include "compiler.scanner.c"
int main(int argc,char **argv) {
    (void)argv;
    SeedMachine machine={0};
    SeedInts input={malloc(4096*sizeof(int64_t)),0};
    if(!input.data) return 1;
    int c;
    while((c=getchar())!=EOF) {
        if(input.count>=4096) return 1;
        input.data[input.count++]=c;
    }
    SeedList0 tokens=v_scan(&machine,0,input,argc==1,argc>1);
    if(argc>1 && tokens.count) return 1;
    for(size_t i=0;i<tokens.count;i++) {
        SeedRecord0 t=tokens.data[i];
        printf("%lld %lld %lld\n",(long long)t.f0,(long long)t.f1,(long long)t.f2);
    }
    free(tokens.data);
    return 0;
}
C
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror "$work/seed/scan_probe.c" -o "$work/scan"
printf 'fn x(\n12) -> "a"\r\n中\377"z' > "$work/data"
cat > "$work/rows" <<'ROWS'
1 0 2
2 3 4
5 4 5
3 6 8
5 8 9
6 10 12
4 13 16
7 16 18
5 18 21
8 21 22
8 22 24
9 24 24
ROWS
"$work/scan" < "$work/data" > "$work/actual"
cmp "$work/rows" "$work/actual"
sed '/^7 /d' "$work/rows" > "$work/compact"
"$work/scan" stream < "$work/data" > "$work/actual"
cmp "$work/compact" "$work/actual"
printf '9 0 0\n' > "$work/empty"
"$work/scan" </dev/null > "$work/actual"
cmp "$work/empty" "$work/actual"
for change in 's/lines:bool/lines:int/' 's/return tokens.move()/return tokens/' 's/kind=kind/kind=stream/' 's/first{ b = first/first{ first = b/'; do
    sed "$change" "$scanner" > "$work/invalid.voil"
    if "$work/seed/compiler" emit-c "$work/invalid.voil" > "$work/bad.c" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/bad.c"
    test -s "$work/err"
done

# 由真正的入口載入同層模組，執行時只提供輸入檔。
entry=$root/bootstrap/lexer/main.voil
# 種子是從隔離複本建置。改用另一個來源根目錄，交付的詞法器仍須逐位元組相同。
(cd "$root" && env -i PATH="$work/bin" "$work/seed/compiler" build bootstrap/lexer/main.voil -o "$work/relocated-lexer")
cmp "$work/seed/lexer" "$work/relocated-lexer"
for driver in "$work/standalone-parser" "$work/seed/compiler"; do
    env -i PATH="$work/bin" "$driver" emit-c "$entry" > "$driver.entry.c"
done
cmp "$work/standalone-parser.entry.c" "$work/seed/compiler.entry.c"
for mode in build pack; do
    lexer=$work/lexer-$mode
    env -i PATH="$work/bin" "$work/seed/compiler" "$mode" "$entry" -o "$lexer"
    env -i PATH=/missing "$lexer" "$work/data" > "$work/actual"
    cmp "$work/rows" "$work/actual"
    env -i PATH=/missing "$lexer" "$work/data" --compact > "$work/actual"
    cmp "$work/compact" "$work/actual"
    "$lexer" "$root/bootstrap/compiler.voil" > "$work/full-rows"
    sed '/^7 /d' "$work/full-rows" > "$work/expected-stream"
    "$lexer" "$root/bootstrap/compiler.voil" --compact > "$work/actual"
    cmp "$work/expected-stream" "$work/actual"
    if "$lexer" "$work/missing" > "$work/actual" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/actual"
    test -s "$work/err"
    if "$lexer" > "$work/actual" 2>"$work/err"; then exit 1; fi
done
mkdir "$work/renamed"
sed 's/scanner/other/g;s/\.scan(/.collect(/;s/return 0/return 17/' "$entry" > "$work/renamed/main.voil"
sed 's/fn scan(/fn collect(/;s/kind = 3/kind = 6/' "$scanner" > "$work/renamed/other.voil"
"$work/seed/compiler" build "$work/renamed/main.voil" -o "$work/changed-lexer"
rm "$work/renamed/other.voil"
status=0
"$work/changed-lexer" "$work/data" > "$work/actual" || status=$?
test "$status" = 17
sed 's/^3 /6 /' "$work/rows" > "$work/changed-rows"
cmp "$work/changed-rows" "$work/actual"
cp "$scanner" "$work/renamed/scanner.voil"
for change in 's/import scanner/import missing/' 's/scanner.scan(/scanner.unknown(/' 's/data.move()/data/' 's/,lines,stream/,lines/' 's/token.kind/token.invalid/' 's/scanner.Token/scanner.Unknown/'; do
    sed "$change" "$entry" > "$work/renamed/main.voil"
    if "$work/seed/compiler" emit-c "$work/renamed/main.voil" > "$work/bad.c" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/bad.c"
    test -s "$work/err"
done

# 已交付的重建編譯器須消耗精簡記號。錯誤輸入不得回退到原始掃描。
input=$root/bootstrap/compiler.voil
"$work/seed/lexer" "$input" --compact > "$work/valid.tokens"
for mode in emit-c emit-rust; do
    "$work/seed/compiler" "$mode" "$input" > "$work/direct"
    "$work/seed/compiler" "$mode" "$input" --tokens "$work/valid.tokens" > "$work/derived"
    cmp "$work/direct" "$work/derived"
done
for change in '1d' '1s/^1 /2 /' '2s/^2 /1 /' '1s/ 0 / 1 /' '1s/ 6$/ 5/' '1p' '$d' '$p' '1s/ 6$/ 18446744073709551616/' '1s/ 6$/ 999999/'; do
    sed "$change" "$work/valid.tokens" > "$work/invalid.tokens"
    if "$work/seed/compiler" emit-c "$input" --tokens "$work/invalid.tokens" > "$work/bad.c" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/bad.c"
    test -s "$work/err"
done

# 移除小型解析器的連結依賴後，compiler.voil 的原生控制流程須影響產物。
sed 's/host.native_action("return_end")/host.native_action("unknown")/' "$root/bootstrap/compiler.voil" > "$work/probe-compiler.voil"
"$work/seed/compiler" emit-c "$work/probe-compiler.voil" > "$work/probe-compiler.c"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" "$work/probe-compiler.c" "$src/compiler_host.c" -o "$work/probe-compiler"
if "$work/probe-compiler" emit-c "$work/app.voil" > "$work/bad.c" 2>"$work/err"; then exit 1; fi
test ! -s "$work/bad.c"
grep -q '此階段無法執行該宿主操作' "$work/err"
"$work/probe-compiler" emit-rust "$root/bootstrap/compiler.voil" > "$work/unaffected.rs"
cmp "$work/unaffected.rs" "$root/bootstrap/compiler_seed.inc"

# run、test 要保留完整的 int，build、pack 才取程序退出碼。
mkdir "$work/project" "$work/tmp"
cli=$work/seed/compiler
test "$("$cli" --version)" = "voiles $(cat "$root/VERSION")"
"$cli" "$root/bootstrap/digits.voil"
printf 'fn main()->int{ return 0 - 513 }\n' > "$work/project/main.voil"
env -i PATH=/missing "$cli" check "$work/project/main.voil" > "$work/actual"
test ! -s "$work/actual"
env -i PATH="$work/bin" TMPDIR="$work/tmp" "$cli" run "$work/project/main.voil" > "$work/actual"
test "$(cat "$work/actual")" = -513
printf 'fn main()->int{ return 256 }\n' > "$work/project/test.voil"
if env -i PATH="$work/bin" TMPDIR="$work/tmp" "$cli" test "$work/project" 2>"$work/err"; then exit 1; fi
grep -q '256' "$work/err"
printf 'fn main()->int{ return 0 }\n' > "$work/project/test.voil"
(cd "$work/project" && env -i PATH="$work/bin" TMPDIR="$work/tmp" "$cli" test)
printf 'fn main()->int{ return missing() }\n' > "$work/project/main.voil"
for command in check run; do
    if env -i PATH="$work/bin" TMPDIR="$work/tmp" "$cli" "$command" "$work/project/main.voil" > "$work/actual" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/actual"
    test -s "$work/err"
done
env -i PATH="$work/bin" TMPDIR="$work/tmp" "$cli" run "$entry" -- "$work/data" --compact > "$work/actual"
cp "$work/compact" "$work/run-rows"
echo 0 >> "$work/run-rows"
cmp "$work/run-rows" "$work/actual"
test -z "$(ls -A "$work/tmp")"
env -i PATH="$work/bin" "$cli" run "$root/examples/入門/多檔/main.voil" > "$work/actual"
test "$(cat "$work/actual")" = 42
for expr in '2 + 5 * 8' '(2 + 5) * 6' '252 / 2 / 3' '(-7) / 3 + 44' '2 * (1 + (2 * 10))' '2 ** 3 ** 2 - 470' '-2 ** 2 + 46' '-7 // 3 + 45' '7 % -3 + 44' '-9223372036854775808 + 9223372036854775807 + 43'; do
    printf 'fn main()->int{ return %s }\n' "$expr" > "$work/project/main.voil"
    env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
    test "$(cat "$work/actual")" = 42
done
for expr in '1 / 0' '1 % 0' '2 ** -1' '9223372036854775807 * 2' '(-9223372036854775807 - 1) / -1'; do
    printf 'fn main()->int{ return %s }\n' "$expr" > "$work/project/main.voil"
    "$cli" check "$work/project/main.voil"
    if "$cli" run "$work/project/main.voil" > "$work/actual" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/actual"
    grep -q '整數' "$work/err"
done
printf 'fn _hidden()->int{return 2} fn value()->int{return _hidden()}' > "$work/project/numbers.voil"
for call in '_hidden()' 'value()' 'start(1)'; do
    printf 'import value from numbers as start\nfn main()->int{return %s}\n' "$call" > "$work/project/main.voil"
    if "$cli" check "$work/project/main.voil" > "$work/actual" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/actual"
    test -s "$work/err"
done
printf '%s\n' 'fn main()->int{return await parent()}' 'async fn parent()->int{return await leaf()}' 'async fn leaf()->int{return 42}' > "$work/project/main.voil"
env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
test "$(cat "$work/actual")" = 42
for body in 'async fn leaf()->int{return 42} fn main()->int{return leaf()}' 'fn leaf()->int{return 42} fn main()->int{return await leaf()}'; do
    printf '%s\n' "$body" > "$work/project/bad.voil"
    if "$cli" check "$work/project/bad.voil" 2>"$work/err"; then exit 1; fi
done

# 在無 rustc 的 PATH 下重用公開四入口驗收，包含原生與靜態封裝。
python=$(command -v python3)
# 種子宿主來源盤點在測試端執行，不將 Python 加入原生自舉建置依賴。
PYTHONUTF8=1 "$python" "$root/tools/盤點種子宿主.py" --root "$root" --check-boundaries
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子字素表.py" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 VOILES_PUBLIC_CLI=1 "$python" "$root/tools/核對原生字素.py" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子記號輸出.py" "$work/seed/lexer" "$work/lexer-build" "$work/lexer-pack"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子延後簽章.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子原生輸出.py" "$work/standalone-parser" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對原生介面.py" "$work/standalone-parser" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子平台介面.py" "$work/seed"
# 最小 C 種子只接入兩個流程單元，確認缺少原生建置能力時的命令判定。
for unit in seed_options compile_driver; do
    "$work/seed/compiler" emit-c "$src/$unit.voil" > "$work/$unit-driver.c"
    env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror \
        -Dvoiles_seed_entry=voiles_"$unit"_entry -I"$src" -c "$work/$unit-driver.c" -o "$work/$unit-driver.o"
done
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" \
    -DVOILES_SEED_OPTIONS -DVOILES_COMPILE_DRIVER "$src/seed.c" \
    "$work/seed_options-driver.o" "$work/compile_driver-driver.o" -o "$work/reduced-driver"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子編譯流程.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer" "$work/reduced-driver"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子區域規則.py" "$work/standalone-parser" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子持有權.py" "$work/standalone-parser" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子結構參數.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子模組移交.py" "$work/standalone-parser" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子等待清理.py" "$work/standalone-parser" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子公開簽章.py" "$work/standalone-parser" "$work/seed/compiler"

# 兩代各自核對續讀、跨表釋放和入口資源的所有權。
"$work/seed/compiler" emit-c "$src/release_tables.voil" >"$work/release.c"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_release_tables_entry -I"$src" -c "$work/release.c" -o "$work/release.o"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" "$root/tools/核對種子續讀釋放.c" -o "$work/release-first"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" -DVOILES_RELEASE_TABLES "$root/tools/核對種子續讀釋放.c" "$work/release.o" -o "$work/release-rebuilt"
"$work/release-first"
"$work/release-rebuilt"

# 以真正的初代宿主及 voil 重建單元驗證跨分段邊界。
"$work/seed/compiler" emit-c "$src/local_rules.voil" > "$work/pending_rules.c"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror \
    -Dvoiles_seed_entry=voiles_local_rules_entry -I"$src" -c "$work/pending_rules.c" -o "$work/pending_rules.o"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" \
    "$root/tools/核對種子初始化分段.c" -o "$work/pending-original"
for unit in call_checks method_lookup flow_scan signatures call_arguments node_calls standard_calls signature_output function_headers header_scan module_rules ownership record_rules native_records native_prototypes diagnostic decimal_expression decimal_literal integer_values container_types optional_rules text_borrows collection_access branches loops; do
    "$work/seed/compiler" emit-c "$src/$unit.voil" > "$work/$unit-probe.c"
    case "$unit" in
        text_borrows) symbol=borrow ;;
        collection_access) symbol=collection ;;
        *) symbol=$unit ;;
    esac
    env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror \
        "-Dvoiles_seed_entry=voiles_${symbol}_entry" -I"$src" -c "$work/$unit-probe.c" -o "$work/$unit-probe.o"
done
# 使用真正的後代分段驅動，重跑正常、跨批、故障注入與四表釋放。
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" \
    -DVOILES_RELEASE_TABLES -DVOILES_DIAGNOSTIC "$root/tools/核對種子續讀釋放.c" \
    "$work/release.o" "$work/diagnostic-probe.o" -o "$work/release-segments"
"$work/release-segments"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -DVOILES_LOCAL_RULES \
    -DVOILES_CALL_CHECKS -DVOILES_METHOD_LOOKUP -DVOILES_FLOW_SCAN -DVOILES_SIGNATURES \
    -DVOILES_CALL_ARGUMENTS -DVOILES_NODE_CALLS -DVOILES_STANDARD_CALLS -DVOILES_SIGNATURE_OUTPUT -DVOILES_FUNCTION_HEADERS -DVOILES_HEADER_SCAN -DVOILES_MODULE_RULES -DVOILES_OWNERSHIP -DVOILES_RECORD_RULES -DVOILES_NATIVE_RECORDS -DVOILES_NATIVE_PROTOTYPES -DVOILES_DIAGNOSTIC -DVOILES_DECIMAL_EXPRESSION -DVOILES_DECIMAL_LITERAL -DVOILES_INTEGER_VALUES \
    -DVOILES_CONTAINER_TYPES -DVOILES_OPTIONAL_RULES -DVOILES_BORROWS -DVOILES_BRANCHES -DVOILES_LOOPS -I"$src" \
    "$root/tools/核對種子初始化分段.c" "$work/pending_rules.o" \
    "$work/call_checks-probe.o" "$work/method_lookup-probe.o" "$work/flow_scan-probe.o" "$work/signatures-probe.o" \
    "$work/call_arguments-probe.o" "$work/node_calls-probe.o" "$work/standard_calls-probe.o" "$work/signature_output-probe.o" \
    "$work/function_headers-probe.o" "$work/header_scan-probe.o" "$work/module_rules-probe.o" "$work/ownership-probe.o" "$work/record_rules-probe.o" "$work/native_records-probe.o" "$work/native_prototypes-probe.o" "$work/diagnostic-probe.o" "$work/decimal_expression-probe.o" "$work/decimal_literal-probe.o" "$work/integer_values-probe.o" \
    "$work/container_types-probe.o" "$work/optional_rules-probe.o" \
    "$work/text_borrows-probe.o" "$work/collection_access-probe.o" "$work/branches-probe.o" "$work/loops-probe.o" -o "$work/pending-rebuilt"
"$work/pending-original" > "$work/pending-original.out"
"$work/pending-rebuilt" > "$work/pending-rebuilt.out"
cmp "$work/pending-original.out" "$work/pending-rebuilt.out"
# 字串、精簡記號與語句拒絕逐案核對退出碼、空 stdout、完整診斷及原來源位置。
for invalid in quote-invalid-escape quote-trailing-escape quote-unclosed quote-newline quote-non-ascii quote-token-end token-interior token-after-eof token-number-empty token-number-separator token-number-overflow span-name span-int span-quote span-escape span-row-position span-row-kind span-row-eof span-row-zero \
    span-row-wide span-row-wide-eof span-row-early span-row-order \
    span-keyword span-identifier span-name-cut span-int-cut span-name-order span-int-order \
    span-short-quote span-missing-quote span-quote-kind span-arrow-cut span-arrow-kind \
    span-symbol-wide span-hash span-high-byte span-symbol-kind \
    site-read-single site-read-declared site-read-return site-read-fallback site-condition site-conflict site-edit site-await \
    site-field site-flow site-plain site-single site-missing site-statement \
    owner-slot owner-read owner-borrow owner-move \
    move-end move-name move-open move-dot move-arg move-kind move-return move-floor move-write move-borrow move-optional \
    mixed-record mixed-repeat mixed-type mixed-result \
    header-opt header-prefix header-list header-ret-opt header-ret-list header-incomplete \
    arg-borrow arg-true arg-false type-private type-owned type-dot type-close; do
    for implementation in original rebuilt; do
        status=0
        "$work/pending-$implementation" "$invalid" > "$work/quote-$implementation.out" 2> "$work/quote-$implementation.err" || status=$?
        test "$status" -eq 1
        test ! -s "$work/quote-$implementation.out"
        test -s "$work/quote-$implementation.err"
    done
    cmp "$work/quote-original.err" "$work/quote-rebuilt.err"
    case "$invalid" in
        span-row-wide|span-row-wide-eof) expected='token-span-rejection:1:1: 記號類別或長度錯誤' ;;
        span-row-early) expected='token-span-rejection:1:1: 記號結尾錯誤' ;;
        span-row-order) expected='token-span-rejection:1:1: 記號與來源位置不符' ;;
        site-read-single) expected='current.voil:2:1: 靜態錯誤: 變數在所有可達路徑完成初始化前不可讀取' ;;
        site-read-declared) expected='current.voil:1:2: 靜態錯誤: 此執行路徑需要初值' ;;
        site-read-return) expected='current.voil:1:3: 靜態錯誤: 回傳型別不符' ;;
        site-read-fallback) expected='origin.voil:2:3: 靜態錯誤: 回傳型別不符' ;;
        site-condition) expected='current.voil:1:2: 靜態錯誤: 分支需要 bool 條件' ;;
        site-conflict) expected='current.voil:1:4: 靜態錯誤: 區域字串仍有有效借用' ;;
        site-edit) expected='origin.voil:2:3: 靜態錯誤: 區域字串仍有有效借用' ;;
        site-await) expected='origin.voil:2:3: 靜態錯誤: VB15-01-A：有效借用不得跨直接 await' ;;
        site-field) expected='origin.voil:2:3: 欄位錯誤' ;;
        site-flow) expected='origin.voil:2:3: 靜態錯誤: 回傳型別不符' ;;
        site-plain) expected='origin.voil:2:3: 靜態錯誤: 需要已驗證的 int 返回值' ;;
        site-single|site-missing) expected='current.voil:2:1: 原始錯誤' ;;
        site-statement) expected='origin.voil:2:3: 語句錯誤' ;;
        owner-*) expected='pending-boundary:1:1: 借用來源已離開作用域' ;;
        move-end) expected='pending-boundary:2:10: )' ;;
        move-name) expected='pending-boundary:2:5: move' ;;
        move-open) expected='pending-boundary:2:9: (' ;;
        move-dot) expected='pending-boundary:2:4: .' ;;
        move-arg) expected='pending-boundary:2:4: 容器實參型別不符' ;;
        move-kind) expected='pending-boundary:2:4: 容器元素型別不符' ;;
        move-return) expected='pending-boundary:1:1: 靜態錯誤: 回傳型別不符' ;;
        move-write) expected='pending-boundary:2:3: 靜態錯誤: 容器操作的權限或參數型別不符' ;;
        move-floor|move-borrow|move-optional) expected='pending-boundary:1:1: 靜態錯誤: 容器需要具型別常值或有效的整筆移動來源' ;;
        mixed-record) expected='pending-boundary:1:1: 多參數目前需要 int 或 str' ;;
        mixed-repeat) expected='pending-boundary:2:2: 重複形參' ;;
        mixed-type) expected='pending-boundary:2:7: 不支援的多參數型別' ;;
        mixed-result) expected='pending-boundary:2:1: int' ;;
        header-opt) expected='pending-boundary:2:15: Optional 形參不符或跨等待' ;;
        header-prefix) expected='pending-boundary:2:1: Optional 形參不符或跨等待' ;;
        header-list) expected='pending-boundary:2:11: 容器形參型別不符或跨等待' ;;
        header-ret-opt) expected='pending-boundary:2:19: Optional 返回不符或跨等待' ;;
        header-ret-list) expected='pending-boundary:2:14: 容器返回型別不符或跨等待' ;;
        header-incomplete) expected='pending-boundary:1:5: 容器返回型別不符或跨等待' ;;
        arg-borrow) expected='pending-boundary:2:2: 引數借用衝突' ;;
        arg-true|arg-false) expected='pending-boundary:1:1: 靜態錯誤: 需要已驗證的 int 返回值' ;;
        type-private) expected='pending-boundary:1:10: 私有結構' ;;
        type-owned) expected='pending-boundary:1:11: 結構清單目前限純值欄位' ;;
        type-dot) expected='pending-boundary:1:10: .' ;;
        type-close) expected='pending-boundary:1:11: ]' ;;
        *) continue ;;
    esac
    printf '%s\n' "$expected" > "$work/expected-site.err"
    cmp "$work/expected-site.err" "$work/quote-rebuilt.err"
done
# 同一 voil UTF-8 解碼核心，比較原始宿主與新巡覽的真實診斷。
for unit in position utf8; do
    "$work/seed/compiler" emit-c "$src/$unit.voil" > "$work/$unit-encoding.c"
    env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror \
        "-Dvoiles_seed_entry=voiles_${unit}_entry" -I"$src" -c "$work/$unit-encoding.c" -o "$work/$unit-encoding.o"
done
for implementation in original rebuilt; do
    flag=
    if test "$implementation" = original; then flag=-DVOILES_UTF8_REFERENCE; fi
    env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror $flag -I"$src" \
        "$root/tools/核對種子來源編碼.c" "$src/position_host.c" "$work/position-encoding.o" "$work/utf8-encoding.o" -o "$work/encoding-$implementation"
    "$work/encoding-$implementation" > "$work/encoding-$implementation.out" 2> "$work/encoding-$implementation.err"
done
cmp "$work/encoding-original.out" "$work/encoding-rebuilt.out"
cmp "$work/encoding-original.err" "$work/encoding-rebuilt.err"
# 同一 CI runner、同一工作負載，CPU 時間僅供量測，命中結果仍須一致。
"$work/pending-original" --benchmark-membership > "$work/membership-original.out"
"$work/pending-rebuilt" --benchmark-membership > "$work/membership-rebuilt.out"
cmp "$work/membership-original.out" "$work/membership-rebuilt.out"
"$work/pending-original" --benchmark-tokens > "$work/tokens-original.out"
"$work/pending-rebuilt" --benchmark-tokens > "$work/tokens-rebuilt.out"
cmp "$work/tokens-original.out" "$work/tokens-rebuilt.out"

# 兩個直接宿主連結同一數字核心；只切換整數語意單元。
"$work/seed/compiler" emit-c "$src/integer_values.voil" > "$work/integer-values-probe.c"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror \
    -Dvoiles_seed_entry=voiles_integer_values_entry -I"$src" -c "$work/integer-values-probe.c" -o "$work/integer-values-probe.o"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -DVOILES_SEED_DIGITS -I"$src" \
    "$root/tools/核對種子整數掃描.c" "$work/digits.c" -o "$work/integer-original"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -DVOILES_SEED_DIGITS -DVOILES_INTEGER_VALUES -I"$src" \
    "$root/tools/核對種子整數掃描.c" "$work/digits.c" "$work/integer-values-probe.o" -o "$work/integer-rebuilt"
"$work/integer-original" > "$work/integer-original.out"
"$work/integer-rebuilt" > "$work/integer-rebuilt.out"
cmp "$work/integer-original.out" "$work/integer-rebuilt.out"
for invalid in missing overflow minimum-overflow seed-leading seed-overflow boundary-missing; do
    for implementation in original rebuilt; do
        status=0
        "$work/integer-$implementation" "$invalid" > "$work/integer-$implementation.out" 2> "$work/integer-$implementation.err" || status=$?
        test "$status" -eq 1
        test ! -s "$work/integer-$implementation.out"
        test -s "$work/integer-$implementation.err"
    done
    cmp "$work/integer-original.err" "$work/integer-rebuilt.err"
done

env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子十進位常值.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對原生十進位.py" "$work/seed"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子模組格式.py" "$work/standalone-parser" "$work/seed/compiler"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子控制流程.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子語句續讀.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子宣告續讀.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子字串常值.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子容器常值.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子運算順序.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer"
# 舊版單檔單元仍可翻譯後連回原版宿主，實參個數也必須核對。
printf 'import host\nfn main()->int{return host.single_atom()}\n' > "$work/legacy-atom.voil"
printf 'import host\nfn main()->int{return host.single_atom("bad")}\n' > "$work/bad-atom.voil"
for driver in "$work/standalone-parser" "$work/seed/compiler"; do
    "$driver" emit-c "$work/legacy-atom.voil" > "$work/$(basename "$driver").atom.c"
    if "$driver" emit-c "$work/bad-atom.voil" > "$work/bad-atom.c" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/bad-atom.c"
    test -s "$work/err"
done
cmp "$work/standalone-parser.atom.c" "$work/compiler.atom.c"

# 單獨連結布林單元，覆蓋初代 Rust 寫入器的括號配對。後代 emit-rust 另走 compiler.voil。
"$work/standalone-parser" emit-c "$src/parser.voil" > "$work/logic-parser.c"
"$work/seed/compiler" emit-c "$src/boolean_logic.voil" > "$work/logic.c"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" \
    -Dvoiles_seed_entry=voiles_boolean_logic_entry -c "$work/logic.c" -o "$work/logic.o"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" \
    -DVOILES_BOOLEAN_LOGIC "$work/logic-parser.c" "$src/stage.c" "$work/logic.o" -o "$work/logic-parser"
# 只改 voil 的 run 連結模式。普通產物返回 0，不應像 run 一樣印出 0。
sed 's/host.driver_step("runnable")/host.driver_step("ordinary")/' "$src/native_build.voil" > "$work/ordinary.voil"
"$work/seed/compiler" emit-c "$work/ordinary.voil" > "$work/ordinary.c"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" \
    -Dvoiles_seed_entry=voiles_native_build_entry -c "$work/ordinary.c" -o "$work/ordinary.o"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" \
    -DVOILES_NATIVE_DRIVER "$work/logic-parser.c" "$src/stage.c" "$work/ordinary.o" -o "$work/seed/ordinary"
printf 'fn main()->int{return 0}\n' > "$work/zero.voil"
test "$(env -i PATH="$work/bin" "$cli" run "$work/zero.voil")" = 0
env -i PATH="$work/bin" "$work/seed/ordinary" run "$work/zero.voil" > "$work/actual"
test ! -s "$work/actual"

# 後代的 emit-rust 走 compiler.voil，另將運算單元接回小型解析器驗證其 Rust 路徑。
"$work/seed/compiler" emit-c "$src/operators.voil" > "$work/operators.c"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" \
    -Dvoiles_seed_entry=voiles_operators_entry -c "$work/operators.c" -o "$work/operators.o"
env -i PATH="$work/bin" cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" \
    -DVOILES_OPERATORS "$work/logic-parser.c" "$src/stage.c" "$work/operators.o" -o "$work/operators-parser"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子長運算式.py" "$work/standalone-parser" "$work/seed/compiler" "$work/seed/lexer" "$work/logic-parser" "$work/operators-parser"
env -i PATH="$work/bin" VOILES_PUBLIC_CLI=1 PYTHONUTF8=1 "$python" "$root/tools/核對種子呼叫圖.py" "$cli"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對M7十進位.py" "$cli"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對M7格式化.py" "$cli"

# README 的多檔詞數統計專案須在乾淨種子中通過各入口。
project=$root/examples/詞數統計
env -i PATH=/missing "$cli" check "$project/main.voil"
env -i PATH="$work/bin" "$cli" test "$project"
printf '3\n0\n' > "$work/report"
env -i PATH="$work/bin" "$cli" run "$project/main.voil" -- "$project/sample.txt" > "$work/actual"
cmp "$work/report" "$work/actual"
printf '3\n' > "$work/report"
for mode in build pack; do
    env -i PATH="$work/bin" "$cli" "$mode" "$project/main.voil" -o "$work/words-$mode"
    env -i PATH=/missing "$work/words-$mode" "$project/sample.txt" > "$work/actual"
    cmp "$work/report" "$work/actual"
done
cat > "$work/borrow.voil" <<'SOURCE'
fn pick(a:str,index:int,b:str)->str{ return b[index] }
fn main()->int{
    var owner:str=pick(b="甲*",index=1,a="乙")
    const alias:str=owner.borrow()
    var value:int=0
    while(value==0){
        value=alias[0][0]
        owner="新"
        break
    }
    return value
}
SOURCE
env -i PATH="$work/bin" "$cli" run "$work/borrow.voil" > "$work/actual"
test "$(cat "$work/actual")" = 42
sed 's/break/continue/' "$work/borrow.voil" > "$work/repeat.voil"
if "$cli" check "$work/repeat.voil" 2>"$work/err"; then exit 1; fi
grep -Fxq "$work/repeat.voil:8:9: 靜態錯誤: 區域字串仍有有效借用" "$work/err"
if "$cli" emit-c "$work/repeat.voil" > "$work/actual" 2>"$work/err"; then exit 1; fi
test ! -s "$work/actual"
grep -q '失效的借用' "$work/err"
for suite in M7例外 M7直接等待 M7字串; do
    env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對$suite.py" "$cli"
done

# A fault in an imported function must name the defining module and operator,
# even if the entry has another handler that selects the shared fault runtime.
cat > "$work/project/math.voil" <<'SOURCE'
fn crash()->int{
    return 1/0
}
SOURCE
for entry in \
    'fn main()->int{return crash()}' \
    'fn handled()->int{try{return 2/0}except EvaluationError{return 42}} fn main()->int{return crash()}'; do
    printf '%s\n' 'import crash from math as crash' "$entry" > "$work/project/main.voil"
    "$cli" check "$work/project/main.voil"
    if env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual" 2> "$work/err"; then exit 1; fi
    test ! -s "$work/actual"
    grep -Fq 'math.voil:2:13:' "$work/err"
    cp "$work/err" "$work/expected-fault"
    for mode in build pack; do
        rm -f "$work/site-app"
        env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/site-app"
        if "$work/site-app" > "$work/actual" 2> "$work/err"; then exit 1; fi
        test ! -s "$work/actual"
        cmp "$work/expected-fault" "$work/err"
    done
done
printf '%s\n' 'import crash from math as crash' 'fn main()->int{try{return crash()}except EvaluationError{return 42}}' > "$work/project/main.voil"
env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
test "$(cat "$work/actual")" = 42

# Reuse the public scalar matrix after typed forward signatures are available.
python3 "$root/tools/核對M7純量呼叫.py" "$cli"
cat > "$work/project/main.voil" <<'SOURCE'
fn main()->int{
    var total:int=0
    const bound:int=4
    for i in 1..bound{
        var j:int=0
        while(j < 5){
            j=j+1
            if(j==2){continue}
            if(j==4){break}
            total=total+i
        }
    }
    return await finish(extra=choose(enabled=true,n=30),base=total,)
}
fn choose(n:int,enabled:bool,)->int{if(enabled){return n}else{return 0}}
async fn finish(base:int,extra:int)->int{return base+extra}
SOURCE
for compiler in "$work/standalone-parser" "$cli"; do
    "$compiler" emit-c "$work/project/main.voil" > "$compiler.loops.c"
done
cmp "$work/standalone-parser.loops.c" "$cli.loops.c"
env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
test "$(cat "$work/actual")" = 42
printf '%s\n' 'fn diff(a:int,b:int)->int{return a-b}' 'fn main()->int{return diff(b=1/0,a=2**-1)}' > "$work/project/main.voil"
if "$cli" run "$work/project/main.voil" > "$work/actual" 2>"$work/err"; then exit 1; fi
test ! -s "$work/actual"
grep -Fq 'main.voil:2:' "$work/err"
grep -q '整數除法錯誤' "$work/err"
for body in 'return f(a=1,a=2)' 'return f(a=true,b=2)' \
    'for i in 0..2{i=1} return 0' 'for i in 0..2{} return i' \
    'const n:int=0 while(false){n=1} return n' 'return await job(false)' \
    'return job(1)' 'while(false){var n:int=2} const n:int=1 n=2 return n'; do
    printf '%s\n' 'fn f(a:int,b:int)->int{return a+b}' 'async fn job(x:int)->int{return x}' "fn main()->int{$body}" > "$work/project/bad.voil"
    if "$cli" emit-c "$work/project/bad.voil" > "$work/actual" 2>"$work/err"; then exit 1; fi
    test ! -s "$work/actual"
    test -s "$work/err"
done

# 巢狀清單及字典的內層只借用，不移交所有權。
for decl in 'var rows:list[list[int]] = [[1],[40,2]]' 'var rows:dict{str,list[int]} = {"a":[1],"b":[40,2]}'; do
    case "$decl" in
        *dict*) key='"b"' ;;
        *) key=1 ;;
    esac
    printf '%s\n' "fn main()->int{ $decl" "with rows[$key] as row { with row[0] as first { with row[1] as second { return first+second } } } }" > "$work/project/main.voil"
    "$cli" check "$work/project/main.voil"
    env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
    test "$(cat "$work/actual")" = 42
    for mode in build pack; do
        rm -f "$work/nested-app"
        env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/nested-app"
        status=0
        "$work/nested-app" || status=$?
        test "$status" -eq 42
    done
    for body in 'row.append(3) return 0' 'var bad:list[int] = row.move() return 0'; do
        printf '%s\n' "fn main()->int{ $decl" "with rows[$key] as row { $body } }" > "$work/project/bad.voil"
        if "$cli" check "$work/project/bad.voil" 2>"$work/err"; then exit 1; fi
        test -s "$work/err"
    done
done
printf '%s\n' 'fn main()->int{ var rows:list[list[int]] = [[]] with rows[0] as row { with row[0] as n { return n } } }' > "$work/project/main.voil"
"$cli" check "$work/project/main.voil"
if env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual" 2>"$work/err"; then exit 1; fi
test -s "$work/err"

# 純值結構欄位的型別、const 權限與獨立複本。
schema='struct Pair{var n:int=0 var b:bool=false const fixed:int=9}'
printf '%s\n' "$schema" 'fn value()->int{return 40}' 'fn main()->int{ var p:Pair=Pair(b=true,n=value()+2) var copy:Pair=p p.n=0 p.b=false if(copy.b or p.b){return copy.n}else{return 1} }' > "$work/project/main.voil"
"$cli" check "$work/project/main.voil"
env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
test "$(cat "$work/actual")" = 42
for mode in build pack; do
    rm -f "$work/record-app"
    env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/record-app"
    status=0
    "$work/record-app" || status=$?
    test "$status" -eq 42
done
for body in 'var p:Pair=Pair(n=true) return 0' 'var p:Pair=Pair(b=1) return 0' 'var p:Pair=Pair() p.b=1 return 0' \
    'var p:Pair=Pair() p.fixed=1 return 0' 'const p:Pair=Pair() p.n=1 return 0' \
    'var p:Pair=Pair() return p.b' 'var p:Pair=Pair() if(p.n){return 1}else{return 0}'; do
    printf '%s\n' "$schema" "fn main()->int{$body}" > "$work/project/bad.voil"
    if "$cli" check "$work/project/bad.voil" 2>"$work/err"; then exit 1; fi
    test -s "$work/err"
done

# 純量容器鍵、值分別維持強型別；借用 bool 不得落入 int 槽。
for body in \
    'var flags:list[bool]=[false] flags.append(true) with flags[1] as x { if(x){return 42}else{return 0} }' \
    'var d:dict{bool,bool}={true:false} d.set(false,true) with d[false] as x { if(x){return 42}else{return 0} }' \
    'var d:dict{int,int}={1:10} d.set(1+1,42) with d[2] as x {return x}' \
    'var d:dict{int,bool}={1:false} d.set(2,true) with d[2] as x {if(x){return 42}else{return 0}}' \
    'var d:dict{bool,int}={false:1} d.set(true,42) with d[true] as x {return x}' \
    'var d:dict{str,bool}={"a":false} d.set("b",true) with d["b"] as x {if(x){return 42}else{return 0}}'; do
    printf '%s\n' "fn main()->int{$body}" > "$work/project/main.voil"
    "$cli" check "$work/project/main.voil"
    env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
    test "$(cat "$work/actual")" = 42
    for mode in build pack; do
        rm -f "$work/typed-app"
        env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/typed-app"
        status=0
        "$work/typed-app" || status=$?
        test "$status" -eq 42
    done
done
for body in \
    'var a:list[bool]=[1] return 0' \
    'var a:list[bool]=[true] with a[0] as b {return b}' \
    'var a:list[bool]=[true] with a[0] as b {b=false} return 0' \
    'var a:list[bool]=[true] with a[0] as b {a.append(false)} return 0' \
    'var a:list[bool]=[true] with a[0] as b {} if(b){return 1}else{return 0}' \
    'var d:dict{int,int}={} d.set(true,42) return 0' \
    'var d:dict{bool,int}={} d.set(1,42) return 0' \
    'var d:dict{str,bool}={"a":42} return 0' \
    'var d:dict{bool,bool}={true:false} with d[0] as b {return 0}' \
    'var d:dict{int,bool}={} var x:dict{int,int}=d.move() return 0'; do
    printf '%s\n' "fn main()->int{$body}" > "$work/project/bad.voil"
    for mode in check run build pack; do
        rm -f "$work/typed-invalid"
        set -- "$work/project/bad.voil"
        case "$mode" in build|pack) set -- "$@" -o "$work/typed-invalid";; esac
        if env -i PATH="$work/bin" "$cli" "$mode" "$@" > "$work/actual" 2> "$work/err"; then exit 1; fi
        test ! -e "$work/typed-invalid"
        test ! -s "$work/actual"
        test -s "$work/err"
    done
done

# 唯讀選取內兩臂都返回時，控制流必須正確終止；單臂返回不足以證明。
printf '%s\n' 'fn main()->int{ var a:list[int]=[42] with a[0] as n { if(n>0){return n}else{return 0} } }' > "$work/project/main.voil"
"$cli" check "$work/project/main.voil"
env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
test "$(cat "$work/actual")" = 42
printf '%s\n' 'fn main()->int{ var a:list[int]=[42] with a[0] as n { if(n>0){return n} } }' > "$work/project/bad.voil"
if "$cli" check "$work/project/bad.voil" > "$work/actual" 2>"$work/err"; then exit 1; fi
test -s "$work/err"

# Optional[int] 的缺失標籤與縮限證明不等同整數零，也不能逃逸。
for body in \
    'var x:Optional[int]=none x=42 if(x!=none){return x} return 0' \
    'var x:Optional[int]=0 if(x==none){return 1} return 42' \
    'var a:list[Optional[int]]=[none,42] with a[1] as x {if(not (x==none)){return x}} return 0' \
    'var a:list[Optional[int]]=[] a.append(none) a.append(42) with a[1] as x {if(x==none){return 0}else{return x}}' \
    'var d:dict{str,Optional[int]}={"a":none} d.set("a",42) with d["a"] as x {if(x!=none){return x}} return 0' \
    'const a:list[Optional[int]]=[none,7] return len(a)+40'; do
    printf '%s\n' "fn main()->int{$body}" > "$work/project/main.voil"
    "$cli" check "$work/project/main.voil"
    env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
    test "$(cat "$work/actual")" = 42
    for mode in build pack; do
        rm -f "$work/optional-app"
        env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/optional-app"
        status=0
        "$work/optional-app" || status=$?
        test "$status" -eq 42
    done
done
for body in \
    'var x:Optional[int]=false return 0' \
    'var x:Optional[int]=42 return x' \
    'var x:Optional[int]=42 if(x!=none){var k:int=0 return x} return 0' \
    'var x:Optional[int]=42 if(x!=none){x=none return x} return 0' \
    'var x:Optional[int]=42 if(x==none){return x} return 0' \
    'const x:Optional[int]=none x=42 return 0' \
    'var a:list[Optional[int]]=[42] with a[0] as x {return x}' \
    'var a:list[Optional[int]]=[42] with a[0] as x {x=none} return 0' \
    'var a:list[Optional[int]]=[true] return 0' \
    'var x:Optional[int]=42 var s:str="*" return s[x][0]'; do
    printf '%s\n' "fn main()->int{$body}" > "$work/project/bad.voil"
    for mode in check run build pack; do
        rm -f "$work/optional-invalid"
        set -- "$work/project/bad.voil"
        case "$mode" in build|pack) set -- "$@" -o "$work/optional-invalid";; esac
        if env -i PATH="$work/bin" "$cli" "$mode" "$@" > "$work/actual" 2> "$work/err"; then exit 1; fi
        test ! -e "$work/optional-invalid"
        test ! -s "$work/actual"
        test -s "$work/err"
    done
done

# decimal64 欄位使用原十進位編碼，純值結構複本仍彼此獨立。
schema='struct Amount{var n:float=0.1 const fixed:float=0.2 var count:int=1 var flag:bool=true}'
for body in \
    'var a:Amount=Amount() var b:Amount=a b.n=a.n+0.2 if(b.n!=0.3){return 1}else{return 42}' \
    'var a:Amount=Amount(n=0.2+0.1) var b:Amount=a a.n=0.0 if(b.n!=0.3 or a.n!=0.0){return 1}else{return 42}' \
    'const a:Amount=Amount() var b:Amount=a b.n=b.fixed+a.n if(b.n!=0.3){return 1}else{return 42}'; do
    printf '%s\n' "$schema" "fn main()->int{$body}" > "$work/project/main.voil"
    "$cli" check "$work/project/main.voil"
    env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
    test "$(cat "$work/actual")" = 42
    for mode in build pack; do
        rm -f "$work/decimal-record-app"
        env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/decimal-record-app"
        status=0
        "$work/decimal-record-app" || status=$?
        test "$status" -eq 42
    done
done
for body in \
    'var a:Amount=Amount(n=1) return 0' \
    'var a:Amount=Amount() a.n=1 return 0' \
    'var a:Amount=Amount() a.fixed=0.1 return 0' \
    'const a:Amount=Amount() a.n=0.1 return 0' \
    'var a:Amount=Amount() return a.n' \
    'var a:Amount=Amount() if(a.n){return 1}else{return 0}' \
    'var a:Amount=Amount() a.count=a.n return 0' \
    'var a:Amount=Amount() a.n=a.count return 0'; do
    printf '%s\n' "$schema" "fn main()->int{$body}" > "$work/project/bad.voil"
    for mode in check run build pack; do
        rm -f "$work/decimal-record-invalid"
        set -- "$work/project/bad.voil"
        case "$mode" in build|pack) set -- "$@" -o "$work/decimal-record-invalid";; esac
        if env -i PATH="$work/bin" "$cli" "$mode" "$@" > "$work/actual" 2> "$work/err"; then exit 1; fi
        test ! -e "$work/decimal-record-invalid"
        test ! -s "$work/actual"
        test -s "$work/err"
    done
done

# 容器一般簽章、前向呼叫、具名引數及移交返回，不使用掃描器 ABI。
cat > "$work/project/container-functions" <<'SOURCE'
fn main()->int{
    var a:list[int]=make()
    var b:list[int]=pass(a.move())
    return read(n=2,a=b.move())
}
fn make()->list[int]{var a:list[int]=[40,2] return a.move()}
fn pass(a:list[int])->list[int]{return a.move()}
fn read(a:list[int],n:int)->int{with a[0] as x {return x+n}}
SOURCE
cp "$work/project/container-functions" "$work/project/main.voil"
"$cli" check "$work/project/main.voil"
env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
test "$(cat "$work/actual")" = 42
for mode in build pack; do
    rm -f "$work/container-fn-app"
    env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/container-fn-app"
    status=0
    "$work/container-fn-app" || status=$?
    test "$status" -eq 42
done
for body in \
    'var a:list[int]=make() return read(a,2)' \
    'var a:list[int]=make() var b:list[int]=pass(a.move()) return len(a)' \
    'var a:list[bool]=[true] return read(a.move(),2)' \
    'var a:list[int]=make() with a[0] as x {return read(a.move(),2)}' \
    'return make()' \
    'var a:list[bool]=make() return 0'; do
    { sed '1,/^}/d' "$work/project/container-functions"; printf '%s\n' "fn main()->int{$body}"; } > "$work/project/bad.voil"
    for mode in check run build pack; do
        rm -f "$work/container-fn-invalid"
        set -- "$work/project/bad.voil"
        case "$mode" in build|pack) set -- "$@" -o "$work/container-fn-invalid";; esac
        if env -i PATH="$work/bin" "$cli" "$mode" "$@" > "$work/actual" 2> "$work/err"; then exit 1; fi
        test ! -e "$work/container-fn-invalid"
        test ! -s "$work/actual"
        test -s "$work/err"
    done
done

# 多候選純值 Optional：只有直接非缺失證明才允許 is，兩種候選不可混淆。
for body in \
    'var a:list[Optional[int,bool]]=[none,false,42] with a[2] as x {if(x!=none){if(x is int){return x}}} return 0' \
    'var x:Optional[int]=42 const y:Optional[int,bool]=x x=none if(y!=none){if(y is int){return y}} return 0' \
    'var a:list[Optional[int,bool]]=[false] with a[0] as x {if(x!=none){if(x is bool){return 42}}} return 0'; do
    printf '%s\n' "fn main()->int{$body}" > "$work/project/main.voil"
    "$cli" check "$work/project/main.voil"
    env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
    test "$(cat "$work/actual")" = 42
    for mode in build pack; do
        rm -f "$work/union-app"
        env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/union-app"
        status=0
        "$work/union-app" || status=$?
        test "$status" -eq 42
    done
done
for body in \
    'var x:Optional[int,bool]=42 if(x!=none){return x} return 0' \
    'var x:Optional[int,bool]=42 if(x is int){return 42} return 0' \
    'var x:Optional[int,bool]=42 if(x!=none){var k:int=0 if(x is int){return x}} return 0' \
    'var x:Optional[int,bool]=true var y:Optional[int]=x return 0' \
    'var x:Optional[int,int]=42 return 0' \
    'var x:Optional[int,bool]=42 if(x!=none){if(x is str){return 42}} return 0'; do
    printf '%s\n' "fn main()->int{$body}" > "$work/project/bad.voil"
    for mode in check run build pack; do
        rm -f "$work/union-invalid"
        set -- "$work/project/bad.voil"
        case "$mode" in build|pack) set -- "$@" -o "$work/union-invalid";; esac
        if env -i PATH="$work/bin" "$cli" "$mode" "$@" > "$work/actual" 2> "$work/err"; then exit 1; fi
        test ! -e "$work/union-invalid"
        test ! -s "$work/actual"
        test -s "$work/err"
    done
done

# 資源候選採保守唯讀子集，拒絕隱含複製與未縮限讀取。
for body in \
    'const x:Optional[str,int]="*" if(x!=none){if(x is str){return x[0][0]}} return 0' \
    'const x:Optional[str]="*" if(x!=none){return x[0][0]} return 0' \
    'var x:Optional[float]=0.1+0.2 if(x!=none){return 42} return 0'; do
    printf '%s\n' "fn main()->int{$body}" > "$work/project/main.voil"
    "$cli" check "$work/project/main.voil"
    env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
    test "$(cat "$work/actual")" = 42
    for mode in build pack; do
        rm -f "$work/optional-resource-app"
        env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/optional-resource-app"
        status=0
        "$work/optional-resource-app" || status=$?
        test "$status" -eq 42
    done
done
for body in \
    'const x:Optional[str]="*" return x[0][0]' \
    'const x:Optional[str]="*" if(x!=none){return x} return 0' \
    'var x:Optional[float]=0.3 if(x!=none){return x} return 0' \
    'var x:Optional[str]=42 return 0' \
    'var x:Optional[float]=42 return 0'; do
    printf '%s\n' "fn main()->int{$body}" > "$work/project/bad.voil"
    for mode in check run build pack; do
        rm -f "$work/optional-resource-invalid"
        set -- "$work/project/bad.voil"
        case "$mode" in build|pack) set -- "$@" -o "$work/optional-resource-invalid";; esac
        if env -i PATH="$work/bin" "$cli" "$mode" "$@" > "$work/actual" 2> "$work/err"; then exit 1; fi
        test ! -e "$work/optional-resource-invalid"
        test ! -s "$work/actual"
        test -s "$work/err"
    done
done

# 純值 Optional 函式介面，前向簽章及 none 參數。
cat > "$work/project/optional-fn-source" <<'SOURCE'
fn main()->int{
    var x:Optional[int]=make(42)
    return use(x)
}
fn make(n:int)->Optional[int]{return n}
fn use(x:Optional[int])->int{if(x!=none){return x} return 0}
SOURCE
for main in 'var x:Optional[int]=make(42) return use(x)' 'return use(none)+42' 'return use(42)' 'var x:Optional[int]=make(42) var y:Optional[int]=x x=none return use(y)'; do
    { printf '%s\n' "fn main()->int{$main}"; sed '1,/^}/d' "$work/project/optional-fn-source"; } > "$work/project/main.voil"
    "$cli" check "$work/project/main.voil"
    env -i PATH="$work/bin" "$cli" run "$work/project/main.voil" > "$work/actual"
    test "$(cat "$work/actual")" = 42
    for mode in build pack; do
        rm -f "$work/optional-fn-app"
        env -i PATH="$work/bin" "$cli" "$mode" "$work/project/main.voil" -o "$work/optional-fn-app"
        status=0
        "$work/optional-fn-app" || status=$?
        test "$status" -eq 42
    done
done
for body in 'return make(42)' 'return use(false)' 'var x:Optional[int,bool]=42 return use(x)' 'var x:Optional[str]="*" return use(x)'; do
    { printf '%s\n' "fn main()->int{$body}"; sed '1,/^}/d' "$work/project/optional-fn-source"; } > "$work/project/bad.voil"
    for mode in check run build pack; do
        rm -f "$work/optional-fn-invalid"
        set -- "$work/project/bad.voil"
        case "$mode" in build|pack) set -- "$@" -o "$work/optional-fn-invalid";; esac
        if env -i PATH="$work/bin" "$cli" "$mode" "$@" > "$work/actual" 2> "$work/err"; then exit 1; fi
        test ! -e "$work/optional-fn-invalid"
        test ! -s "$work/actual"
        test -s "$work/err"
    done
done

env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對種子Optional移交.py" "$cli"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對公開語言缺口.py" "$cli"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對M7容器.py" "$cli"
env -i PATH="$work/bin" PYTHONUTF8=1 "$python" "$root/tools/核對M7結構.py" "$cli"
