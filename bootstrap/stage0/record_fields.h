#include "seed_machine.h"
extern int64_t voiles_record_fields_entry(SeedMachine *);
static void field_value(SeedRecord *,size_t,size_t);

typedef enum { MEMBER_DECL, MEMBER_ARGS, MEMBER_WRITE, MEMBER_EMIT } MemberMode;
typedef struct {
    MemberMode mode;
    SeedRecord *r;
    Span n, type, value;
    const char *site;
    Names *supplied, *pending;
    size_t id, slot;
    int element;
} MemberFrame;

static int member_fact(MemberFrame *m,const char *key) {
    if(!strcmp(key,"declaration")) return m->mode==MEMBER_DECL;
    if(!strcmp(key,"arguments")) return m->mode==MEMBER_ARGS;
    if(!strcmp(key,"write")) return m->mode==MEMBER_WRITE;
    if(!strcmp(key,"member_value")) return diagnostic.role==VALUE_MEMBER;
    if(!strcmp(key,"record_value")) return diagnostic.role==VALUE_RECORD;
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"duplicate_type")) return import_name_taken(m->n) || record_type(m->n) || contains(&functions,m->n);
    if(!strcmp(key,"method")) return starts("fn");
    if(!strcmp(key,"duplicate_field")) return contains(&m->r->fields,m->n);
    if(!strcmp(key,"public")) return program_diagnostics && !single_source_io;
    if(!strcmp(key,"element")) return m->element;
    if(!strcmp(key,"supplied")) return contains(m->supplied,m->n);
    if(!strcmp(key,"pending")) return m->pending && m->pending->count;
    if(!strcmp(key,"unconditional")) return nesting==1;
    abort();
}

static void member_emit(MemberFrame *m,const char *key) {
    if(!strcmp(key,"local")) fprintf(out,"%zu",m->id);
    else if(!strcmp(key,"field")) fprintf(out,"%zu",m->slot);
    else if(!strcmp(key,"string")) text_expression();
    else if(!strcmp(key,"decimal")) decimal_expression();
    else if(!strcmp(key,"boolean")) boolean_expression();
    else if(!strcmp(key,"integer")) native_sum(0);
    else if(!strcmp(key,"member_str")) diagnostic.field_error="靜態錯誤: 需要獨立字串欄位值";
    else if(!strcmp(key,"member_float")) diagnostic.field_error="靜態錯誤: 需要 decimal64 欄位值";
    else if(!strcmp(key,"member_bool")) diagnostic.field_error="靜態錯誤: 需要 bool 欄位值";
    else if(!strcmp(key,"member_int")) diagnostic.field_error="靜態錯誤: 需要 int 欄位值";
    else if(!strcmp(key,"record_str")) diagnostic.field_error="靜態錯誤: 需要獨立字串建構值";
    else if(!strcmp(key,"record_float")) diagnostic.field_error="靜態錯誤: 需要 decimal64 建構值";
    else if(!strcmp(key,"record_bool")) diagnostic.field_error="靜態錯誤: 需要布林建構值";
    else if(!strcmp(key,"record_int")) diagnostic.field_error="靜態錯誤: 需要整數建構值";
    else abort();
}

static int64_t member_host(void *context,const char *op,const char *key) {
    MemberFrame *m=context;
    if(!strcmp(op,"member_fact")) return member_fact(m,key);
    if(!strcmp(op,"member_type")) return is(m->type,key);
    if(!strcmp(op,"member_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"c_part")) { fputs(key,out); return 0; }
    if(strcmp(op,"member_step")) abort();
    if(m->mode==MEMBER_EMIT) member_emit(m,key);
    else if(!strcmp(key,"name")) m->n=name();
    else if(!strcmp(key,"allocate")) m->r=allocate_record(m->n);
    else if(!strcmp(key,"method")) record_method(m->r);
    else if(!strcmp(key,"site")) { space(); m->site=cursor; }
    else if(!strcmp(key,"field")) append(&m->r->fields,m->n);
    else if(!strcmp(key,"type")) m->type=name();
    else if(!strcmp(key,"text")) uses_text=m->r->owns_text=1;
    else if(!strcmp(key,"bind_type")) append(&m->r->types,m->type);
    else if(!strcmp(key,"constant")) append(&m->r->constants,m->n);
    else if(!strcmp(key,"default")) { space(); m->value.p=cursor; }
    else if(!strcmp(key,"default_int")) (void)unsigned_literal();
    else if(!strcmp(key,"default_float")) (void)decimal_literal_value();
    else if(!strcmp(key,"default_str")) default_string();
    else if(!strcmp(key,"save")) {
        m->value.n=(size_t)(cursor-m->value.p);
        append(&m->r->defaults,m->value);
    }
    else if(!strcmp(key,"empty")) append(&m->r->defaults,(Span){0});
    else if(!strcmp(key,"supply")) append(m->supplied,m->n);
    else if(!strcmp(key,"slot")) m->slot=field_index(m->r,m->n);
    else if(!strcmp(key,"value")) field_value(m->r,m->id,m->slot);
    else if(!strcmp(key,"validate")) {
        m->pending=pending_fields(locals.items[m->id]);
        check_record((RecordQuery){.op=WRITE_FIELD,.type=m->r,.field=m->n,.pending=m->pending});
    } else if(!strcmp(key,"complete")) complete_field(m->pending,m->n);
    else abort();
    return 0;
}

static void run_member(MemberFrame frame) {
    static const char *const errors[]={
        NULL,"結構種子目前只支援 C 輸出","重複結構名稱","重複欄位","未知欄位型別",
        "靜態錯誤: 結構欄位型別或預設值缺少有效證明","const 欄位需要預設值",
        "重複建構引數","延後初始化需要無條件路徑"
    };
    SeedMachine machine={.context=&frame,.host=member_host};
    int64_t result=voiles_record_fields_entry(&machine);
    if(result>0 || result<=-(int64_t)(sizeof errors/sizeof *errors)) abort();
    if(result==-5) cursor=frame.site;
    if(result) error(errors[-result]);
}

static void seed_record(void) {
    run_member((MemberFrame){.mode=MEMBER_DECL});
    finish_record_declaration();
}
static void member_arguments(SeedRecord *r,size_t id,Names *supplied,int element) {
    run_member((MemberFrame){.mode=MEMBER_ARGS,.r=r,.id=id,.supplied=supplied,.element=element});
}
