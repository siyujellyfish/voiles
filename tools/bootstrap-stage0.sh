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
    if [ "$status" != 0 ]; then rm -f -- "$out/native_os.c" "$out/native_collection.c" "$out/native_scalar.c" "$out/native_decimal.c" "$out/native_text.c" "$out/seed_tables.h"; rmdir -- "$out" || :; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
src=$root/bootstrap/stage0
IFS= read -r version < "$root/VERSION"
case "$version" in
    ''|*[!A-Za-z0-9.+-]*) echo "無效的 VERSION" >&2; exit 1 ;;
esac
cc -std=c11 -O2 -Wall -Wextra -Werror "$src/seed.c" -o "$work/seed"
previous=$work/seed
for generation in 1 2; do
    dir=$work/$generation
    mkdir "$dir"
    "$previous" emit-c "$src/parser.voil" > "$dir/parser.c"
    (cd "$dir" && cc -std=c11 -O2 -Wall -Wextra -Werror -I"$src" "-DVOILES_VERSION=\"$version\"" parser.c "$src/stage.c" -o voiles)
    previous=$dir/voiles
done
cmp "$work/1/parser.c" "$work/2/parser.c"
cmp "$work/1/voiles" "$work/2/voiles"
"$previous" emit-c "$root/bootstrap/compiler.voil" > "$work/compiler.c"
"$previous" emit-digits-c "$root/bootstrap/digits.voil" > "$work/digits.c"
"$previous" emit-c "$src/position.voil" > "$work/position.c"
"$previous" emit-c "$src/utf8.voil" > "$work/utf8.c"
"$previous" emit-c "$src/text_borrows.voil" > "$work/text_borrows.c"
"$previous" emit-c "$src/collection_access.voil" > "$work/collection_access.c"
"$previous" emit-c "$src/signatures.voil" > "$work/signatures.c"
"$previous" emit-c "$src/local_rules.voil" > "$work/local_rules.c"
"$previous" emit-c "$src/operators.voil" > "$work/operators.c"
"$previous" emit-c "$src/statements.voil" > "$work/statements.c"
"$previous" emit-c "$src/flow.voil" > "$work/flow.c"
"$previous" emit-c "$src/record_rules.voil" > "$work/record_rules.c"
"$previous" emit-c "$src/ownership.voil" > "$work/ownership.c"
"$previous" emit-c "$src/decimal_literal.voil" > "$work/decimal_literal.c"
"$previous" emit-c "$src/interpolation.voil" > "$work/interpolation.c"
"$previous" emit-c "$src/optional_rules.voil" > "$work/optional_rules.c"
"$previous" emit-c "$src/module_rules.voil" > "$work/module_rules.c"
"$previous" emit-c "$src/handlers.voil" > "$work/handlers.c"
"$previous" emit-c "$src/await_rules.voil" > "$work/await_rules.c"
"$previous" emit-c "$src/method_lookup.voil" > "$work/method_lookup.c"
"$previous" emit-c "$src/imports.voil" > "$work/imports.c"
"$previous" emit-c "$src/method_body.voil" > "$work/method_body.c"
"$previous" emit-c "$src/loops.voil" > "$work/loops.c"
"$previous" emit-c "$src/branches.voil" > "$work/branches.c"
"$previous" emit-c "$src/call_arguments.voil" > "$work/call_arguments.c"
"$previous" emit-c "$src/signature_output.voil" > "$work/signature_output.c"
"$previous" emit-c "$src/function_headers.voil" > "$work/function_headers.c"
"$previous" emit-c "$src/header_scan.voil" > "$work/header_scan.c"
"$previous" emit-c "$src/single_declarations.voil" > "$work/single_declarations.c"
"$previous" emit-c "$src/flag_binding.voil" > "$work/flag_binding.c"
"$previous" emit-c "$src/local_headers.voil" > "$work/local_headers.c"
"$previous" emit-c "$src/declaration_probe.voil" > "$work/declaration_probe.c"
"$previous" emit-c "$src/collection_items.voil" > "$work/collection_items.c"
"$previous" emit-c "$src/collection_syntax.voil" > "$work/collection_syntax.c"
"$previous" emit-c "$src/container_types.voil" > "$work/container_types.c"
"$previous" emit-c "$src/initializers.voil" > "$work/initializers.c"
"$previous" emit-c "$src/selection.voil" > "$work/selection.c"
"$previous" emit-c "$src/conditions.voil" > "$work/conditions.c"
"$previous" emit-c "$src/patterns.voil" > "$work/patterns.c"
"$previous" emit-c "$src/call_checks.voil" > "$work/call_checks.c"
"$previous" emit-c "$src/diagnostic.voil" > "$work/diagnostic.c"
"$previous" emit-c "$src/bindings.voil" > "$work/bindings.c"
"$previous" emit-c "$src/single_expr.voil" > "$work/single_expr.c"
link_compiler() {
    dir=$1
    (cd "$dir" &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_position_entry -I"$src" -c position.c -o position.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_utf8_entry -I"$src" -c utf8.c -o utf8.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_borrow_entry -I"$src" -c text_borrows.c -o text_borrows.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_collection_entry -I"$src" -c collection_access.c -o collection_access.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_single_expr_entry -I"$src" -c single_expr.c -o single_expr.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_bindings_entry -I"$src" -c bindings.c -o bindings.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_signatures_entry -I"$src" -c signatures.c -o signatures.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_local_rules_entry -I"$src" -c local_rules.c -o local_rules.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_operators_entry -I"$src" -c operators.c -o operators.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_statements_entry -I"$src" -c statements.c -o statements.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_flow_entry -I"$src" -c flow.c -o flow.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_record_rules_entry -I"$src" -c record_rules.c -o record_rules.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_ownership_entry -I"$src" -c ownership.c -o ownership.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_decimal_literal_entry -I"$src" -c decimal_literal.c -o decimal_literal.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_interpolation_entry -I"$src" -c interpolation.c -o interpolation.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_optional_rules_entry -I"$src" -c optional_rules.c -o optional_rules.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_module_rules_entry -I"$src" -c module_rules.c -o module_rules.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_handlers_entry -I"$src" -c handlers.c -o handlers.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_await_rules_entry -I"$src" -c await_rules.c -o await_rules.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_method_lookup_entry -I"$src" -c method_lookup.c -o method_lookup.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_imports_entry -I"$src" -c imports.c -o imports.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_method_body_entry -I"$src" -c method_body.c -o method_body.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_loops_entry -I"$src" -c loops.c -o loops.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_branches_entry -I"$src" -c branches.c -o branches.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_call_arguments_entry -I"$src" -c call_arguments.c -o call_arguments.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_signature_output_entry -I"$src" -c signature_output.c -o signature_output.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_function_headers_entry -I"$src" -c function_headers.c -o function_headers.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_header_scan_entry -I"$src" -c header_scan.c -o header_scan.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_single_declarations_entry -I"$src" -c single_declarations.c -o single_declarations.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_flag_binding_entry -I"$src" -c flag_binding.c -o flag_binding.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_local_headers_entry -I"$src" -c local_headers.c -o local_headers.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_declaration_probe_entry -I"$src" -c declaration_probe.c -o declaration_probe.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_collection_items_entry -I"$src" -c collection_items.c -o collection_items.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_collection_syntax_entry -I"$src" -c collection_syntax.c -o collection_syntax.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_container_types_entry -I"$src" -c container_types.c -o container_types.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_initializers_entry -I"$src" -c initializers.c -o initializers.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_selection_entry -I"$src" -c selection.c -o selection.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_conditions_entry -I"$src" -c conditions.c -o conditions.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_patterns_entry -I"$src" -c patterns.c -o patterns.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_call_checks_entry -I"$src" -c call_checks.c -o call_checks.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -Dvoiles_seed_entry=voiles_diagnostic_entry -I"$src" -c diagnostic.c -o diagnostic.o &&
        cc -std=c11 -O2 -Wall -Wextra -Werror -DVOILES_SIGNATURES -DVOILES_LOCAL_RULES -DVOILES_OPERATORS -DVOILES_STATEMENTS -DVOILES_FLOW -DVOILES_RECORD_RULES -DVOILES_OWNERSHIP -DVOILES_DECIMAL_LITERAL -DVOILES_INTERPOLATION -DVOILES_OPTIONAL_RULES -DVOILES_MODULE_RULES -DVOILES_HANDLERS -DVOILES_AWAIT_RULES -DVOILES_METHOD_LOOKUP -DVOILES_IMPORTS -DVOILES_METHOD_BODY -DVOILES_LOOPS -DVOILES_BRANCHES -DVOILES_CALL_ARGUMENTS -DVOILES_SIGNATURE_OUTPUT -DVOILES_FUNCTION_HEADERS -DVOILES_HEADER_SCAN -DVOILES_SINGLE_DECLARATIONS -DVOILES_FLAG_BINDING -DVOILES_LOCAL_HEADERS -DVOILES_DECLARATION_PROBE -DVOILES_COLLECTION_ITEMS -DVOILES_COLLECTION_SYNTAX -DVOILES_CONTAINER_TYPES -DVOILES_INITIALIZERS -DVOILES_SELECTION -DVOILES_CONDITIONS -DVOILES_PATTERNS -DVOILES_CALL_CHECKS -DVOILES_DIAGNOSTIC -DVOILES_BINDINGS -DVOILES_SINGLE_EXPR -DVOILES_BORROWS -DVOILES_SOURCE_POSITION -DVOILES_SEED_DIGITS "-DVOILES_VERSION=\"$version\"" -I"$src" compiler.c digits.c position.o utf8.o text_borrows.o collection_access.o signatures.o local_rules.o operators.o statements.o flow.o record_rules.o ownership.o decimal_literal.o interpolation.o optional_rules.o module_rules.o handlers.o await_rules.o method_lookup.o imports.o method_body.o loops.o branches.o call_arguments.o signature_output.o function_headers.o header_scan.o single_declarations.o flag_binding.o local_headers.o declaration_probe.o collection_items.o collection_syntax.o container_types.o initializers.o selection.o conditions.o patterns.o call_checks.o diagnostic.o bindings.o single_expr.o "$src/position_host.c" "$src/compiler_host.c" -o compiler)
}
cp "$work/2/parser.c" "$work/parser.c"
link_compiler "$work"
cp "$src/seed_runtime.h" "$work/seed_runtime.h"
"$work/compiler" build "$root/bootstrap/lexer/main.voil" -o "$work/lexer"
mkdir "$work/rebuilt"
rebuild() {
    unit=$1
    input=$2
    mode=$3
    "$work/lexer" "$input" --compact > "$work/$unit.tokens"
    "$work/compiler" "$mode" "$input" --tokens "$work/$unit.tokens" > "$work/rebuilt/$unit.c"
}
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
rebuild parser "$src/parser.voil" emit-c
rebuild compiler "$root/bootstrap/compiler.voil" emit-c
rebuild digits "$root/bootstrap/digits.voil" emit-digits-c
rebuild position "$src/position.voil" emit-c
rebuild utf8 "$src/utf8.voil" emit-c
rebuild text_borrows "$src/text_borrows.voil" emit-c
rebuild collection_access "$src/collection_access.voil" emit-c
rebuild signatures "$src/signatures.voil" emit-c
rebuild local_rules "$src/local_rules.voil" emit-c
rebuild operators "$src/operators.voil" emit-c
rebuild statements "$src/statements.voil" emit-c
rebuild flow "$src/flow.voil" emit-c
rebuild record_rules "$src/record_rules.voil" emit-c
rebuild ownership "$src/ownership.voil" emit-c
rebuild decimal_literal "$src/decimal_literal.voil" emit-c
rebuild interpolation "$src/interpolation.voil" emit-c
rebuild optional_rules "$src/optional_rules.voil" emit-c
rebuild module_rules "$src/module_rules.voil" emit-c
rebuild handlers "$src/handlers.voil" emit-c
rebuild await_rules "$src/await_rules.voil" emit-c
rebuild method_lookup "$src/method_lookup.voil" emit-c
rebuild imports "$src/imports.voil" emit-c
rebuild method_body "$src/method_body.voil" emit-c
rebuild loops "$src/loops.voil" emit-c
rebuild branches "$src/branches.voil" emit-c
rebuild call_arguments "$src/call_arguments.voil" emit-c
rebuild signature_output "$src/signature_output.voil" emit-c
rebuild function_headers "$src/function_headers.voil" emit-c
rebuild header_scan "$src/header_scan.voil" emit-c
rebuild single_declarations "$src/single_declarations.voil" emit-c
rebuild flag_binding "$src/flag_binding.voil" emit-c
rebuild local_headers "$src/local_headers.voil" emit-c
rebuild declaration_probe "$src/declaration_probe.voil" emit-c
rebuild collection_items "$src/collection_items.voil" emit-c
rebuild collection_syntax "$src/collection_syntax.voil" emit-c
rebuild container_types "$src/container_types.voil" emit-c
rebuild initializers "$src/initializers.voil" emit-c
rebuild selection "$src/selection.voil" emit-c
rebuild conditions "$src/conditions.voil" emit-c
rebuild patterns "$src/patterns.voil" emit-c
rebuild call_checks "$src/call_checks.voil" emit-c
rebuild diagnostic "$src/diagnostic.voil" emit-c
rebuild bindings "$src/bindings.voil" emit-c
rebuild single_expr "$src/single_expr.voil" emit-c
cmp "$work/signatures.c" "$work/rebuilt/signatures.c"
cmp "$work/local_rules.c" "$work/rebuilt/local_rules.c"
cmp "$work/operators.c" "$work/rebuilt/operators.c"
cmp "$work/statements.c" "$work/rebuilt/statements.c"
cmp "$work/flow.c" "$work/rebuilt/flow.c"
cmp "$work/record_rules.c" "$work/rebuilt/record_rules.c"
cmp "$work/ownership.c" "$work/rebuilt/ownership.c"
cmp "$work/decimal_literal.c" "$work/rebuilt/decimal_literal.c"
cmp "$work/interpolation.c" "$work/rebuilt/interpolation.c"
cmp "$work/optional_rules.c" "$work/rebuilt/optional_rules.c"
cmp "$work/module_rules.c" "$work/rebuilt/module_rules.c"
cmp "$work/handlers.c" "$work/rebuilt/handlers.c"
cmp "$work/await_rules.c" "$work/rebuilt/await_rules.c"
cmp "$work/method_lookup.c" "$work/rebuilt/method_lookup.c"
cmp "$work/imports.c" "$work/rebuilt/imports.c"
cmp "$work/method_body.c" "$work/rebuilt/method_body.c"
cmp "$work/loops.c" "$work/rebuilt/loops.c"
cmp "$work/branches.c" "$work/rebuilt/branches.c"
cmp "$work/call_arguments.c" "$work/rebuilt/call_arguments.c"
cmp "$work/signature_output.c" "$work/rebuilt/signature_output.c"
cmp "$work/function_headers.c" "$work/rebuilt/function_headers.c"
cmp "$work/header_scan.c" "$work/rebuilt/header_scan.c"
cmp "$work/single_declarations.c" "$work/rebuilt/single_declarations.c"
cmp "$work/flag_binding.c" "$work/rebuilt/flag_binding.c"
cmp "$work/local_headers.c" "$work/rebuilt/local_headers.c"
cmp "$work/declaration_probe.c" "$work/rebuilt/declaration_probe.c"
cmp "$work/collection_items.c" "$work/rebuilt/collection_items.c"
cmp "$work/collection_syntax.c" "$work/rebuilt/collection_syntax.c"
cmp "$work/container_types.c" "$work/rebuilt/container_types.c"
cmp "$work/initializers.c" "$work/rebuilt/initializers.c"
cmp "$work/selection.c" "$work/rebuilt/selection.c"
cmp "$work/conditions.c" "$work/rebuilt/conditions.c"
cmp "$work/patterns.c" "$work/rebuilt/patterns.c"
cmp "$work/call_checks.c" "$work/rebuilt/call_checks.c"
cmp "$work/diagnostic.c" "$work/rebuilt/diagnostic.c"
cmp "$work/bindings.c" "$work/rebuilt/bindings.c"
cmp "$work/single_expr.c" "$work/rebuilt/single_expr.c"
cmp "$work/text_borrows.c" "$work/rebuilt/text_borrows.c"
cmp "$work/collection_access.c" "$work/rebuilt/collection_access.c"
cmp "$work/utf8.c" "$work/rebuilt/utf8.c"
cmp "$work/position.c" "$work/rebuilt/position.c"
cmp "$work/digits.c" "$work/rebuilt/digits.c"
cmp "$work/parser.c" "$work/rebuilt/parser.c"
cmp "$work/compiler.c" "$work/rebuilt/compiler.c"
link_compiler "$work/rebuilt"
cmp "$work/compiler" "$work/rebuilt/compiler"
"$work/rebuilt/compiler" emit-rust "$root/bootstrap/compiler.voil" --tokens "$work/compiler.tokens" > "$work/from-compiler.rs"
"$previous" emit-rust "$root/bootstrap/compiler.voil" > "$work/from-seed.rs"
cmp "$work/from-compiler.rs" "$work/from-seed.rs"
cc -std=c11 -O2 -Wall -Wextra -Werror "$src/text_tables.c" -o "$work/text_tables"
"$work/text_tables" < "$root/src/grapheme_data.rs" > "$out/seed_tables.h"
cp "$root/src/struct_stage/native_os.c" "$root/src/struct_stage/native_collection.c" "$root/src/struct_stage/native_scalar.c" "$root/src/struct_stage/native_decimal.c" "$root/src/struct_stage/native_text.c" "$out/"
cp "$src/seed_runtime.h" "$out/seed_runtime.h"
mv "$work/rebuilt/compiler" "$out/compiler" || { rm -f -- "$out/seed_runtime.h"; exit 1; }
mv "$work/2/voiles" "$out/voiles" || { rm -f -- "$out/compiler" "$out/seed_runtime.h"; exit 1; }
mv "$work/lexer" "$out/lexer" || { rm -f -- "$out/voiles" "$out/compiler" "$out/seed_runtime.h"; exit 1; }
