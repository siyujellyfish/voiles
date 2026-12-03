/* 以原版 compiler.voil 的控制流程讀取種子子集。尚未移植的寫入操作一律失敗。 */
#include "seed_support.h"
#include "seed_runtime.h"
#define SEED_COMPILER_GRAMMAR
extern int64_t voiles_seed_entry(SeedMachine *);

static Names bool_vars, bool_consts, bool_functions, bool_calls;
static int returns_bool;

static Span peek_word(void) {
    const char *saved=cursor;
    space();
    const char *start=cursor;
    if(first(*cursor)) while(word(*cursor)) ++cursor;
    Span result={start,(size_t)(cursor-start)};
    cursor=saved;
    return result;
}
static int bool_name(Span n) {
    return contains(&bool_vars,n) || contains(&bool_consts,n);
}
static int at_bool_binding(void) {
    const char *saved=cursor;
    int found;
    if(take("var") || take("const")) {
        (void)name();
        found=take(":") && at("bool");
    } else {
        found=bool_name(peek_word());
        if(found) { (void)name(); found=at("=") && !at("=="); }
    }
    cursor=saved;
    return found;
}
static void emit_bool_value(void) {
    if(take("true")) fputs("true",out);
    else if(take("false")) fputs("false",out);
    else {
        Span n=name();
        if(!bool_name(n)) error("需要已初始化的 bool 值");
        fputs("v_",out); write_span(n);
    }
}
static void bool_binding(void) {
    int mutable=take("var");
    int declaration=mutable || take("const");
    Span n=name();
    if(declaration) {
        if(bool_name(n) || contains(&locals,n)) error("重複區域名稱");
        expect(":"); expect("bool");
        fputs(mutable ? "let mut " : "let ",out);
    } else if(!contains(&bool_vars,n)) error("需要可變 bool");
    expect("="); fputs("v_",out); write_span(n); fputs(" = ",out);
    emit_bool_value(); fputs(";\n",out);
    if(declaration) append(mutable ? &bool_vars : &bool_consts,n);
}

static int64_t dispatch(void *context,const char *op,const char *arg) {
    (void)context;
    if(!strcmp(op,"at")) return at(arg);
    if(!strcmp(op,"at_end")) return at_end();
    static struct {size_t ints, vars, constants;} bases[192];
    static unsigned depth;
    if(!strcmp(op,"mark_bool_return")) {
        Span current=functions.items[functions.count-1];
        if(is(current,"main")) error("main 必須返回 int");
        append(&bool_functions,current);
        returns_bool=1;
        return 0;
    }
    if(!strcmp(op,"is_bool_return")) return returns_bool;
    if(!strcmp(op,"at_bool_group_or_call")) {
        Span n=peek_word();
        if(!n.n) return 0;
        const char *saved=cursor;
        cursor=n.p+n.n;
        int call=take("(") && take(")");
        space();
        int boolean=call && !strchr("+-*/<>=!",*cursor);
        cursor=saved;
        return boolean;
    }
    if(!strcmp(op,"bool_call")) {
        Span n=name();
        expect("("); expect(")");
        append(&bool_calls,n);
        fputs("{\nv_",out); write_span(n); fputs("(s, depth + 1)?\n}",out);
        return 0;
    }
    if(!strcmp(op,"at_simple_local")) return at_bool_binding();
    if(!strcmp(op,"simple_local")) {bool_binding();return 0;}
    if(!strcmp(op,"at_bool_value")) return at("true") || at("false") || bool_name(peek_word());
    if(!strcmp(op,"bool_value")) {emit_bool_value();return 0;}
    if(!strcmp(op,"at_int_local")) return at("var") || at("const");
    if(!strcmp(op,"int_local_start")) {begin_local();if(bool_name(pending_local)) error("重複區域名稱");return 0;}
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
    SeedMachine s={.host=dispatch};
    if(voiles_seed_entry(&s)!=0 || !at_end()) error("編譯器來源未完成解析");
    for(size_t i=0;i<bool_calls.count;i++)
        if(!contains(&bool_functions,bool_calls.items[i])) error("條件呼叫需要 bool 返回函式");
    for(size_t i=0;i<calls.count;i++)
        if(contains(&bool_functions,calls.items[i])) error("整數呼叫需要 int 返回函式");
    free(bool_functions.items); free(bool_calls.items);
    free(bool_vars.items); free(bool_consts.items);
}
#include "seed_driver.h"
