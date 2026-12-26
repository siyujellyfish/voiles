#include "seed_machine.h"
extern int64_t voiles_integer_values_entry(SeedMachine *);

typedef enum { INT_DECLARE, INT_COMMIT, INT_READ, INT_ATOM } IntegerMode;
typedef struct {
    IntegerMode mode;
    const char *declaration;
    Span n, owner;
    size_t slot;
    enum StandardResult standard;
} IntegerFrame;

static int integer_fact(IntegerFrame *f,const char *key) {
    Span n=f->n;
    if(!strcmp(key,"literal_mode")) return 0;
    if(!strcmp(key,"declare")) return f->mode==INT_DECLARE;
    if(!strcmp(key,"commit")) return f->mode==INT_COMMIT;
    if(!strcmp(key,"read")) return f->mode==INT_READ;
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"single")) return single_source_io;
    if(!strcmp(key,"public")) return public_cli && !host_imported;
    if(!strcmp(key,"allowed")) return local_allowed(DECLARE_INT,pending_local);
    if(!strcmp(key,"collection")) return collection_kind(n);
    if(!strcmp(key,"local")) return visible_slot(n)!=SIZE_MAX;
    if(!strcmp(key,"type")) {
        f->slot=visible_slot(n);
        if(f->slot==SIZE_MAX && imported_text_slot(n)!=SIZE_MAX) return SLOT_TEXT;
        return slot_type(f->slot);
    }
    if(!strcmp(key,"imported")) return reading_imported_entry && !local_shared_int(n);
    if(!strcmp(key,"alias")) {
        size_t alias=imported_int_index(n);
        if(alias==SIZE_MAX) return 0;
        f->n=imported_symbols.items[alias];
        return 1;
    }
    if(!strcmp(key,"shared")) return f->owner.n ? exported_index(f->owner,&shared_ints,n)!=SIZE_MAX : contains(&shared_ints,n);
    if(!strcmp(key,"private")) return n.p[0]=='_';
    if(!strcmp(key,"module_function")) {
        return exported_index(f->owner,&functions,n)!=SIZE_MAX;
    }
    if(!strcmp(key,"text_result")) return f->owner.n ? contains(&text_results,n) : returns_text(n);
    if(!strcmp(key,"shared_text")) return contains(&shared_text,n);
    if(!strcmp(key,"module_text")) {
        size_t slot=exported_index(f->owner,&shared_text,n);
        if(slot==SIZE_MAX) return 0;
        f->slot=slot;
        return 1;
    }
    if(!strcmp(key,"host")) return host_imported;
    if(!strcmp(key,"arity")) return host_arity(n);
    if(!strcmp(key,"digit")) return digit(*cursor);
    if(!strcmp(key,"standard")) {
        f->standard=standard_result(n);
        return f->standard!=NOT_STANDARD;
    }
    if(!strcmp(key,"standard_int")) return f->standard==STANDARD_INT;
    if(!strcmp(key,"module")) {
        if(!is_qualifier(n)) return 0;
        f->owner=n;
        return 1;
    }
    if(!strcmp(key,"uses_text")) return uses_text;
    if(!strcmp(key,"factory")) return factory(n)!=NULL;
    abort();
}

