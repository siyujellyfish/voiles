static SeedRecord *factory(Span n) {
    for(size_t i=0;i<factories.count;i++)
        if(same(factories.items[i],n)) return record_type(factory_types.items[i]);
    return NULL;
}

static void default_value(Span type) {
    if(is(type,"int")) { (void)unsigned_literal(); return; }
    if(is(type,"bool")) { if(!take("true")) expect("false"); return; }
    if(is(type,"float")) {
        (void)decimal_literal_value();
        return;
    }
    expect("\"");
    while(*cursor && *cursor!='"') {
        if(*cursor=='\\' && cursor[1]) ++cursor;
        ++cursor;
    }
    expect("\"");
}

#include "record_rules.h"

static void emit_record_move(size_t id,SeedRecord *record) {
    Span n=locals.items[id];
    check_record((RecordQuery){.op=MOVE_RECORD,.type=record,.id=id});
    require_live_record(n); require_complete(n);
    append(&moved_records,n);
    fprintf(out,"move_%zu(&local_%zu)",(size_t)(record-records),id);
}

static void complete_field(Names *pending,Span field) {
    for(size_t i=0;i<pending->count;i++) if(same(pending->items[i],field)) {
        pending->items[i]=pending->items[--pending->count];
        break;
    }
}
#ifdef VOILES_RECORD_FIELDS
#include "record_fields.h"
#endif

static void field_value(SeedRecord *r,size_t id,size_t slot) {
    Span type=r->types.items[slot];
    const char *previous=diagnostic.field_error;
    if(diagnostic.role==VALUE_MEMBER)
        diagnostic.field_error=is(type,"str") ? "靜態錯誤: 需要獨立字串欄位值" :
            is(type,"float") ? "靜態錯誤: 需要 decimal64 欄位值" :
            is(type,"bool") ? "靜態錯誤: 需要 bool 欄位值" : "靜態錯誤: 需要 int 欄位值";
    if(diagnostic.role==VALUE_RECORD)
        diagnostic.field_error=is(type,"str") ? "靜態錯誤: 需要獨立字串建構值" :
            is(type,"float") ? "靜態錯誤: 需要 decimal64 建構值" :
            is(type,"bool") ? "靜態錯誤: 需要布林建構值" : "靜態錯誤: 需要整數建構值";
#ifdef VOILES_RECORD_FIELDS
    run_member((MemberFrame){.mode=MEMBER_EMIT,.type=type,.id=id,.slot=slot});
#else
    if(is(type,"str")) {
        fprintf(out,"store(&local_%zu.f%zu,",id,slot);
        text_expression(); fputs(");\n",out);
    } else if(is(type,"float")) {
        fprintf(out,"local_%zu.f%zu=",id,slot);
        decimal_expression(); fputs(";\n",out);
    } else if(is(type,"bool")) {
        fputs("{\n",out); boolean_expression();
        fprintf(out,"local_%zu.f%zu=done || part; }\n",id,slot);
    } else {
        fputs("{\n",out);
        native_sum(0);
        fprintf(out,"local_%zu.f%zu=operand_0; }\n",id,slot);
    }
#endif
    diagnostic.field_error=previous;
}

static void field_default(SeedRecord *r,size_t id,size_t slot) {
    const char *saved_file=file, *saved_source=source, *saved_cursor=cursor;
    file=r->file; source=r->source; cursor=r->defaults.items[slot].p;
    field_value(r,id,slot);
    file=saved_file; source=saved_source; cursor=saved_cursor;
}

static void record_write(size_t id) {
    diagnostic.role=VALUE_MEMBER;
    Span n=locals.items[id];
    require_live_record(n);
    SeedRecord *r=record_type(local_record_type(n));
#ifdef VOILES_RECORD_FIELDS
    run_member((MemberFrame){.mode=MEMBER_WRITE,.r=r,.id=id});
#else
    expect(".");
    Span field=name();
    size_t slot=field_index(r,field);
    Names *pending=pending_fields(n);
    check_record((RecordQuery){.op=WRITE_FIELD,.type=r,.field=field,.pending=pending});
    expect("=");
    field_value(r,id,slot);
    if(pending && pending->count) {
        if(nesting!=1) error("延後初始化需要無條件路徑");
        complete_field(pending,field);
    }
#endif
}

