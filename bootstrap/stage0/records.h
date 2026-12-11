/* 種子純值結構使用 int／bool／decimal64 的整數槽，保留欄位靜態型別。
   型別身分以來源跨度保存，不由 C 欄位名稱推測。 */
typedef struct {
    Span name;
    Names fields, bool_fields, decimal_fields, const_fields;
    int64_t *decimal_defaults;
    Names defaults; /* Empty span means that the constructor must supply it. */
} SeedRecord;
static SeedRecord *records;
static size_t record_count;
static Names record_bindings, binding_types, moved_records;
static Names parameter_types, argument_types;

static SeedRecord *record_type(Span type) {
    for(size_t i=0;i<record_count;i++) if(same(records[i].name,type)) return &records[i];
    return NULL;
}
static Span local_record_type(Span declaration) {
    for(size_t i=0;i<record_bindings.count;i++)
        if(record_bindings.items[i].p==declaration.p) return binding_types.items[i];
    return (Span){0};
}
static size_t local_index(Span n) {
    for(size_t i=locals.count;i>0;i--) if(same(locals.items[i-1],n)) return i-1;
    error("未知或未初始化的區域名稱"); return 0;
}
static void require_live_record(Span declaration) {
    for(size_t i=0;i<moved_records.count;i++)
        if(moved_records.items[i].p==declaration.p) error("結構已移交");
}
static size_t field_index(const SeedRecord *record,Span n) {
    for(size_t i=0;i<record->fields.count;i++) if(same(record->fields.items[i],n)) return i;
    error("未知結構欄位"); return 0;
}
static int64_t decimal_literal_value(void);
static void seed_record(void) {
    if(rust) error("結構種子目前只支援 C 輸出");
    expect("struct"); Span n=name();
    if(record_type(n) || contains(&functions,n)) error("重複結構名稱");
    if(record_count>=SIZE_MAX/sizeof(*records)) error("結構過多");
    SeedRecord *next=realloc(records,(record_count+1)*sizeof *records);
    if(!next) error("記憶體不足");
    records=next;
    SeedRecord *r=&records[record_count++];
    *r=(SeedRecord){.name=n};
    expect("{");
    while(!take("}")) {
        int immutable=take("const");
        if(!immutable) expect("var");
        Span f=name();
        if(contains(&r->fields,f)) error("重複欄位");
        append(&r->fields,f); expect(":");
        int boolean=take("bool"), decimal=0;
        if(boolean) append(&r->bool_fields,f);
        else if((decimal=take("float"))) append(&r->decimal_fields,f);
        else expect("int");
        if(immutable) append(&r->const_fields,f);
        int64_t *values=realloc(r->decimal_defaults,r->fields.count*sizeof *values);
        if(!values) error("記憶體不足");
        r->decimal_defaults=values;
        values[r->fields.count-1]=0;
        Span value={0};
        if(take("=")) {
            space(); value.p=cursor;
            if(boolean) {
                if(!take("true")) expect("false");
            } else if(decimal) values[r->fields.count-1]=decimal_literal_value();
            else (void)unsigned_literal();
            value.n=(size_t)(cursor-value.p);
        } else if(immutable) error("const 欄位需要預設值");
        append(&r->defaults,value);
    }
}
static void emit_record_types(FILE *stream) {
    for(size_t i=0;i<record_count;i++) {
        fprintf(stream,"typedef struct {");
        for(size_t j=0;j<records[i].fields.count;j++) fprintf(stream," int64_t f%zu;",j);
        if(!records[i].fields.count) fputs(" unsigned char empty;",stream);
        fprintf(stream," } SeedRecord%zu;\n",i);
        fprintf(stream,"typedef struct { SeedRecord%zu *data; size_t count, capacity; } SeedList%zu;\n",i,i);
    }
}
static void release_record_types(void) {
    for(size_t i=0;i<record_count;i++) {
        free(records[i].fields.items); free(records[i].defaults.items);
        free(records[i].bool_fields.items); free(records[i].const_fields.items);
        free(records[i].decimal_fields.items); free(records[i].decimal_defaults);
    }
    free(records); free(record_bindings.items); free(binding_types.items);
    free(moved_records.items); free(parameter_types.items); free(argument_types.items);
}
