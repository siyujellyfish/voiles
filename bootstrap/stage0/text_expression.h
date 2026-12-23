#include "seed_machine.h"
extern int64_t voiles_text_expression_entry(SeedMachine *);
typedef enum { STRING_INDEX, STRING_BYTE, STRING_LITERAL, STRING_EXPRESSION, STRING_BINDING } StringMode;
typedef struct {
    StringMode mode;
    Span n, origin;
    const char *saved;
    size_t id;
    int mutable, formatted, resume;
    unsigned count;
    unsigned char byte;
} StringFrame;
static void text_expression(void);
static void text_literal(int formatted);

static int string_fact(StringFrame *f,const char *key) {
    if(!strcmp(key,"index")) return f->mode==STRING_INDEX;
    if(!strcmp(key,"byte_slot")) return f->mode==STRING_BYTE;
    if(!strcmp(key,"literal")) return f->mode==STRING_LITERAL;
    if(!strcmp(key,"binding")) return f->mode==STRING_BINDING;
    if(!strcmp(key,"formatted")) return f->formatted;
    if(!strcmp(key,"peek")) return (unsigned char)*cursor;
    if(!strcmp(key,"resume")) return f->resume;
    if(!strcmp(key,"count")) return (int)f->count;
    if(!strcmp(key,"more")) return *cursor && *cursor!='"';
    if(!strcmp(key,"paired")) return (unsigned char)*cursor==f->byte;
    if(!strcmp(key,"digit")) { space(); return digit(*cursor); }
    if(!strcmp(key,"text")) return text_name(f->origin);
    if(!strcmp(key,"decimal")) return decimal_name(f->origin);
    if(!strcmp(key,"optional")) return optional_int_name(f->origin);
    if(!strcmp(key,"collection")) return collection_kind(f->origin);
    if(!strcmp(key,"record")) return local_record_type(locals.items[local_index(f->origin)]).n!=0;
    if(!strcmp(key,"depth")) return (int)result_depth;
    if(!strcmp(key,"standard")) return standard_call_ahead()==STANDARD_TEXT;
    if(!strcmp(key,"quoted")) return peek_word().p[1]=='"';
    if(!strcmp(key,"function")) return returns_text(f->origin);
    if(!strcmp(key,"qualifier")) return is_qualifier(f->origin);
    if(!strcmp(key,"exported")) return f->n.p[0]!='_' &&
        exported_index(f->origin,&functions,f->n)!=SIZE_MAX && contains(&text_results,f->n);
    if(!strcmp(key,"writable")) return writable_slot(local_index(f->origin));
    if(!strcmp(key,"owner")) return f->id==local_index(f->origin);
    if(!strcmp(key,"public")) return public_cli;
    if(!strcmp(key,"mutable")) return f->mutable;
    if(!strcmp(key,"fresh")) return local_allowed(DECLARE_UNIQUE,f->n);
    if(!strcmp(key,"source")) return borrow_source(local_index(f->origin),f->mutable);
    if(!strcmp(key,"conflict")) return visit_borrows(f->id,f->mutable ? MUTABLE_BORROW : SHARED_BORROW);
    abort();
}

static int64_t string_host(void *context,const char *op,const char *key) {
    StringFrame *f=context;
    if(!strcmp(op,"string_fact")) return string_fact(f,key);
    if(!strcmp(op,"string_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"string_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"string_step")) abort();
    if(!strcmp(key,"next")) return f->byte=(unsigned char)*cursor++;
    if(!strcmp(key,"probe")) {
        f->saved=cursor;
        Span word=peek_word();
        if(!word.n) return 0;
        cursor=word.p+word.n;
        return 1;
    }
    if(!strcmp(key,"rewind")) cursor=f->saved;
    else if(!strcmp(key,"skip")) ++cursor;
    else if(!strcmp(key,"byte")) fprintf(out,"\\%03o",(unsigned)f->byte);
    else if(!strcmp(key,"count")) ++f->count;
    else if(!strcmp(key,"length")) {
        fprintf(out,"%u",f->count);
        f->count=0;
    }
    else if(!strcmp(key,"interpolate")) interpolation();
    else if(!strcmp(key,"origin")) f->origin=name();
    else if(!strcmp(key,"initialized")) require_initialized(f->origin);
    else if(!strcmp(key,"integer")) integer_literal();
    else if(!strcmp(key,"local")) fprintf(out,"%zu",local_index(f->origin));
    else if(!strcmp(key,"standard")) emit_standard(name());
    else if(!strcmp(key,"literal")) text_literal(0);
    else if(!strcmp(key,"formatted")) text_literal(1);
    else if(!strcmp(key,"call")) scalar_call(f->origin,0);
    else if(!strcmp(key,"member")) f->n=name();
    else if(!strcmp(key,"qualified")) checked_call(f->n,0,0,1);
    else if(!strcmp(key,"resolve")) f->id=text_id(f->origin);
    else if(!strcmp(key,"loan_source")) f->id=text_source_id(f->origin,1);
    else if(!strcmp(key,"move")) transfer_text(local_index(f->origin));
    else if(!strcmp(key,"index")) text_index();
    else if(!strcmp(key,"id")) fprintf(out,"%zu",f->id);
    else if(!strcmp(key,"invalidate")) invalidate_borrows(f->id);
    else if(!strcmp(key,"expression")) text_expression();
    else if(!strcmp(key,"alias")) register_text_alias(f->n,f->id);
    else if(!strcmp(key,"mutable")) f->mutable=1;
    else if(!strcmp(key,"name")) f->n=name();
    else if(!strcmp(key,"writable")) append(&mutable_slots,f->n);
    else if(!strcmp(key,"declare")) { uses_text=1; fprintf(out,"%zu",locals.count); }
    else if(!strcmp(key,"bind")) { append(&locals,f->n); append(&text_locals,f->n); }
    else abort();
    return 0;
}

static void run_string(StringFrame frame) {
    SeedMachine machine={.context=&frame,.host=string_host};
    int64_t result=run_source_unit(voiles_text_expression_entry,machine,
                                   frame.mode==STRING_LITERAL ? &frame.resume : NULL,1);
    switch(result) {
        case 0: if(frame.count) abort(); return;
        case -1: error("索引需要 int"); break;
        case -2: error("字串不可跨行"); break;
        case -3: value_failure("未配對的右大括號"); break;
        case -4: error("字串運算過深"); break;
        case -5: value_failure("需要已宣告的字串函式"); break;
        case -6: error("需要可變字串"); break;
        case -7: reject_borrow_source(0); break;
        case -8: text_conflict(); break;
        case -9: value_failure("模板結果需要 const"); break;
        case -10: error("重複區域名稱"); break;
        case -11: error("不支援的字串跳脫"); break;
        case -12: error("索引負號後需要整數常值"); break;
        default: abort();
    }
}
static void text_index(void) { run_string((StringFrame){.mode=STRING_INDEX}); }
static void text_byte_slot(size_t id) {
    run_string((StringFrame){.mode=STRING_BYTE,.id=id});
}
static void text_expression(void) {
    ++result_depth;
    run_string((StringFrame){.mode=STRING_EXPRESSION});
    --result_depth;
}
static void text_binding(void) {
    diagnostic.role=VALUE_TEXT;
    run_string((StringFrame){.mode=STRING_BINDING});
}