static int64_t integer_host(void *context,const char *op,const char *key) {
    IntegerFrame *f=context;
    Span n=f->n;
    if(!strcmp(op,"int_fact")) return integer_fact(f,key);
    if(!strcmp(op,"int_name")) return is(n,key);
    if(!strcmp(op,"int_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"int_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"int_step")) abort();
    if(!strcmp(key,"site")) f->declaration=integer_declaration_site();
    else if(!strcmp(key,"pending")) pending_local=name();
    else if(!strcmp(key,"mutable")) append(&mutable_slots,pending_local);
    else if(!strcmp(key,"space")) space();
    else if(!strcmp(key,"initial")) single_expression("initial");
    else if(!strcmp(key,"write_pending")) write_span(pending_local);
    else if(!strcmp(key,"count")) fprintf(out,"%zu",locals.count);
    else if(!strcmp(key,"bind")) append(&locals,pending_local);
    else if(!strcmp(key,"initialized")) require_initialized(n);
    else if(!strcmp(key,"writable_slot")) f->slot=collection_slot(n,1);
    else if(!strcmp(key,"update")) collection_update_value(f->slot,slot_type(f->slot));
    else if(!strcmp(key,"pop")) fprintf(out,"SEED_CHECK(pop_number(local_%zu,SEED_SITE))",f->slot);
    else if(!strcmp(key,"byte")) text_byte(n);
    else if(!strcmp(key,"parse")) fprintf(out,"parse_int(local_%zu,SEED_SITE)",text_id(n));
    else if(!strcmp(key,"record")) integer_record(record_type(local_record_type(locals.items[f->slot])),f->slot);
    else if(!strcmp(key,"write")) write_span(n);
    else if(!strcmp(key,"slot")) fprintf(out,"%zu",f->slot);
    else if(!strcmp(key,"name")) f->n=name();
    else if(!strcmp(key,"qualified")) checked_call(n,0,0,1);
    else if(!strcmp(key,"qualified_await")) checked_call(n,0,1,1);
    else if(!strcmp(key,"module_byte")) text_byte_slot(f->slot);
    else if(!strcmp(key,"reject_collection")) reject_collection_return();
    else if(!strcmp(key,"size")) fprintf(out,"((int64_t)local_%zu->size)",collection_slot(n,0));
    else if(!strcmp(key,"text_slot")) f->slot=text_id(n);
    else if(!strcmp(key,"length")) fprintf(out,"length(local_%zu,SEED_SITE)",f->slot);
    else if(!strcmp(key,"print")) fprintf(out,"print_text(stdout,local_%zu,SEED_SITE)",f->slot);
    else if(!strcmp(key,"literal")) string_literal();
    else if(!strcmp(key,"await")) checked_call(n,0,1,0);
    else if(!strcmp(key,"borrows")) (void)visit_borrows(0,AWAIT_BORROW);
    else if(!strcmp(key,"integer")) integer_literal();
    else if(!strcmp(key,"standard")) emit_standard(n);
    else if(!strcmp(key,"call")) scalar_call(n,0);
    else abort();
    return 0;
}

static void integer_value(IntegerMode mode,Span n) {
    IntegerFrame frame={.mode=mode,.n=n};
    SeedMachine machine={.context=&frame,.host=integer_host};
    switch(voiles_integer_values_entry(&machine)) {
        case 0: return;
        case -1: reject_duplicate_int(); break;
        case -2: error("語法錯誤: 一般變數宣告必須標註型別"); break;
        case -3: cursor+=strspn(cursor," \t"); error("語法錯誤: const 宣告時必須立即初始化"); break;
        case -4: reject_condition_type(); reject_collection_return(); error("Optional 需要有效缺失比較縮限"); break;
        case -5: error("需要整數清單"); break;
        case -6: error("float 不可作為 int"); break;
        case -7: value_failure("未知或未初始化的區域名稱"); break;
        case -8: reject_return_call("私有模組成員"); break;
        case -9: reject_return_call("需要模組整數函式"); break;
        case -10: error("未知模組字串"); break;
        case -11: error("未知共享整數"); break;
        case -12: error("缺少 import host"); break;
        case -13: error("一般整數運算需要 int 標準函式"); break;
        case -14: value_failure("結果不可當作整數"); break;
        case -15: cursor=frame.declaration; error("靜態錯誤: 同一作用域重複宣告變數"); break;
        case -17: error("語法錯誤: const 宣告必須立即初始化"); break;
        case -16: cursor=frame.n.p; error("靜態錯誤: 找不到已宣告且可讀取的具名變數"); break;
        default: abort();
    }
}
static inline void local_value(Span n) { integer_value(INT_READ,n); }
static inline void begin_local(void) { integer_value(INT_DECLARE,(Span){0}); }
static inline void end_local(void) { integer_value(INT_COMMIT,(Span){0}); }
static inline void atom(void) { integer_value(INT_ATOM,(Span){0}); }
