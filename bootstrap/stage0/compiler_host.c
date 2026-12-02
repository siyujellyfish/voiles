/* 以原版 compiler.voil 的控制流程讀取種子子集。尚未移植的寫入操作一律失敗。 */
#include "seed_support.h"
#include "seed_runtime.h"
#define SEED_COMPILER_GRAMMAR
extern int64_t voiles_seed_entry(SeedMachine *);

static int64_t dispatch(void *context,const char *op,const char *arg) {
    (void)context;
    if(!strcmp(op,"at")) return at(arg);
    if(!strcmp(op,"at_end")) return at_end();
    if(!strcmp(op,"at_integer")) {space(); return digit(*cursor);}
    if(!strcmp(op,"at_call")) {
        space();
        if(!first(*cursor)) return 0;
        const char *saved=cursor;
        (void)name();
        int result=at("(");
        cursor=saved;
        return result;
    }
    if(!strncmp(op,"at_",3) || !strcmp(op,"is_bool_return") || !strcmp(op,"is_str_return")
       || !strcmp(op,"if_has_continuation")) return 0;
    if(!strcmp(op,"expect")) {expect(arg);return 0;}
    if(!strcmp(op,"emit")) {fputs(arg,out);return 0;}
    if(!strcmp(op,"module_import")) {
        if(host_imported) error("重複 import host");
        expect("host"); host_imported=1;
    } else if(!strcmp(op,"function") || !strcmp(op,"call")) {
        Span n=name();
        if(!strcmp(op,"function")) {
            if(contains(&functions,n)) error("重複函式");
            append(&functions,n);
        } else append(&calls,n);
        fputs("v_",out); write_span(n);
    } else if(!strcmp(op,"method")) {
        if(!host_imported) error("缺少 import host");
        Span n=name();
        int arity=host_arity(n);
        const char *saved=cursor;
        expect("("); space();
        if(arity ? *cursor!='"' : *cursor!=')') error("宿主實參不符");
        cursor=saved;
        fputs("s.",out); write_span(n);
    } else if(!strcmp(op,"literal")) {
        space();
        if(digit(*cursor)) atom();
        else string_literal();
    } else if(!strcmp(op,"return_start")) fputs("Ok(",out);
    else if(strcmp(op,"finish_names") && strcmp(op,"finish_function") && strcmp(op,"finish_call")
            && strcmp(op,"if_scope_start") && strcmp(op,"if_scope_else") && strcmp(op,"if_scope_finish"))
        error("初始編譯器宿主尚未支援此操作");
    return 0;
}

static void parse_program(void) {
    SeedMachine s={.host=dispatch};
    if(voiles_seed_entry(&s)!=0 || !at_end()) error("編譯器來源未完成解析");
}
#include "seed_driver.h"
