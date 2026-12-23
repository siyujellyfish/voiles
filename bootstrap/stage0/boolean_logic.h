#include "seed_machine.h"
extern int64_t voiles_boolean_logic_entry(SeedMachine *);
static inline void condition_tail(void);
static inline int at_boolean_group(void);

typedef enum {
    LOGIC_SCAN, LOGIC_PROBE, LOGIC_COMPARISON, LOGIC_CONDITION, LOGIC_FINISH,
    LOGIC_BOOL_BRANCH, LOGIC_INT_BRANCH, LOGIC_PREFIX, LOGIC_SUFFIX
} LogicMode;
typedef struct {
    LogicMode mode;
    int resume;
    size_t group_depth, negations;
    const char *op;
} LogicFrame;

static int logic_fact(LogicFrame *f,const char *key) {
    if(!strcmp(key,"scan")) return f->mode==LOGIC_SCAN;
    if(!strcmp(key,"resume")) return f->resume;
    if(!strcmp(key,"inside")) return f->group_depth!=0;
    if(!strcmp(key,"prefix")) return f->mode==LOGIC_PREFIX;
    if(!strcmp(key,"suffix")) return f->mode==LOGIC_SUFFIX;
    if(!strcmp(key,"odd")) return f->negations%2;
    if(!strcmp(key,"standalone_end")) { space(); return !strchr("+-*/<>!=",*cursor); }
    if(!strcmp(key,"probe")) return f->mode==LOGIC_PROBE;
    if(!strcmp(key,"comparison")) return f->mode==LOGIC_COMPARISON;
    if(!strcmp(key,"condition")) return f->mode==LOGIC_CONDITION;
    if(!strcmp(key,"finish")) return f->mode==LOGIC_FINISH;
    if(!strcmp(key,"boolean_branch")) return f->mode==LOGIC_BOOL_BRANCH;
    if(!strcmp(key,"valid")) return f->op!=NULL;
    if(!strcmp(key,"public")) return public_cli;
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"depth")) return (int)condition_depth;
    if(!strcmp(key,"decimal")) return decimal_operand();
    if(!strcmp(key,"record")) return record_operand("bool");
    if(!strcmp(key,"group")) return at_boolean_group();
    if(!strcmp(key,"local")) return bool_name(peek_word());
    if(!strcmp(key,"digit")) return digit(*cursor);
    if(!strcmp(key,"standalone")) {
        Span n=peek_word();
        if(!n.n) return 0;
        const char *saved=cursor;
        cursor=n.p+n.n;
        int standalone=at_boolean_group();
        space();
        standalone=standalone && !strchr("+-*/<>!=",*cursor);
        cursor=saved;
        return standalone;
    }
    abort();
}

static int64_t logic_host(void *context,const char *op,const char *key) {
    LogicFrame *f=context;
    if(!strcmp(op,"logic_fact")) return logic_fact(f,key);
    if(!strcmp(op,"logic_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"logic_write")) { fputs(key,out); return 0; }
    if(!strcmp(op,"logic_compare")) {
        if(!take(key)) return 0;
        /* Host arguments are static string literals in the generated unit. */
        f->op=key;
        if(rust) fprintf(out," %s ",key);
        return 1;
    }
    if(!strcmp(op,"logic_repeat")) {
        if(!key[0] || key[1]) abort();
        if(!f->negations) return 0;
        char *suffix=malloc(f->negations);
        if(!suffix) error("記憶體不足");
        memset(suffix,key[0],f->negations);
        fwrite(suffix,1,f->negations,out);
        free(suffix);
        return 0;
    }
    if(strcmp(op,"logic_step")) abort();
    if(!strcmp(key,"push")) { ++f->group_depth; return 0; }
    if(!strcmp(key,"pop")) { if(!f->group_depth) abort(); --f->group_depth; return 0; }
    if(!strcmp(key,"negation")) { ++f->negations; return 0; }
    if(!strcmp(key,"scan")) return scan_seed_symbol("字串尚未結束");
    if(!strcmp(key,"record")) record_scalar("bool");
    else if(!strcmp(key,"value")) emit_bool_value();
    else if(!strcmp(key,"call")) scalar_call(name(),1);
    else if(!strcmp(key,"nested")) {
        ++condition_depth;
        boolean_expression();
        --condition_depth;
    } else if(!strcmp(key,"decimal")) decimal_expression();
    else if(!strcmp(key,"reject")) reject_condition_type();
    else if(!strcmp(key,"left") || !strcmp(key,"right")) term_chain(key);
    else if(!strcmp(key,"compare")) fprintf(out,"part = left %s right;\n",f->op);
    else if(!strcmp(key,"clear")) condition_site=NULL;
    else if(!strcmp(key,"expression")) boolean_expression();
    else if(!strcmp(key,"direct")) fprintf(out,"if (left %s right) {\n",f->op);
    else if(!strcmp(key,"first")) fprintf(out,"int done=0, part=left %s right;\n",f->op);
    else if(!strcmp(key,"tail")) condition_tail();
    else abort();
    return 0;
}

static int run_logic(LogicFrame *frame) {
    SeedMachine machine={.context=frame,.host=logic_host};
    int *resume=frame->mode==LOGIC_SCAN || frame->mode==LOGIC_CONDITION || frame->mode==LOGIC_PREFIX ? &frame->resume : NULL;
    switch(run_source_unit(voiles_boolean_logic_entry,machine,resume,2)) {
        case 0: return 0;
        case 1: if(frame->mode==LOGIC_PROBE || frame->mode==LOGIC_SCAN) return 1; abort();
        case -1: value_failure("需要比較運算子"); break;
        case -2: error("種子條件巢狀過深"); break;
        case -3: error("缺少比較運算子"); break;
        case -4: error("缺少條件右括號"); break;
        default: abort();
    }
    return 0;
}

static inline int at_boolean_group(void) {
    const char *saved=cursor;
    int result=run_logic(&(LogicFrame){.mode=LOGIC_SCAN});
    cursor=saved;
    return result;
}
static inline int at_boolean_condition(void) {
    return run_logic(&(LogicFrame){.mode=LOGIC_PROBE});
}
static inline const char *read_comparison(void) {
    LogicFrame frame={.mode=LOGIC_COMPARISON};
    run_logic(&frame);
    return frame.op;
}
static inline size_t open_negations(void) {
    LogicFrame frame={.mode=LOGIC_PREFIX};
    run_logic(&frame);
    return frame.negations;
}
static inline void close_negations(size_t count) {
    run_logic(&(LogicFrame){.mode=LOGIC_SUFFIX,.negations=count});
}
static inline void condition_operand(void) {
    run_logic(&(LogicFrame){.mode=LOGIC_CONDITION});
}
static inline void end_condition(void) {
    run_logic(&(LogicFrame){.mode=LOGIC_FINISH});
}
static inline void boolean_branch(void) {
    run_logic(&(LogicFrame){.mode=LOGIC_BOOL_BRANCH});
}
static inline void branch(void) {
    run_logic(&(LogicFrame){.mode=LOGIC_INT_BRANCH,.op=nesting?comparison_op[nesting-1]:NULL});
}
