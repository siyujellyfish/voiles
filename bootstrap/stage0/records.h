typedef struct {
    Span name;
    const char *file, *source;
    Names fields, types, constants;
    int owns_text;
    Names defaults; /* Empty span means that the constructor must supply it. */
} SeedRecord;
static SeedRecord *records;
static size_t record_count, imported_records;
static Names record_bindings, binding_types;
static Names parameter_types, argument_types, factories, factory_types;
static SeedRecord *returned_record;
static int uses_text;
static void default_value(Span type);
static void record_method(SeedRecord *record);
static inline int at(const char *token);
static unsigned nesting;
static void skip_block(void);
typedef struct { Span owner; Names pending; } Partial;
static Partial *partials;
static size_t partial_count;

static Span partial_owner(const void *data,size_t i) {
    return ((const Partial *)data)[i].owner;
}
static Names *pending_fields(Span owner) {
    size_t i=first_identity_scan(partial_count,owner,partial_owner,partials);
    return i==SIZE_MAX ? NULL : &partials[i].pending;
}
static void require_complete(Span owner) {
    Names *pending=pending_fields(owner);
    if(pending && pending->count) value_failure("結構仍有未初始化欄位");
}
static SeedRecord *factory(Span fn);


static Span record_name(const void *data,size_t i) {
    return ((const SeedRecord *)data)[i].name;
}
static SeedRecord *record_type(Span type) {
    size_t i=first_name_scan(record_count,type,record_name,records,NULL,NULL);
    return i==SIZE_MAX ? NULL : &records[i];
}
static Span local_record_type(Span declaration) {
    size_t i=declaration_index(&record_bindings,declaration);
    return i==SIZE_MAX ? (Span){0} : binding_types.items[i];
}
static size_t local_index(Span n) {
    size_t i=visible_slot(n);
    if(i!=SIZE_MAX) return i;
    if(single_source_io) { cursor=n.p; error("靜態錯誤: 找不到已宣告且可讀取的具名變數"); }
    value_failure("未知或未初始化的區域名稱"); return 0;
}
static void require_live_record(Span declaration) {
    if(node_moved(declaration)) value_failure("結構已移交");
}
static size_t field_index(const SeedRecord *record,Span n) {
    if(reading_imported_entry && (size_t)(record-records)<imported_records && n.n && n.p[0]=='_') value_failure("私有結構欄位");
    size_t i=first_name_index(&record->fields,n);
    if(i!=SIZE_MAX) return i;
    error("未知結構欄位"); return 0;
}
static SeedRecord *allocate_record(Span n) {
    if(record_count>=SIZE_MAX/sizeof(*records)) error("結構過多");
    SeedRecord *next=realloc(records,(record_count+1)*sizeof *records);
    if(!next) error("記憶體不足");
    records=next;
    SeedRecord *r=&records[record_count++];
    *r=(SeedRecord){.name=n,.file=file,.source=source};
    return r;
}
#ifndef VOILES_RECORD_FIELDS
static void seed_record(void) {
    if(rust) error("結構種子目前只支援 C 輸出");
    expect("struct"); Span n=name();
    if(record_type(n) || contains(&functions,n)) error("重複結構名稱");
    SeedRecord *r=allocate_record(n);
    expect("{");
    while(!take("}")) {
        if(starts("fn")) { record_method(r); continue; }
        space(); const char *field_site=cursor;
        int immutable=take("const");
        if(!immutable) expect("var");
        Span f=name();
        if(contains(&r->fields,f)) error("重複欄位");
        append(&r->fields,f); expect(":");
        Span type=name();
        if(is(type,"str")) uses_text=r->owns_text=1;
        else if(!is(type,"int") && !is(type,"bool") && !is(type,"float")) error("未知欄位型別");
        append(&r->types,type);
        if(immutable) append(&r->constants,f);
        Span value={0};
        if(take("=")) {
            space(); value.p=cursor;
            default_value(type);
            if(program_diagnostics && !single_source_io && is(type,"int") && at(".")) {
                cursor=field_site;
                error("靜態錯誤: 結構欄位型別或預設值缺少有效證明");
            }
            value.n=(size_t)(cursor-value.p);
        } else if(immutable) error("const 欄位需要預設值");
        append(&r->defaults,value);
    }
}
#endif
#ifdef VOILES_NATIVE_RECORDS
#include "seed_runtime.h"
extern int64_t voiles_native_records_entry(SeedMachine *);
typedef struct { FILE *stream; size_t id, field, limit; int phase; } RecordLayout;
static int64_t layout_host(void *context,const char *op,const char *key) {
    RecordLayout *f=context;
    SeedRecord *r=&records[f->id];
    if(!strcmp(op,"c_part")) { fputs(key,f->stream); return 0; }
    if(!strcmp(op,"c_line")) { fprintf(f->stream,"%s\n",key); return 0; }
    if(strcmp(op,"layout")) abort();
    if(!strcmp(key,"phase")) return f->phase;
    if(!strcmp(key,"empty")) return !r->fields.count;
    if(!strcmp(key,"owns_text")) return r->owns_text;
    if(!strcmp(key,"next")) {
        if(f->field==f->limit) return 0;
        if(f->field>=r->fields.count) abort();
        ++f->field;
        return 1;
    }
    if(!strcmp(key,"id")) { fprintf(f->stream,"%zu",f->id); return 0; }
    if(!f->field) abort();
    if(!strcmp(key,"text")) return is(r->types.items[f->field-1],"str");
    if(!strcmp(key,"field")) { fprintf(f->stream,"%zu",f->field-1); return 0; }
    abort();
}
/* 每個產碼階段僅開始及結束一次，欄位游標跨段保留。
   清理巡覽重新從第一個欄位開始，沿用原始欄位編號。 */
