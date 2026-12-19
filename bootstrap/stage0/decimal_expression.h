#include "seed_runtime.h"
extern int64_t voiles_decimal_expression_entry(SeedMachine *);

typedef enum { REAL_PROBE, REAL_ATOM, REAL_PRODUCT, REAL_EXPRESSION, REAL_SIGNATURE } RealMode;
typedef struct {
    RealMode mode;
    int resume;
    Span name, function, first;
} RealFrame;
static int run_real(RealFrame frame);

/* 探測不提交全域游標，長整數前綴也不耗盡單次機器預算。 */
typedef struct { const char *next; size_t budget; } FractionProbe;
static int64_t fraction_host(void *context,const char *op,const char *key) {
    FractionProbe *q=context;
    if(strcmp(op,"real_fact")) abort();
    if(!strcmp(key,"fraction_probe")) return 1;
    if(!strcmp(key,"fraction_next")) {
        if(!q->budget || !digit(*q->next)) return 0;
        --q->budget;
        return 1;
    }
    if(!strcmp(key,"fraction_advance")) { ++q->next; return 0; }
    if(!strcmp(key,"fraction_more")) return digit(*q->next);
    if(!strcmp(key,"fraction_end")) return *q->next=='.' && digit(q->next[1]);
    abort();
}
static int probe_fraction(void) {
    FractionProbe q={.next=cursor};
    for(;;) {
        const char *before=q.next;
        q.budget=2048;
        SeedMachine machine={.context=&q,.host=fraction_host};
        int64_t result=voiles_decimal_expression_entry(&machine);
        if(result==0 || result==1) return (int)result;
        if(result!=2 || q.budget || q.next<=before) abort();
    }
}

static int real_fact(RealFrame *f,const char *key) {
    if(!strcmp(key,"fraction_probe")) return 0;
    if(!strcmp(key,"resume")) return f->resume;
    if(!strcmp(key,"probe")) return f->mode==REAL_PROBE;
    if(!strcmp(key,"signature")) return f->mode==REAL_SIGNATURE;
    if(!strcmp(key,"atom")) return f->mode==REAL_ATOM;
    if(!strcmp(key,"product")) return f->mode==REAL_PRODUCT;
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"depth")) return (int)decimal_depth;
    if(!strcmp(key,"digit")) return digit(*cursor);
    if(!strcmp(key,"fraction")) return probe_fraction();
    if(!strcmp(key,"float")) return is(f->name,"float");
    if(!strcmp(key,"local")) return decimal_name(f->name);
    if(!strcmp(key,"function")) return contains(&decimal_functions,f->name);
    if(!strcmp(key,"field")) return record_operand("float");
    if(!strcmp(key,"shadowed")) return qualified_module.n && is(qualified_module,"float");
    if(!strcmp(key,"duplicate")) return same(f->first,f->name);
    abort();
}

static int64_t real_host(void *context,const char *op,const char *key) {
    RealFrame *f=context;
    if(!strcmp(op,"real_fact")) return real_fact(f,key);
    if(!strcmp(op,"real_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"real_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"real_step")) abort();
    if(!strcmp(key,"atom")) {
        ++decimal_depth;
        run_real((RealFrame){.mode=REAL_ATOM});
        --decimal_depth;
    } else if(!strcmp(key,"expression")) run_real((RealFrame){.mode=REAL_EXPRESSION});
    else if(!strcmp(key,"product")) run_real((RealFrame){.mode=REAL_PRODUCT});
    else if(!strcmp(key,"runtime")) uses_decimal=1;
    else if(!strcmp(key,"peek")) { space(); f->name=peek_word(); }
    else if(!strcmp(key,"literal")) decimal_literal();
    else if(!strcmp(key,"field")) record_scalar("float");
    else if(!strcmp(key,"name")) f->name=name();
    else if(!strcmp(key,"initialized")) require_initialized(f->name);
    else if(!strcmp(key,"local")) fprintf(out,"local_%zu",local_index(f->name));
    else if(!strcmp(key,"symbol")) write_span(f->name);
    else if(!strcmp(key,"function")) write_span(f->function);
    else if(!strcmp(key,"register")) append(&decimal_functions,f->function);
    else if(!strcmp(key,"first") || !strcmp(key,"second")) {
        Span parameter=!strcmp(key,"first") ? f->first : f->name;
        append(&locals,parameter);
        append(&decimal_locals,parameter);
    } else if(!strcmp(key,"result")) { decimal_result=1; seed_returns_bool=0; }
    else abort();
    return 0;
}

/* A fresh machine for each nested parse keeps the source depth limit
   independent of the helper's own call depth. */
static int run_real(RealFrame frame) {
    SeedMachine machine={.context=&frame,.host=real_host};
    int *resume=frame.mode==REAL_ATOM || frame.mode==REAL_SIGNATURE ? NULL : &frame.resume;
    switch(run_source_unit(voiles_decimal_expression_entry,machine,resume,2)) {
        case 0: return 0;
        case 1: if(frame.mode==REAL_PROBE) return 1; abort();
        case -1: error("十進位運算巢狀過深"); break;
        case -2: value_failure("靜態錯誤: 模組名稱遮蔽了 float 特殊值"); break;
        case -3: error("需要 float 運算元"); break;
        case -4: error("重複參數"); break;
        default: abort();
    }
    return 0;
}
static int decimal_operand(void) {
    const char *saved=cursor;
    int result=run_real((RealFrame){.mode=REAL_PROBE});
    cursor=saved;
    return result;
}
static void decimal_expression(void) {
    run_real((RealFrame){.mode=REAL_EXPRESSION});
}
static void decimal_signature(Span fn,Span first_parameter) {
    run_real((RealFrame){.mode=REAL_SIGNATURE,.function=fn,.first=first_parameter});
}