static void track_partial(Span n,Names pending) {
    Partial *next=realloc(partials,(partial_count+1)*sizeof *next);
    if(!next) error("記憶體不足");
    partials=next;
    partials[partial_count++]=(Partial){n,pending};
}
#ifdef VOILES_RECORD_BINDING
#include "record_binding.h"
#else
static void record_binding(void) {
    diagnostic.role=VALUE_RECORD;
    int mutable=take("var");
    if(!mutable) expect("const");
    Span n=name(); expect(":");
    if(!local_allowed(DECLARE_UNIQUE,n)) error("重複區域名稱");
    SeedRecord *r=visible_record(name());
    if(!r) error("未知結構");
    expect("=");
    Span init=name();
    const char *after_init=cursor;
    SeedRecord *constructor=visible_record(init);
    if(constructor && at("(") && (contains(&locals,init) || bool_name(init))) {
        cursor=init.p; error("靜態錯誤: 建構式名稱已被區域綁定遮蔽");
    }
    if(!constructor || !at("(")) { cursor=after_init; constructor=NULL; }
    Span type=r->name;
    size_t id=locals.count, rid=(size_t)(r-records);
    if(r->owns_text) fprintf(out,"__attribute__((cleanup(drop_%zu))) ",rid);
    fprintf(out,"SeedRecord%zu local_%zu={0};\n",rid,id);
    if(constructor==r) {
        Names supplied={0};
#ifdef VOILES_RECORD_FIELDS
        member_arguments(r,id,&supplied,0);
#else
        expect("(");
        if(!take(")")) {
            do {
                Span f=name();
                if(contains(&supplied,f)) error("重複建構引數");
                append(&supplied,f);
                expect("=");
                field_value(r,id,field_index(r,f));
            } while(take(",") && !at(")"));
            expect(")");
        }
#endif
        Names pending={0};
        check_record((RecordQuery){.op=CONSTRUCT_RECORD,.type=r,.id=id,.mutable=mutable,
                                   .supplied=&supplied,.pending=&pending});
        free(supplied.items);
        if(pending.count) {
            track_partial(n,pending);
        }
    } else if(factory(init)==r) {
        expect("("); expect(")");
        fprintf(out,"local_%zu=SEED_CHECK(v_",id); write_span(init); fputs("(s,depth+1));\n",out);
    } else {
        size_t from=local_index(init);
        if(record_type(local_record_type(locals.items[from]))!=r) value_failure("結構型別不符");
        require_live_record(locals.items[from]); require_complete(locals.items[from]);
        fprintf(out,"local_%zu=",id);
        if(take(".")) {
            expect("move"); expect("("); expect(")");
            emit_record_move(from,r);
        } else {
            if(r->owns_text) value_failure("字串結構需要顯式移交");
            fprintf(out,"local_%zu",from);
        }
        fputs(";\n",out);
    }
    if(mutable) append(&mutable_slots,n);
    append(&locals,n); append(&record_bindings,n); append(&binding_types,type);
}

/* Encode pure record fields in declaration order in an owned runtime node. */
static void append_record(size_t id,int kind) {
    SeedRecord *r=&records[kind-RECORD_LIST_BASE];
    if(reading_imported_entry && (size_t)(r-records)<imported_records) {
        if(!same(name(),qualified_module)) error("匯入結構需要模組名稱");
        expect(".");
    }
    if(!same(name(),r->name)) error("結構元素型別不符");
    size_t rid=(size_t)(r-records), temp=locals.count;
    fprintf(out,"{ SeedRecord%zu local_%zu={0};\n",rid,temp);
    Names supplied={0};
#ifdef VOILES_RECORD_FIELDS
    member_arguments(r,temp,&supplied,1);
#else
    expect("(");
    if(!take(")")) {
        do {
            Span f=name(); expect("=");
            if(contains(&supplied,f)) error("重複建構引數");
            append(&supplied,f); field_value(r,temp,field_index(r,f));
        } while(take(",") && !at(")"));
        expect(")");
    }
#endif
    check_record((RecordQuery){.op=CONSTRUCT_RECORD,.type=r,.id=temp,.element=1,.supplied=&supplied});
    free(supplied.items);
    fputs("AUTO_NODE item=node(RECORD,0,SEED_SITE);\n",out);
    for(size_t i=0;i<r->fields.count;i++) {
        const char *tag=is(r->types.items[i],"bool")?"BOOLEAN":is(r->types.items[i],"float")?"DECIMAL":"INTEGER";
        fprintf(out,"add_item(item,NULL,node(%s,local_%zu.f%zu,SEED_SITE),SEED_SITE);\n",tag,temp,i);
    }
    fprintf(out,"add_item(local_%zu,NULL,move_node(&item),SEED_SITE); }\n",id);
}
#endif
#include "record_methods.h"
