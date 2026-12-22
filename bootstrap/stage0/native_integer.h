/* Emit each operand in a separate statement to preserve source evaluation
   order even when it calls a host operation with side effects. */
static void native_sum(unsigned depth);

/* Keep the fault site on the operator, not on the entry file or the last
   nested argument. Host bootstrapping deliberately retains its old ABI. */
static void emit_arithmetic_site(const char *position) {
    if(host_imported || public_cli) return;
    SitePosition site=emitted_position(position);
    const char *base=strrchr(file,'/');
    fputs("seed_site=\"",out);
    emit_site_path(out,base ? base+1 : file);
    fprintf(out,":%zu:%zu\";\n",site.line,site.column);
}

static int take_minimum(void) {
#ifdef VOILES_SEED_DIGITS
    if(public_integer_input()) {
        space();
        const char *saved=cursor;
        if(digit(*cursor) && public_integer_magnitude((uint64_t)INT64_MAX+1)==(uint64_t)INT64_MAX+1) {
            if(at("**")) error("冪次底數超出整數上限");
            return 1;
        }
        cursor=saved;
    }
#endif
    if(take("9223372036854775808")) {
        if(at("**")) error("冪次底數超出整數上限");
        return 1;
    }
    return 0;
}

#ifndef VOILES_OPERATORS
static void native_factor(unsigned depth) {
    if(depth>=128) error("整數運算巢狀過深");
    space(); const char *position=cursor;
    if(take("-")) {
        if(take_minimum()) {
            fprintf(out,"int64_t operand_%u = INT64_MIN;\n",depth);
        } else {
            native_factor(depth+1);
            emit_arithmetic_site(position);
            fprintf(out,"int64_t operand_%u = seed_sub(0,operand_%u);\n",depth,depth+1);
        }
        return;
    }
    if(take("(")) {
        native_sum(depth+1);
        expect(")");
        fprintf(out,"int64_t operand_%u = operand_%u;\n",depth,depth+1);
    } else {
        fprintf(out,"int64_t operand_%u = ",depth);
        atom();
        fputs(";\n",out);
    }
    space(); position=cursor;
    if(take("**")) {
        fputs("{\n",out);
        native_factor(depth+1);
        emit_arithmetic_site(position);
        fprintf(out,"operand_%u = seed_pow(operand_%u,operand_%u); }\n",depth,depth,depth+1);
    }
}

static void native_product(unsigned depth) {
    native_factor(depth);
    for(;;) {
        space(); const char *position=cursor;
        const char *op;
        if(take("*")) op="mul";
        else if(take("//")) op="floor_div";
        else if(take("/")) op="div";
        else if(take("%")) op="mod";
        else break;
        fputs("{\n",out);
        native_factor(depth+1);
        emit_arithmetic_site(position);
        fprintf(out,"operand_%u = seed_%s(operand_%u,operand_%u); }\n",
                depth,op,depth,depth+1);
    }
}

static void native_sum(unsigned depth) {
    native_product(depth);
    while(at("+") || at("-")) {
        space(); const char *position=cursor;
        int subtract=take("-");
        if(!subtract) expect("+");
        fputs("{\n",out);
        native_product(depth+1);
        emit_arithmetic_site(position);
        fprintf(out,"operand_%u = seed_%s(operand_%u,operand_%u); }\n",
                depth,subtract?"sub":"add",depth,depth+1);
    }
}

#else
static void parse_operators(const char *mode,unsigned depth);
static void native_factor(unsigned depth) {
    if(depth>=128) error("整數運算巢狀過深");
    parse_operators("factor",depth);
}

#include "seed_runtime.h"
extern int64_t voiles_operators_entry(SeedMachine *);
static inline void condition_operand(void);
static void native_product(unsigned depth);
typedef struct { const char *mode, *position, *operation, *local; unsigned depth; int resume; } OperatorFrame;

