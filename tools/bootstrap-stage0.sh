#!/bin/sh
# UTF-8。輸出路徑必須是新目錄；固定名稱的 C 翻譯單元供兩代比較。
set -eu
parent=
if [ "$#" = 3 ] && [ "$1" = --from ] && [ -n "$2" ]; then
    parent=$(CDPATH= cd -- "$2" && pwd)
    test -x "$parent/compiler" && test -x "$parent/lexer" || exit 1
    shift 2
elif [ "$#" != 1 ] || [ "$1" = --from ]; then
    echo "用法：sh tools/bootstrap-stage0.sh [--from 上代目錄] 新目錄" >&2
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
    if [ "$status" != 0 ]; then rm -f -- "$out/compiler" "$out/lexer" "$out/voiles" "$out/seed_machine.h" "$out/seed_runtime.h" "$out/native_os.c" "$out/native_collection.c" "$out/native_scalar.c" "$out/native_decimal.c" "$out/native_text.c" "$out/seed_tables.h" "$out/Unicode-License.txt"; rmdir -- "$out" || :; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
src=$root/bootstrap/stage0
IFS= read -r version < "$root/VERSION"
case "$version" in
    ''|*[!A-Za-z0-9.+-]*) echo "無效的 VERSION" >&2; exit 1 ;;
esac
# 每列為來源單元與編譯開關。順序同時決定兩代的連結順序。
# utf8 和 collection_access 分別共用 SOURCE_POSITION 和 BORROWS。
units='
    position:SOURCE_POSITION
    utf8:-
    text_borrows:BORROWS
    text_expression:TEXT_EXPRESSION
    collection_access:-
    signatures:SIGNATURES
    local_rules:LOCAL_RULES
    operators:OPERATORS
    integer_values:INTEGER_VALUES
    scalar_calls:SCALAR_CALLS
    node_calls:NODE_CALLS
    boolean_logic:BOOLEAN_LOGIC
    statements:STATEMENTS
    assignments:ASSIGNMENTS
    flow:FLOW
    flow_scan:FLOW_SCAN
    body_scope:BODY_SCOPE
    branch_body:BRANCH_BODY
    record_rules:RECORD_RULES
    record_fields:RECORD_FIELDS
    record_binding:RECORD_BINDING
    ownership:OWNERSHIP
    decimal_literal:DECIMAL_LITERAL
    decimal_expression:DECIMAL_EXPRESSION
    interpolation:INTERPOLATION
    optional_rules:OPTIONAL_RULES
    module_rules:MODULE_RULES
    handlers:HANDLERS
    await_rules:AWAIT_RULES
    method_lookup:METHOD_LOOKUP
    imports:IMPORTS
    shared_declarations:SHARED_DECLARATIONS
    module_entry:MODULE_ENTRY
    list_body:LIST_BODY
    method_body:METHOD_BODY
    method_dispatch:METHOD_DISPATCH
    loops:LOOPS
    branches:BRANCHES
    digit_exports:DIGIT_EXPORTS
    native_prototypes:NATIVE_PROTOTYPES
    native_records:NATIVE_RECORDS
    native_startup:NATIVE_STARTUP
    compile_driver:COMPILE_DRIVER
    release_tables:RELEASE_TABLES
    seed_options:SEED_OPTIONS
    native_build:NATIVE_DRIVER
    standard_calls:STANDARD_CALLS
    native_prelude:NATIVE_PRELUDE
    call_arguments:CALL_ARGUMENTS
    signature_output:SIGNATURE_OUTPUT
    function_headers:FUNCTION_HEADERS
    header_scan:HEADER_SCAN
    single_declarations:SINGLE_DECLARATIONS
    flag_binding:FLAG_BINDING
    local_headers:LOCAL_HEADERS
    declaration_probe:DECLARATION_PROBE
    collection_items:COLLECTION_ITEMS
    collection_syntax:COLLECTION_SYNTAX
    container_types:CONTAINER_TYPES
    initializers:INITIALIZERS
    optional_output:OPTIONAL_OUTPUT
    selection:SELECTION
    conditions:CONDITIONS
    patterns:PATTERNS
    call_checks:CALL_CHECKS
    diagnostic:DIAGNOSTIC
    bindings:BINDINGS
    single_expr:SINGLE_EXPR
    single_file:SINGLE_FILE
