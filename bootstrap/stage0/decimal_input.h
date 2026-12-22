/* 後代由 decimal_literal.voil 完成常值捨入，初代沿用原生後端。 */
static const char *decimal_start;
static void decimal_overflow(void) {
    if(program_diagnostics && !single_source_io) {
        cursor=decimal_start;
        error("語法錯誤: decimal64 常值超出有限數值範圍");
    }
    error("十進位常值溢位");
}
#ifndef VOILES_DECIMAL_LITERAL
#define raise_fault(site,kind) ((void)(site),decimal_overflow(),INT64_C(0))
#include "../../src/struct_stage/native_decimal.c"
#undef raise_fault
#endif

static Names decimal_functions, decimal_locals;
static int decimal_result, uses_decimal;
static unsigned decimal_depth;

static int decimal_name(Span n) {
    return local_in(&decimal_locals,n);
}

#ifdef VOILES_DECIMAL_LITERAL
#include "scan_unit.h"
extern int64_t voiles_decimal_literal_entry(SeedMachine *);
/* point 是第一個非零位相對小數點的位置。尾端不足一位時以 0 補齊。 */
typedef struct { const char *next, *end; int64_t point; } DecimalInput;
typedef struct {
    const char *first;
    size_t budget;
    int mode;
} DecimalScan;

static int64_t decimal_scan_fact(void *context,const char *op,const char *key) {
    DecimalScan *q=context;
    if(strcmp(op,"decimal_fact")) abort();
    if(!strcmp(key,"mode")) return q->mode;
    if(!strcmp(key,"scan_next")) {
        int step=scan_step(&q->budget,digit(*cursor));
        return step==1 ? *cursor-'0' : step ? step : -1;
    }
    if(!strcmp(key,"has_first")) return q->first!=NULL;
    if(!strcmp(key,"first")) q->first=cursor;
    else if(!strcmp(key,"advance")) ++cursor;
    else if(!strcmp(key,"integer_length")) return cursor-decimal_start;
    else abort();
    return 0;
}

/* 不限制小數長度；每段保持首個非零位，整數溢位仍在原始位置拒絕。 */
static void decimal_scan_digits(DecimalScan *q,int mode) {
    q->mode=mode;
    SeedMachine machine={.context=q,.host=decimal_scan_fact};
    int64_t result=run_scan_unit(voiles_decimal_literal_entry,machine,&q->budget,&cursor,SCAN_MORE,0);
    if(result==-1) decimal_overflow();
    if(result) abort();
}

typedef struct { const char *next, *end; size_t budget; } DecimalTail;
static int64_t decimal_tail_fact(void *context,const char *op,const char *key) {
    DecimalTail *q=context;
    if(strcmp(op,"decimal_fact")) abort();
    if(!strcmp(key,"mode")) return 3;
    if(!strcmp(key,"tail_next")) {
        int byte=scan_byte(&q->budget,q->next,q->end);
        if(byte>=0) ++q->next;
        return byte;
    }
    abort();
}
static int decimal_sticky(const DecimalInput *input) {
    if(input->next==input->end) return 0;
    DecimalTail q={.next=input->next,.end=input->end};
    SeedMachine machine={.context=&q,.host=decimal_tail_fact};
    int64_t result=run_scan_unit(voiles_decimal_literal_entry,machine,&q.budget,&q.next,SCAN_MORE,0);
    if(result==1) return 1;
    if(result || q.next!=q.end) abort();
    return 0;
}
static int64_t decimal_fact(void *context,const char *op,const char *key) {
    DecimalInput *input=context;
    if(strcmp(op,"decimal_fact")) abort();
    if(!strcmp(key,"mode")) return 0;
    if(!strcmp(key,"point")) return input->point;
    if(!strcmp(key,"zero")) return input->next==input->end;
    if(!strcmp(key,"digit")) {
        if(input->next<input->end && *input->next=='.') ++input->next;
        return input->next<input->end ? *input->next++-'0' : 0;
    }
    if(!strcmp(key,"sticky")) return decimal_sticky(input);
    abort();
}
#endif

static int64_t decimal_literal_value(void) {
    space();
    decimal_start=cursor;
    if(!digit(*cursor)) error("需要十進位常值");
    if(*cursor=='0' && digit(cursor[1])) error("十進位常值不可含多餘前導零");
#ifdef VOILES_DECIMAL_LITERAL
    /* 初代保留 17 位，額外位數超出 385 時即在該位之後報錯。 */
    DecimalScan scan={0};
    decimal_scan_digits(&scan,1);
    const char *point=cursor;
    if(*cursor!='.' || !digit(cursor[1])) value_failure("float 需要小數部分");
    ++cursor;
    decimal_scan_digits(&scan,2);
    const char *first=scan.first ? scan.first : cursor;
    DecimalInput input={first,cursor,point-first+(first>point)};
    SeedMachine machine={.context=&input,.host=decimal_fact};
    int64_t result=voiles_decimal_literal_entry(&machine);
    if(result<0) decimal_overflow();
    return result;
#else
    DecimalMagnitude coeff=0;
    int significant=0, sticky=0, exponent=0;
    for(int fraction=0;fraction<=1;fraction++) {
        if(fraction && (*cursor!='.' || !digit(cursor[1]))) value_failure("float 需要小數部分");
        if(fraction) ++cursor;
        while(digit(*cursor)) {
            int d=*cursor++-'0';
            if(fraction && exponent> -1000) --exponent;
            if(!significant && !d) continue;
            if(significant<17) {
                coeff=coeff*10+d;
                ++significant;
            } else {
                sticky|=d!=0;
                if(++exponent>385) decimal_overflow();
            }
        }
    }
    return decimal_round(coeff,exponent,sticky,0,"");
#endif
}

