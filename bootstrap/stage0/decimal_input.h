/* Decimal literals keep one guard digit and a sticky bit. The final rounding
   is shared with the public native backend, including the subnormal range. */
#define raise_fault(site,kind) ((void)(site),error("十進位常值溢位"),INT64_C(0))
#include "../../src/struct_stage/native_decimal.c"
#undef raise_fault

static Names decimal_functions, decimal_locals;
static int decimal_result, uses_decimal;
static unsigned decimal_depth;

static int decimal_name(Span n) {
    for(size_t i=0;i<locals.count;i++)
        if(same(locals.items[i],n))
            for(size_t j=0;j<decimal_locals.count;j++)
                if(decimal_locals.items[j].p==locals.items[i].p) return 1;
    return 0;
}

static int record_decimal_field(void) {
    if(rust) return 0;
    Span n=peek_word();
    if(!contains(&locals,n)) return 0;
    size_t id=local_index(n);
    SeedRecord *r=record_type(local_record_type(locals.items[id]));
    if(!r) return 0;
    const char *saved=cursor;
    cursor=n.p+n.n;
    int found=take(".") && contains(&r->decimal_fields,peek_word());
    cursor=saved;
    return found;
}

static int decimal_operand(void) {
    if(rust) return 0;
    const char *saved=cursor;
    while(take("-")) {}
    space();
    Span n=peek_word();
    int found=is(n,"float") || decimal_name(n) || contains(&decimal_functions,n) || record_decimal_field();
    if(digit(*cursor)) {
        while(digit(*cursor)) ++cursor;
        found=*cursor=='.' && digit(cursor[1]);
    }
    cursor=saved;
    return found;
}

static int64_t decimal_literal_value(void) {
    DecimalMagnitude coeff=0;
    int significant=0, sticky=0, exponent=0;
    space();
    if(!digit(*cursor)) error("需要十進位常值");
    if(*cursor=='0' && digit(cursor[1])) error("十進位常值不可含多餘前導零");
    for(int fraction=0;fraction<=1;fraction++) {
        if(fraction && (*cursor!='.' || !digit(cursor[1]))) error("float 需要小數部分");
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
                if(++exponent>385) error("十進位常值溢位");
            }
        }
    }
    return decimal_round(coeff,exponent,sticky,0,"");
}

static void decimal_literal(void) {
    fprintf(out,"INT64_C(%" PRId64 ")",decimal_literal_value());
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
        expect(".");
        if(take("nan")) fputs("DEC_NAN",out);
        else { expect("infinity"); fputs("DEC_INF",out); }
        expect("("); expect(")");
    } else if(digit(*cursor)) decimal_literal();
    else if(record_decimal_field()) {
        Span n=name(); size_t id=local_index(n);
        require_live_record(locals.items[id]);
        SeedRecord *r=record_type(local_record_type(locals.items[id]));
        expect(".");
        fprintf(out,"local_%zu.f%zu",id,field_index(r,name()));
    } else {
        Span n=name();
        require_initialized(n);
        if(decimal_name(n)) fprintf(out,"local_%zu",local_index(n));
        else {
            if(!contains(&decimal_functions,n)) error("需要 float 運算元");
            expect("(");
            fputs("v_",out); write_span(n); fputs("(s,depth+1,",out);
            decimal_expression(); expect(","); fputs(",",out);
            decimal_expression(); expect(")"); fputs(")",out);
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

static int at_decimal_binding(void) {
    if(rust) return 0;
    const char *saved=cursor;
    int found=0;
    if(take("var") || take("const")) {
        (void)name();
        found=take(":") && at("float");
    }
    cursor=saved;
    return found;
}

static void decimal_binding(void) {
    int mutable=take("var");
    if(!mutable) expect("const");
    Span n=name();
    if(mutable) append(&mutable_slots,n);
    if(contains(&locals,n) || bool_name(n)) error("重複區域名稱");
    expect(":"); expect("float"); expect("=");
    fprintf(out,"int64_t local_%zu=",locals.count);
    decimal_expression();
    fputs(";\n",out);
    append(&locals,n);
    append(&decimal_locals,n);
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