'
link_compiler() (
    cd "$1"
    set --
    for spec in $units; do
        unit=${spec%:*}
        feature=${spec#*:}
        case "$unit" in
            text_borrows) symbol=borrow ;;
            collection_access) symbol=collection ;;
            *) symbol=$unit ;;
        esac
        cc -std=c11 -O2 -Wall -Wextra -Werror "-Dvoiles_seed_entry=voiles_${symbol}_entry" \
            -I"$src" -c "$unit.c" -o "$unit.o"
        if [ "$feature" != - ]; then set -- "$@" "-DVOILES_$feature"; fi
    done
    set -- "$@" -DVOILES_SEED_DIGITS "-DVOILES_VERSION=\"$version\"" -I"$src" compiler.c digits.c
    for spec in $units; do
        set -- "$@" "${spec%:*}.o"
    done
    cc -std=c11 -O2 -Wall -Wextra -Werror "$@" "$src/position_host.c" "$src/compiler_host.c" -o compiler
)
rebuild() {
    unit=$1
    input=$2
    mode=$3
    "$producer/lexer" "$input" --compact > "$work/$unit.tokens"
    "$producer/compiler" "$mode" "$input" --tokens "$work/$unit.tokens" > "$work/rebuilt/$unit.c"
}
rebuild_compiler() {
    rebuild compiler "$root/bootstrap/compiler.voil" emit-c
    rebuild digits "$root/bootstrap/digits.voil" emit-digits-c
    for spec in $units; do
        name=${spec%:*}
        rebuild "$name" "$src/$name.voil" emit-c
    done
}
link_tables() (
    dir=$1
    (cd "$dir" && cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" tables.c "$src/text_tables.c" -o text_tables)
    "$dir/text_tables" < "$root/src/grapheme_data.rs" > "$dir/seed_tables.h"
)
publish() {
    cp "$work/rebuilt/seed_tables.h" "$out/seed_tables.h"
    cp "$root/src/Unicode-License.txt" "$out/Unicode-License.txt"
    cp "$root/src/struct_stage/native_os.c" "$root/src/struct_stage/native_collection.c" "$root/src/struct_stage/native_scalar.c" "$root/src/struct_stage/native_decimal.c" "$root/src/struct_stage/native_text.c" "$out/"
    cp "$src/seed_runtime.h" "$src/seed_machine.h" "$out/"
    mv "$work/rebuilt/compiler" "$out/compiler"
    if [ -z "$parent" ]; then
        mv "$work/rebuilt/voiles" "$out/voiles"
    fi
    mv "$work/rebuilt/lexer" "$out/lexer"
}
# 上代只供應編譯器與詞法器。所有連結輸入與表格資料都取自本次來源。
if [ -n "$parent" ]; then
    producer=$parent
    mkdir "$work/rebuilt"
    rebuild_compiler
    rebuild tables "$src/text_tables.voil" emit-c
    link_compiler "$work/rebuilt"
    link_tables "$work/rebuilt"
    # 多檔詞法器整體產碼，沿用 build 的診斷路徑與翻譯單元名稱。
    (cd "$root" && VOILES_PROGRAM_DIAGNOSTICS=1 "$producer/compiler" emit-c bootstrap/lexer/main.voil > "$work/program.c")
    (cd "$work" && cc -std=c11 -O2 -I"$src" program.c -o rebuilt/lexer)
    publish
    exit 0
fi

# 最初的翻譯器只讀解析器子集。seed.c 僅供獨立對照測試。
mkdir "$work/initial"
cp "$src/primer.c" "$src/parser_ops.def" "$work/initial/"
(cd "$work/initial" && cc -std=c11 -O2 -Wall -Wextra -Werror primer.c -o "$work/seed")
link_parser() (
    cd "$1"
    cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" "-DVOILES_VERSION=\"$version\"" parser.c "$src/stage.c" -o voiles
)
previous=$work/seed
for generation in 1 2; do
    dir=$work/$generation
    mkdir "$dir"
    "$previous" emit-c "$src/parser.voil" > "$dir/parser.c"
    link_parser "$dir"
    previous=$dir/voiles
done
cmp "$work/1/parser.c" "$work/2/parser.c"
cmp "$work/1/voiles" "$work/2/voiles"
"$previous" emit-c "$root/bootstrap/compiler.voil" > "$work/compiler.c"
"$previous" emit-digits-c "$root/bootstrap/digits.voil" > "$work/digits.c"
for spec in $units; do
    unit=${spec%:*}
    "$previous" emit-c "$src/$unit.voil" > "$work/$unit.c"
done

cp "$work/2/parser.c" "$work/parser.c"
link_compiler "$work"
cp "$src/seed_runtime.h" "$src/seed_machine.h" "$work/"
# 診斷位置會寫入原生產物。兩代都使用穩定的專案相對路徑。
(cd "$root" && "$work/compiler" build bootstrap/lexer/main.voil -o "$work/lexer")
mkdir "$work/rebuilt"
producer=$work
# 簽章預掃描必須跨過完整記號，字串內部的插值與跳脫不另切記號。
printf '%s' 'fn main()->int{
    var i:int=42
    const message:str=f"answer={i}"
    var data:dict{str,int}={"a":42}
    var label:Optional[str]="a\"b"
    var value:Optional[int]=answer()
    with data["a"] as n {
        if(value!=none){return value}
        return n
    }
}
fn answer()->Optional[int]{return 42}
' > "$work/typed.voil"
"$work/compiler" emit-c "$work/typed.voil" > "$work/typed.c"
rebuild typed "$work/typed.voil" emit-c
cmp "$work/typed.c" "$work/rebuilt/typed.c"
# 詞法器自身的行註解與格式字串也必須能由精簡記號重建。
"$previous" emit-c "$root/bootstrap/lexer/scanner.voil" > "$work/scanner.c"
rebuild scanner "$root/bootstrap/lexer/scanner.voil" emit-c
cmp "$work/scanner.c" "$work/rebuilt/scanner.c"
rebuild parser "$src/parser.voil" emit-c
rebuild_compiler
for spec in $units; do
    unit=${spec%:*}
    cmp "$work/$unit.c" "$work/rebuilt/$unit.c"
