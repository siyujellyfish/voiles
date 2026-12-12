/* 僅供首代建置；後續解析器由 parser.voil 產生。 */
#include "seed_support.h"

static void sum(const char *slot) {
    term(slot);
    while(at("+") || at("-")) additive_term(slot);
}
static void body(void) {
    begin_body();
    while(at_bool_binding() || at("var") || at("const") || at_native_statement()) {
        if(!rust) { native_simple(); continue; }
        if(at_text_binding()) text_binding(); else if(at_decimal_binding()) decimal_binding();
        else if(at_record_binding()) record_binding();
        else if(at_bool_binding()) bool_binding();
        else { begin_local(); sum("init"); end_local(); }
    }
    if(!rust && at("match")) { if(!native_match()) error("match 缺少返回"); }
    else if(!rust && at("with")) { if(!native_with()) error("元素借用區塊缺少返回"); }
    else if(!rust && at("try")) { if(!native_try()) error("例外處理缺少回傳"); }
    else if(at("return")) {
        begin_return();
        if(seed_returns_bool) boolean_result(); else sum("result");
        end_return();
    } else {
        begin_if();
        if(at_boolean_condition()) boolean_branch();
        else { sum("left"); comparison(); sum("right"); branch(); }
        body(); alternative(); body(); close_block();
    }
    end_body();
}
static void parse_program(void) {
    if(at("import")) import_host();
    while(!at_end()) {
        if(at("var") || at("const")) { single_global(); continue; }
        if(at("struct")) { seed_record(); continue; }
        begin_function(); body(); close_block();
    }
}
#include "seed_driver.h"