static int64_t operator_host(void *context,const char *op,const char *arg) {
    OperatorFrame *frame=context;
    unsigned depth=frame->depth;
    if(!strcmp(op,"emit")) { fputs(arg,out); return 0; }
    if(!strcmp(op,"operator_mode")) {
        if(!strcmp(arg,"rust")) return rust;
        if(!strcmp(arg,"resume")) return frame->resume;
        return !strcmp(frame->mode,arg);
    }
    if(!strcmp(op,"operator_take")) {
        const char *saved=cursor;
        space();
        frame->position=cursor;
        if(take(arg)) return 1;
        if(strcmp(frame->mode,"product") && strcmp(frame->mode,"factor")) cursor=saved;
        return 0;
    }
    if(!strcmp(op,"factor_action")) {
        if(!strcmp(arg,"minimum")) return take_minimum();
        if(!strcmp(arg,"sum")) native_sum(depth+1);
        else if(!strcmp(arg,"close_group")) expect(")");
        else if(!strcmp(arg,"site")) emit_arithmetic_site(frame->position);
        else if(!strcmp(arg,"slot")) fprintf(out,"%u",depth);
        else if(!strcmp(arg,"next_slot")) fprintf(out,"%u",depth+1);
        else if(!strcmp(arg,"local") && frame->local) fputs(frame->local,out);
        else if(!strcmp(arg,"operation") && frame->operation) fputs(frame->operation,out);
        else abort();
        return 0;
    }
    if(!strcmp(op,"operator_operand")) {
        if(!strcmp(arg,"factor")) native_factor(depth);
        else if(!strcmp(arg,"next_factor")) native_factor(depth+1);
        else if(!strcmp(arg,"product")) native_product(depth);
        else if(!strcmp(arg,"next_product")) native_product(depth+1);
        else if(!strcmp(arg,"condition")) condition_operand();
        else if(!strcmp(arg,"atom")) atom();
        else abort();
        return 0;
    }
    if(!strcmp(op,"operator_open")) {
        if(frame->operation) abort();
        frame->operation=arg;
        return 1;
    }
    if(strcmp(op,"operator_close") || !frame->operation) abort();
    frame->operation=NULL;
    return 0;
}
static void drive_operators(OperatorFrame frame) {
    SeedMachine machine={.host=operator_host,.context=&frame};
    int *resume=!strcmp(frame.mode,"factor") ? NULL : &frame.resume;
    if(run_source_unit(voiles_operators_entry,machine,resume,2) || frame.operation) abort();
}
static void parse_operators(const char *mode,unsigned depth) {
    drive_operators((OperatorFrame){.mode=mode,.depth=depth});
}
static void native_product(unsigned depth) { parse_operators("product",depth); }
static void native_sum(unsigned depth) { parse_operators("sum",depth); }
#endif

/* Only the return production accepts a compound assignment. */
#ifdef VOILES_ASSIGNMENTS
static int compound_return(void);
#else
static int compound_return(void) {
    Span target=peek_word();
    if(host_imported || !target.n) return 0;
    const char *saved=cursor;
    cursor=target.p+target.n;
    space();
    const char *operation=cursor;
    if(!take("+=")) { cursor=saved; return 0; }
    diagnostic.role=VALUE_EFFECT;
    require_initialized(target);
    if(!reading_imported_entry && contains(&shared_ints,target) && !contains(&locals,target) && !bool_name(target)) {
        fputs("int64_t previous=shared_",out); write_span(target); fputs(";\n",out);
        native_sum(0); emit_arithmetic_site(operation);
        fputs("operand_0=seed_add(previous,operand_0); shared_",out); write_span(target);
        fputs("=operand_0;\n",out);
        return 1;
    }
    size_t slot=local_index(target);
    if(!writable_slot(slot) || text_name(target) || decimal_name(target) ||
       optional_int_name(target) || collection_kind(target) || local_record_type(locals.items[slot]).n)
        value_failure("加法賦值需要可變 int");
    fprintf(out,"int64_t previous=local_%zu;\n",slot);
    native_sum(0);
    emit_arithmetic_site(operation);
    fprintf(out,"local_%zu=seed_add(previous,operand_0); operand_0=local_%zu;\n",slot,slot);
    return 1;
}
#endif