done
cmp "$work/digits.c" "$work/rebuilt/digits.c"
cmp "$work/parser.c" "$work/rebuilt/parser.c"
# 由後代的精簡記號路徑重建解析器，再用它讀回自己的來源與編譯器入口。
link_parser "$work/rebuilt"
cmp "$work/2/voiles" "$work/rebuilt/voiles"
"$work/rebuilt/voiles" emit-c "$src/parser.voil" > "$work/roundtrip-parser.c"
cmp "$work/parser.c" "$work/roundtrip-parser.c"
"$work/rebuilt/voiles" emit-c "$root/bootstrap/compiler.voil" > "$work/roundtrip-compiler.c"
cmp "$work/compiler.c" "$work/roundtrip-compiler.c"
cmp "$work/compiler.c" "$work/rebuilt/compiler.c"
link_compiler "$work/rebuilt"
cmp "$work/compiler" "$work/rebuilt/compiler"
cp "$src/seed_runtime.h" "$src/seed_machine.h" "$work/rebuilt/"
(cd "$root" && "$work/rebuilt/compiler" build bootstrap/lexer/main.voil -o "$work/rebuilt/lexer")
cmp "$work/lexer" "$work/rebuilt/lexer"
"$work/rebuilt/lexer" "$root/bootstrap/lexer/scanner.voil" --compact > "$work/rebuilt/scanner.tokens"
cmp "$work/scanner.tokens" "$work/rebuilt/scanner.tokens"
"$work/rebuilt/compiler" emit-rust "$root/bootstrap/compiler.voil" --tokens "$work/compiler.tokens" > "$work/from-compiler.rs"
"$previous" emit-rust "$root/bootstrap/compiler.voil" > "$work/from-seed.rs"
cmp "$work/from-compiler.rs" "$work/from-seed.rs"
# 字素資料表在兩代編譯完成後獨立產生，本身不依賴任何文字執行期或舊標頭。
"$previous" emit-c "$src/text_tables.voil" > "$work/tables.c"
rebuild tables "$src/text_tables.voil" emit-c
cmp "$work/tables.c" "$work/rebuilt/tables.c"
for dir in "$work" "$work/rebuilt"; do
    link_tables "$dir"
done
cmp "$work/text_tables" "$work/rebuilt/text_tables"
cmp "$work/seed_tables.h" "$work/rebuilt/seed_tables.h"
publish