static void layout_phase(RecordLayout *f,int phase) {
    f->phase=phase;
    if(phase==1 || phase==4) {
        size_t count=records[f->id].fields.count;
        while(f->field<count) {
            size_t remaining=count-f->field;
            f->limit=f->field+(remaining>2048 ? 2048 : remaining);
            SeedMachine machine={.context=f,.host=layout_host};
            if(voiles_native_records_entry(&machine) || f->field!=f->limit) abort();
        }
        return;
    }
    SeedMachine machine={.context=f,.host=layout_host};
    if(voiles_native_records_entry(&machine)) abort();
}
static void emit_record_types(FILE *stream) {
    for(size_t i=0;i<record_count;i++) {
        RecordLayout frame={.stream=stream,.id=i};
        layout_phase(&frame,0);
        layout_phase(&frame,1);
        layout_phase(&frame,2);
        if(records[i].owns_text) {
            frame.field=0;
            layout_phase(&frame,3);
            layout_phase(&frame,4);
            layout_phase(&frame,5);
        }
        layout_phase(&frame,6);
    }
}
#else
static void emit_record_types(FILE *stream) {
    for(size_t i=0;i<record_count;i++) {
        fprintf(stream,"typedef struct {");
        for(size_t j=0;j<records[i].fields.count;j++)
            fprintf(stream,is(records[i].types.items[j],"str")?" Text *f%zu;":" int64_t f%zu;",j);
        if(!records[i].fields.count) fputs(" unsigned char empty;",stream);
        fprintf(stream," } SeedRecord%zu;\n",i);
        if(records[i].owns_text) {
            fprintf(stream,"static inline void drop_%zu(SeedRecord%zu *r){",i,i);
            for(size_t j=0;j<records[i].fields.count;j++)
                if(is(records[i].types.items[j],"str")) fprintf(stream,"release(&r->f%zu);",j);
            fputs("}\n",stream);
        }
        fprintf(stream,"static inline SeedRecord%zu move_%zu(SeedRecord%zu *r){ SeedRecord%zu v=*r; *r=(SeedRecord%zu){0}; return v; }\n",i,i,i,i,i);
        fprintf(stream,"typedef struct { SeedRecord%zu *data; size_t count, capacity; } SeedList%zu;\n",i,i);
    }
}
#endif
static void release_record_types(void) {
    for(size_t i=0;i<record_count;i++) {
        free(records[i].types.items); free(records[i].constants.items);
        free(records[i].fields.items); free(records[i].defaults.items);
    }
    for(size_t i=0;i<partial_count;i++) free(partials[i].pending.items);
    free(partials); free(factories.items); free(factory_types.items);
    free(records); free(record_bindings.items); free(binding_types.items);
    free(parameter_types.items); free(argument_types.items);
}
