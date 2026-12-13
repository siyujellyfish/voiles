/* Constructor lookup may consume a qualified name. Keep the source position
   after its first component for ordinary locals and explicit moves. */
#include "seed_runtime.h"
extern int64_t voiles_record_binding_entry(SeedMachine *);
typedef struct {
    SeedRecord *type, *constructor;
    Span name, init;
    const char *after_init;
    size_t id, from, list_id, field;
    int list;
    Names supplied, pending;
} InstanceFrame;

static int instance_fact(InstanceFrame *f,const char *key) {
    if(!strcmp(key,"list")) return f->list;
    if(!strcmp(key,"fresh")) return local_allowed(DECLARE_UNIQUE,f->name);
    if(!strcmp(key,"known")) return f->type!=NULL;
    if(!strcmp(key,"constructor")) return f->constructor!=NULL;
    if(!strcmp(key,"shadowed")) return contains(&locals,f->init) || bool_name(f->init);
    if(!strcmp(key,"matches")) return f->constructor==f->type;
    if(!strcmp(key,"factory")) return factory(f->init)==f->type;
    if(!strcmp(key,"text")) return f->type->owns_text;
    if(!strcmp(key,"partial")) return f->pending.count!=0;
    if(!strcmp(key,"same")) return record_type(local_record_type(locals.items[f->from]))==f->type;
    if(!strcmp(key,"imported")) return reading_imported_entry && (size_t)(f->type-records)<imported_records;
    if(!strcmp(key,"module")) return same(name(),qualified_module);
    if(!strcmp(key,"element")) return same(name(),f->type->name);
    if(!strcmp(key,"more")) return f->field<f->type->fields.count;
    if(!strcmp(key,"bool") || !strcmp(key,"float")) return is(f->type->types.items[f->field],key);
    abort();
}

static int64_t instance_host(void *context,const char *op,const char *key) {
    InstanceFrame *f=context;
    if(!strcmp(op,"instance_fact")) return instance_fact(f,key);
    if(!strcmp(op,"instance_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"instance_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"instance_step")) abort();
    if(!strcmp(key,"name")) f->name=name();
    else if(!strcmp(key,"type")) f->type=visible_record(name());
    else if(!strcmp(key,"init")) {
        f->init=name();
        f->after_init=cursor;
        f->constructor=visible_record(f->init);
    } else if(!strcmp(key,"rewind")) {
        cursor=f->after_init;
        f->constructor=NULL;
    } else if(!strcmp(key,"cleanup"))
        fprintf(out,"__attribute__((cleanup(drop_%zu))) ",(size_t)(f->type-records));
    else if(!strcmp(key,"declare"))
        fprintf(out,"SeedRecord%zu local_%zu={0};\n",(size_t)(f->type-records),f->id);
    else if(!strcmp(key,"arguments")) member_arguments(f->type,f->id,&f->supplied,f->list);
    else if(!strcmp(key,"mutable_constructor") || !strcmp(key,"constant_constructor") || !strcmp(key,"validate_item")) {
        check_record((RecordQuery){.op=CONSTRUCT_RECORD,.type=f->type,.id=f->id,
            .mutable=!strcmp(key,"mutable_constructor"),.element=f->list,
            .supplied=&f->supplied,.pending=f->list?NULL:&f->pending});
    } else if(!strcmp(key,"track")) track_partial(f->name,f->pending);
    else if(!strcmp(key,"factory")) {
        fprintf(out,"local_%zu=SEED_CHECK(v_",f->id);
        write_span(f->init);
        fputs("(s,depth+1));\n",out);
    } else if(!strcmp(key,"lookup")) f->from=local_index(f->init);
    else if(!strcmp(key,"live")) require_live_record(locals.items[f->from]);
    else if(!strcmp(key,"complete")) require_complete(locals.items[f->from]);
    else if(!strcmp(key,"assign")) fprintf(out,"local_%zu=",f->id);
    else if(!strcmp(key,"move")) emit_record_move(f->from,f->type);
    else if(!strcmp(key,"copy")) fprintf(out,"local_%zu",f->from);
    else if(!strcmp(key,"mutable")) append(&mutable_slots,f->name);
    else if(!strcmp(key,"local")) append(&locals,f->name);
    else if(!strcmp(key,"bind")) {
        append(&record_bindings,f->name);
        append(&binding_types,f->type->name);
    } else if(!strcmp(key,"BOOLEAN") || !strcmp(key,"DECIMAL") || !strcmp(key,"INTEGER")) {
        fprintf(out,"add_item(item,NULL,node(%s,local_%zu.f%zu,SEED_SITE),SEED_SITE);\n",key,f->id,f->field++);
    } else if(!strcmp(key,"append"))
        fprintf(out,"add_item(local_%zu,NULL,move_node(&item),SEED_SITE); }\n",f->list_id);
    else abort();
    return 0;
}

static void run_instance(InstanceFrame frame) {
    SeedMachine machine={.context=&frame,.host=instance_host};
    int64_t result=voiles_record_binding_entry(&machine);
    free(frame.supplied.items);
    switch(result) {
        case 0: return;
        case -1: error("重複區域名稱"); break;
        case -2: error("未知結構"); break;
        case -3: cursor=frame.init.p; error("靜態錯誤: 建構式名稱已被區域綁定遮蔽"); break;
        case -4: value_failure("結構型別不符"); break;
        case -5: value_failure("字串結構需要顯式移交"); break;
        case -6: error("匯入結構需要模組名稱"); break;
        case -7: error("結構元素型別不符"); break;
        default: abort();
    }
}
static void record_binding(void) {
    diagnostic.role=VALUE_RECORD;
    run_instance((InstanceFrame){.id=locals.count});
}
static void append_record(size_t id,int kind) {
    run_instance((InstanceFrame){.list=1,.list_id=id,.id=locals.count,.type=&records[kind-RECORD_LIST_BASE]});
}