static void decimal_literal(void) {
    fprintf(out,"INT64_C(%" PRId64 ")",decimal_literal_value());
}

#ifdef VOILES_DECIMAL_EXPRESSION
#include "decimal_expression.h"
#else
static int decimal_operand(void) {
    if(rust) return 0;
    const char *saved=cursor;
    while(take("-")) {}
    space();
    Span n=peek_word();
    int found=is(n,"float") || decimal_name(n) || contains(&decimal_functions,n) || record_operand("float");
    if(digit(*cursor)) {
        while(digit(*cursor)) ++cursor;
        found=*cursor=='.' && digit(cursor[1]);
    }
    cursor=saved;
    return found;
}

static void decimal_expression(void);
static void decimal_atom(void) {
    if(++decimal_depth>128) error("十進位運算巢狀過深");
    if(take("-")) {
        fputs("decimal_negate(",out);
        decimal_atom();
        fputs(")",out);
    } else if(take("(")) {
        decimal_expression(); expect(")");
    } else if(take("float")) {
        if(is_qualifier((Span){"float",5})) value_failure("靜態錯誤: 模組名稱遮蔽了 float 特殊值");
        expect(".");
        if(take("nan")) fputs("DEC_NAN",out);
        else { expect("infinity"); fputs("DEC_INF",out); }
        expect("("); expect(")");
    } else if(digit(*cursor)) decimal_literal();
    else if(record_operand("float")) { record_scalar("float");
    } else {
        Span n=name();
        require_initialized(n);
        if(decimal_name(n)) fprintf(out,"local_%zu",local_index(n));
        else {
            if(!contains(&decimal_functions,n)) error("需要 float 運算元");
            expect("(");
            fputs("({ int64_t left=",out);
            decimal_expression(); expect(","); fputs("; int64_t right=",out);
            decimal_expression(); expect(")"); fputs("; ",out);
            if(!host_imported) fputs("SEED_CHECK(",out);
            fputs("v_",out); write_span(n); fputs("(s,depth+1,left,right)",out);
            if(!host_imported) fputs(")",out);
            fputs("; })",out);
        }
    }
    --decimal_depth;
}

static void decimal_product(void) {
    fputs("({ int64_t product=",out);
    decimal_atom();
    while(at("*") || at("/")) {
        space();
        char op=*cursor++;
        fprintf(out,"; product=decimal_math(product,'%c',",op);
        decimal_atom();
        fputs(",__FILE__)",out);
    }
    fputs("; product; })",out);
}

static void decimal_expression(void) {
    uses_decimal=1;
    fputs("({ int64_t sum=",out);
    decimal_product();
    while(at("+") || at("-")) {
        space();
        char op=*cursor++;
        fprintf(out,"; sum=decimal_math(sum,'%c',",op);
        decimal_product();
        fputs(",__FILE__)",out);
    }
    fputs("; sum; })",out);
}

static void decimal_signature(Span fn,Span first_parameter) {
    expect(",");
    Span second=name();
    if(same(first_parameter,second)) error("重複參數");
    expect(":"); expect("float"); expect(")"); expect("->"); expect("float");
    append(&decimal_functions,fn);
    append(&locals,first_parameter); append(&decimal_locals,first_parameter);
    append(&locals,second); append(&decimal_locals,second);
    decimal_result=1;
    seed_returns_bool=0;
    fputs("static int64_t v_",out); write_span(fn);
    fputs("(SeedMachine *s,unsigned depth,int64_t local_0,int64_t local_1) {\nseed_enter(s,depth);\n",out);
}
#endif

static int at_decimal_binding(void) {
    return !rust && declaration_probe()==DECL_FLOAT;
}

static void decimal_binding(void) {
    diagnostic.role=VALUE_DECIMAL;
#ifdef VOILES_LOCAL_HEADERS
    LocalHeader h={.kind=DECL_FLOAT};
    int mutable=local_header(&h)==2;
    Span n=h.n;
    if(mutable) append(&mutable_slots,n);
#else
    int mutable=take("var");
    if(!mutable) expect("const");
    Span n=name();
    if(mutable) append(&mutable_slots,n);
    if(!local_allowed(DECLARE_UNIQUE,n)) error("重複區域名稱");
    expect(":"); expect("float"); expect("=");
#endif
    fprintf(out,"int64_t local_%zu=",locals.count);
    decimal_expression();
    fputs(";\n",out);
    append(&locals,n);
    append(&decimal_locals,n);
}
