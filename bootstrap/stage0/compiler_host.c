/* 以原版 compiler.voil 的控制流程讀取種子子集。尚未移植的寫入操作一律失敗。 */
#define _XOPEN_SOURCE 700
#define VOILES_SOURCE_DRIVER
#include "seed_support.h"
#include "native_build.h"
#include "seed_runtime.h"
#include "parser_host.h"


static int returns_bool;

/* 每個仍在解析的運算元只記一筆括號數。相鄰 not 由布林單元一次讀完。 */
typedef struct {
    size_t counts[192];
    unsigned depth;
    int phase;
    const char *sequence;
    unsigned nesting;
} CompilerFrame;

static int64_t dispatch(void *context,const char *op,const char *arg) {
    CompilerFrame *pending=context;
    if(!strcmp(op,"parser_phase")) return pending->phase;
    if(!strcmp(op,"native_target")) return !rust;
    if(!strcmp(op,"sequence_is")) return pending->sequence && !strcmp(pending->sequence,arg);
    if(!strcmp(op,"local_run") || !strcmp(op,"sequence")) {
        int resume=0;
        if(pending->nesting>=192) error("自舉序列巢狀過深");
        CompilerFrame frame={.phase=arg ? 3 : 2,.sequence=arg,.nesting=pending->nesting+1};
        SeedMachine local={.host=dispatch,.context=&frame};
        if(run_source_unit(voiles_seed_entry,local,&resume,1) || frame.depth) abort();
        return 0;
    }
    if(!rust) {
        if(!strcmp(op,"native_action")) {
            char action[64];
            if(!arg || snprintf(action,sizeof action,"seed_%s",arg)>=(int)sizeof action)
                error("未知原生發射動作");
            return parser_dispatch(&pending->phase,action,NULL);
        }
        if(!strcmp(op,"native_term")) { term_chain(arg); return 0; }
        if(!strcmp(op,"native_add")) { additive_term(arg); return 0; }
        return parser_dispatch(&pending->phase,op,arg);
    }
    if(!strcmp(op,"open_negations")) {
        if(pending->depth>=192 || !at("not")) error("否定前綴邊界無效");
        pending->counts[pending->depth++]=open_negations();
        return 0;
    }
    if(!strcmp(op,"close_negations")) {
        if(!pending->depth) error("否定前綴邊界無效");
        close_negations(pending->counts[--pending->depth]);
        return 0;
    }
    if(!strcmp(op,"at")) return at(arg);
    if(!strcmp(op,"at_end")) return at_end();
    static struct {size_t ints, vars, constants;} bases[192];
    static unsigned depth;
    if(!strcmp(op,"mark_bool_return")) {
        Span current=functions.items[functions.count-1];
        if(is(current,"main")) error("main 必須返回 int");
        append(&seed_bool_functions,current);
        returns_bool=1;
        return 0;
    }
    if(!strcmp(op,"is_bool_return")) return returns_bool;
    if(!strcmp(op,"at_bool_group_or_call")) {
        if(at("(")) return at_boolean_group();
        Span n=peek_word();
        if(!n.n) return 0;
        const char *saved=cursor;
        cursor=n.p+n.n;
        int boolean=at_boolean_group();
        cursor=saved;
        return boolean;
    }
    if(!strcmp(op,"bool_call")) {
        scalar_call(name(),1);
        return 0;
    }
    if(!strcmp(op,"at_typed_int_call")) return 1;
    if(!strcmp(op,"typed_int_call")) { scalar_call(name(),0); return 0; }
    if(!strcmp(op,"parameter")) {
        Span current=functions.items[functions.count-1];
        if(is(current,"main") || locals.count) error("種子函式只接受單一 int 參數，main 無參數");
        Span n=name(); append(&locals,n); append(&unary_functions,current); append(&parameter_types,(Span){0});
        fputs("v_",out); write_span(n); return 0;
    }
    if(!strcmp(op,"parameter_type")) { expect("int"); fputs(": i64",out); return 0; }
    if(!strcmp(op,"at_simple_local")) return at_bool_binding();
    if(!strcmp(op,"simple_local")) {bool_binding();return 0;}
    if(!strcmp(op,"at_bool_value")) return at("true") || at("false") || bool_name(peek_word());
    if(!strcmp(op,"bool_value")) {emit_bool_value();return 0;}
    if(!strcmp(op,"at_int_local")) return at("var") || at("const");
    if(!strcmp(op,"int_local_start")) {begin_local();return 0;}
    if(!strcmp(op,"int_local_finish")) {end_local();return 0;}
    if(!strcmp(op,"value")) {local_value(name());return 0;}
    if(!strcmp(op,"if_scope_start")) {
        if(depth>=192) error("種子分支過深");
        bases[depth].ints=locals.count; bases[depth].vars=bool_vars.count;
        bases[depth++].constants=bool_consts.count; return 0;
    }
    if(!strcmp(op,"if_scope_else") || !strcmp(op,"if_scope_finish")) {
        if(!depth) error("分支缺少作用域");
        locals.count=bases[depth-1].ints; bool_vars.count=bases[depth-1].vars;
        bool_consts.count=bases[depth-1].constants;
        if(!strcmp(op,"if_scope_finish")) --depth;
        return 0;
    }
    if(!strcmp(op,"finish_function")) {returns_bool=0;locals.count=bool_vars.count=bool_consts.count=0;return 0;}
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
    if(!strncmp(op,"at_",3) || !strcmp(op,"is_str_return")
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
    else if(strcmp(op,"finish_names") && strcmp(op,"finish_call"))
        error("初始編譯器宿主尚未支援此操作");
    return 0;
}

static void parse_program(void) {
    CompilerFrame pending={0};
    SeedMachine s={.host=dispatch,.context=&pending};
    int64_t status=run_source_unit(voiles_seed_entry,s,&pending.phase,1);
    if(status!=0 || pending.depth || !at_end()) error("編譯器來源未完成解析");
}
#include "seed_driver.h"
