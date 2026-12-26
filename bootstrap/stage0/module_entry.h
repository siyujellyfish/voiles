#ifdef VOILES_SHARED_DECLARATIONS
#include "event_unit.h"
extern int64_t voiles_shared_declarations_entry(SeedMachine *);
typedef struct { EventBudget budget; int strings; const char *saved; Span n; int64_t value; } SharedDecl;
static int64_t shared_host(void *context,const char *op,const char *key) {
    SharedDecl *d=context;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"shared_take")) return take(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(strcmp(op,"shared_step")) abort();
    if(!strcmp(key,"strings")) return d->strings;
    if(!strcmp(key,"more")) return take_event(&d->budget);
    if(!strcmp(key,"save")) d->saved=cursor;
    else if(!strcmp(key,"restore")) cursor=d->saved;
    else if(!strcmp(key,"name")) d->n=name();
    else if(!strcmp(key,"known_int")) return contains(&shared_ints,d->n);
    else if(!strcmp(key,"known_str")) return contains(&shared_text,d->n);
    else if(!strcmp(key,"value")) {
        d->value=case_integer(1);
        fputs("static int64_t shared_",out);
        write_span(d->n);
    } else if(!strcmp(key,"minimum")) return d->value==INT64_MIN;
    else if(!strcmp(key,"emit_min")) fputs("=INT64_MIN;\n",out);
    else if(!strcmp(key,"emit_value")) fprintf(out,"=INT64_C(%" PRId64 ");\n",d->value);
    else if(!strcmp(key,"bind_int")) append(&shared_ints,d->n);
    else if(!strcmp(key,"text")) uses_text=1;
    else if(!strcmp(key,"initializer")) {
        size_t id=shared_text.count;
        fprintf(out,"static Text *local_%zu;\nstatic void init_%zu(void) {local_%zu=",id,id,id);
    } else if(!strcmp(key,"literal")) { text_literal(0); fputs(";}\n",out); }
    else if(!strcmp(key,"bind_str")) append(&shared_text,d->n);
    else if(!strcmp(key,"local")) append(&text_locals,d->n);
    else if(!strcmp(key,"mutable")) append(&mutable_slots,d->n);
    else abort();
    return 0;
}
static void shared_declarations(int strings) {
    SharedDecl frame={.strings=strings};
    SeedMachine machine={.context=&frame,.host=shared_host};
    int result=(int)run_event_unit(voiles_shared_declarations_entry,machine,&frame.budget);
    if(result==-1) error("重複共享整數");
    if(result==-3) error("重複共享字串");
    if(result) abort();
}
static void read_shared_integers(void) { shared_declarations(0); }
static void read_shared_text(void) { shared_declarations(1); }
#else
static void read_shared_integers(void) {
    while(at("share")) {
        const char *saved=cursor;
        expect("share"); Span n=name(); expect(":");
        if(!take("int")) { cursor=saved; break; }
        if(contains(&shared_ints,n)) error("重複共享整數");
        expect("="); int64_t value=case_integer(1);
        fputs("static int64_t shared_",out); write_span(n);
        if(value==INT64_MIN) fputs("=INT64_MIN;\n",out);
        else fprintf(out,"=INT64_C(%" PRId64 ");\n",value);
        append(&shared_ints,n);
    }
}

static void read_shared_text(void) {
    if(at("share")) {
        uses_text=1;
        while(take("share")) {
            Span n=name();
            if(contains(&shared_text,n)) error("重複共享字串");
            expect(":"); expect("str"); expect("=");
            size_t id=shared_text.count;
            fprintf(out,"static Text *local_%zu;\nstatic void init_%zu(void) {local_%zu=",id,id,id);
            text_literal(0);
            fputs(";}\n",out);
            append(&shared_text,n); append(&text_locals,n); append(&mutable_slots,n);
        }
    }
}

#endif

static void entry_reference(Span expected) {
    if(!same(name(),expected)) error("名稱或型別不符");
}

#ifndef VOILES_MODULE_ENTRY
static Span entry_binding(void) {
    Span n=name();
    fresh_name(n);
    expect(":");
    return n;
}
#endif

#ifdef VOILES_MODULE_ENTRY
#include "seed_machine.h"
extern int64_t voiles_module_entry_entry(SeedMachine *);
typedef struct {
    Span module, binding, bytes, fn, index, alias, field;
    SeedRecord *record;
    uint64_t argument;
    size_t function, flag;
} ListEntry;

static int entry_fact(ListEntry *e,const char *key) {
    if(!strcmp(key,"flag")) return at_bool_binding();
    if(!strcmp(key,"duplicate_list")) return same(e->binding,e->bytes);
    if(!strcmp(key,"record")) {
        e->record=module_record(e->module,name());
        return e->record!=NULL;
    }
    if(!strcmp(key,"private_record")) return e->record->name.p[0]=='_';
    if(!strcmp(key,"function")) {
        e->fn=name();
        /* list_call 僅執行一次；保留首筆命中與原未命中哨兵。 */
        size_t found=first_name_index(&list_functions,e->fn);
        e->function=found==SIZE_MAX ? list_functions.count : found;
        return found!=SIZE_MAX;
    }
    if(!strcmp(key,"private_function")) return e->fn.p[0]=='_';
    if(!strcmp(key,"matches")) return same(list_results.items[e->function],e->record->name);
    if(!strcmp(key,"more")) return e->flag<list_flags[e->function];
    if(!strcmp(key,"duplicate_alias")) return same(e->binding,e->alias);
    if(!strcmp(key,"string")) return take("str");
    if(!strcmp(key,"private_field")) { e->field=name(); return e->field.p[0]=='_'; }
    abort();
}

static int64_t entry_host(void *context,const char *op,const char *key) {
    ListEntry *e=context;
    if(!strcmp(op,"at_end")) return at_end();
    if(!strcmp(op,"entry_fact")) return entry_fact(e,key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"entry_line")) { fprintf(out,"%s\n",key); return 0; }
    if(!strcmp(op,"entry_ref")) {
        if(!strcmp(key,"module")) entry_reference(e->module);
        else if(!strcmp(key,"bytes")) entry_reference(e->bytes);
        else if(!strcmp(key,"path") || !strcmp(key,"result")) entry_reference(output_name);
        else if(!strcmp(key,"index")) entry_reference(e->index);
        else if(!strcmp(key,"alias")) entry_reference(e->alias);
        else abort();
        return 0;
    }
    if(strcmp(op,"entry_step")) abort();
    if(!strcmp(key,"binding")) e->binding=name();
    else if(!strcmp(key,"fresh")) fresh_name(e->binding);
    else if(!strcmp(key,"argument")) e->argument=unsigned_literal();
    else if(!strcmp(key,"path")) {
        fprintf(out,"if ((uint64_t)(argc-1)<=UINT64_C(%" PRIu64 ")) { fputs(\"缺少引數\\n\",stderr); return 1; }\n",e->argument);
        output_name=e->binding;
    } else if(!strcmp(key,"comparison")) {
        const char *comparison=read_comparison();
        fputs("_Bool b_",out);
        write_span(e->binding);
        fprintf(out," = (argc-1) %s ",comparison);
    } else if(!strcmp(key,"integer")) integer_literal();
    else if(!strcmp(key,"bind_flag")) append(&bool_consts,e->binding);
    else if(!strcmp(key,"bytes")) e->bytes=e->binding;
    else if(!strcmp(key,"read"))
        fprintf(out,"SeedInts bytes=seed_read_bytes(argv[UINT64_C(%" PRIu64 ")+1]);\n",e->argument);
    else if(!strcmp(key,"call")) {
        fprintf(out,"SeedList%zu items = v_",(size_t)(e->record-records));
        write_span(e->fn);
        fputs("(&machine,0,bytes",out);
    } else if(!strcmp(key,"comma")) { ++e->flag; fputs(",",out); }
    else if(!strcmp(key,"boolean")) emit_bool_value();
    else if(!strcmp(key,"result")) output_name=e->binding;
    else if(!strcmp(key,"if")) fputs("if (",out);
    else if(!strcmp(key,"index")) {
        e->index=name();
        fresh_name(e->index);
        append(&locals,e->index);
    } else if(!strcmp(key,"alias")) { e->alias=name(); fresh_name(e->alias); }
    else if(!strcmp(key,"row")) print_row(e->binding);
    else if(!strcmp(key,"field")) {
        fprintf(out,"int64_t local_%zu=items.data[local_0].f%zu;\n",
                locals.count,field_index(e->record,e->field));
        append(&locals,e->binding);
    } else if(!strcmp(key,"return")) fputs("return seed_result(",out);
    else abort();
    return 0;
}

static void entry_main(Span module) {
    input_name=module;
    output_name=(Span){0};
    locals.count=0;
    ListEntry frame={.module=module};
    SeedMachine machine={.context=&frame,.host=entry_host};
    static const char *const errors[]={
        NULL,"重複清單名稱","未知或私有結構","未知或私有清單函式","清單返回型別不符",
        "重複借用名稱","私有欄位","入口後有多餘宣告"
    };
    int result=(int)voiles_module_entry_entry(&machine);
    if(result>0 || result<=-(int)(sizeof errors/sizeof *errors)) abort();
    if(result) error(errors[-result]);
}
#else
static void entry_flags(void) {
    while(at_bool_binding()) {
        expect("const");
        Span n=entry_binding();
        expect("bool"); expect("="); expect("argc"); expect("("); expect(")");
        const char *op=read_comparison();
        fputs("_Bool b_",out);
        write_span(n);
        fprintf(out," = (argc-1) %s ",op);
        integer_literal();
        fputs(";\n",out);
        append(&bool_consts,n);
    }
}

static SeedRecord *entry_call(Span module,Span bytes) {
    expect("list"); expect("["); entry_reference(module); expect(".");
    SeedRecord *record=module_record(module,name());
    if(!record || record->name.p[0]=='_') error("未知或私有結構");
    expect("]"); expect("="); entry_reference(module); expect(".");
    Span fn=name();
    size_t index=0;
    while(index<list_functions.count && !same(fn,list_functions.items[index])) ++index;
    if(index==list_functions.count || fn.p[0]=='_') error("未知或私有清單函式");
    if(!same(list_results.items[index],record->name)) error("清單返回型別不符");
    expect("("); entry_reference(bytes); expect("."); expect("move"); expect("("); expect(")");
    fprintf(out,"SeedList%zu items = v_",(size_t)(record-records));
    write_span(fn);
    fputs("(&machine,0,bytes",out);
    for(size_t i=0;i<list_flags[index];i++) {
        expect(",");
        fputs(",",out);
        emit_bool_value();
    }
    expect(")");
    fputs(");\n",out);
    return record;
}

static void entry_rows(SeedRecord *record) {
    expect("if"); expect("(");
    fputs("if (",out);
    emit_bool_value();
    expect(")"); expect("{");
    expect("for");
    Span index=name();
    fresh_name(index);
    append(&locals,index);
    expect("in"); expect("0"); expect(".."); expect("len"); expect("(");
    entry_reference(output_name); expect(")"); expect("{");
    expect("with"); entry_reference(output_name); expect("["); entry_reference(index);
    expect("]"); expect("as");
    Span alias=name();
    fresh_name(alias);
    expect("{");
    fputs(") { for (size_t local_0=0; local_0<items.count; ++local_0) {\n",out);
    for(;;) {
        expect("const");
        Span n=entry_binding();
        if(same(n,alias)) error("重複借用名稱");
        if(take("str")) { print_row(n); break; }
        expect("int"); expect("="); entry_reference(alias); expect(".");
        Span field=name();
        if(field.p[0]=='_') error("私有欄位");
        fprintf(out,"int64_t local_%zu=items.data[local_0].f%zu;\n",
                locals.count,field_index(record,field));
        append(&locals,n);
    }
    expect("}"); expect("}"); expect("}");
    fputs("} }\n",out);
}

static void entry_main(Span module) {
    input_name=module;
    output_name=(Span){0};
    locals.count=0;
    expect("fn"); expect("main"); expect("("); expect(")"); expect("->"); expect("int"); expect("{");
    expect("const");
    Span path=entry_binding();
    expect("str"); expect("="); expect("arg"); expect("(");
    uint64_t argument=unsigned_literal();
    expect(")");
    fputs("#include <signal.h>\nint main(int argc,char **argv) {\nSeedMachine machine={0};\n",out);
    fputs("if(signal(SIGPIPE,SIG_IGN)==SIG_ERR) { perror(\"signal\"); return 1; }\n",out);
    fprintf(out,"if ((uint64_t)(argc-1)<=UINT64_C(%" PRIu64 ")) { fputs(\"缺少引數\\n\",stderr); return 1; }\n",argument);
    /* Reserve the path name while parsing the flags and byte buffer. */
    output_name=path;
    entry_flags();
    expect("const");
    Span bytes=entry_binding();
    expect("list"); expect("["); expect("int"); expect("]"); expect("=");
    expect("read_bytes"); expect("("); entry_reference(path); expect(")");
    fprintf(out,"SeedInts bytes=seed_read_bytes(argv[UINT64_C(%" PRIu64 ")+1]);\n",argument);
    expect("var");
    Span result=entry_binding();
    if(same(result,bytes)) error("重複清單名稱");
    SeedRecord *record=entry_call(module,bytes);
    output_name=result;
    entry_rows(record);
    expect("return");
    fputs("free(items.data);\nif(fflush(stdout) || ferror(stdout)) seed_output_failure();\n",out);
    fputs("return seed_result(",out);
    integer_literal();
    fputs(");\n}\n",out);
    expect("}");
    if(!at_end()) error("入口後有多餘宣告");
}

#endif

#ifdef VOILES_MODULE_RULES
#include "indexed_unit.h"
extern int64_t voiles_module_rules_entry(SeedMachine *);
typedef struct {
    Span symbol, alias;
    const Names *table;
    size_t next, limit;
} ModuleQuery;

static int64_t module_host(void *context,const char *op,const char *key);
static int64_t module_range(const Names *table) {
    ModuleQuery q={.table=table};
    SeedMachine machine={.host=module_host,.context=&q};
    return run_indexed_unit(voiles_module_rules_entry,machine,&q.next,&q.limit,table->count,2048);
}

static int64_t module_host(void *context,const char *op,const char *key) {
    ModuleQuery *q=context;
    if(!strcmp(op,"module_next")) {
        if(!strcmp(key,"symbols")) return module_range(&imported_symbols);
        if(!strcmp(key,"calls")) return module_range(&calls);
        if(!strcmp(key,"bool_calls")) return module_range(&seed_bool_calls);
        if(strcmp(key,"item") || !q->table) abort();
        if(q->next==q->limit) return 0;
        q->symbol=q->table->items[q->next++];
        return 1;
    }
    if(strcmp(op,"module_fact")) abort();
    if(!strcmp(key,"range")) return q->table!=NULL;
    if(!strcmp(key,"symbol")) return q->table==&imported_symbols;
    if(!strcmp(key,"alias")) return q->alias.n!=0;
    if(!strcmp(key,"private")) return q->symbol.p[0]=='_';
    if(!strcmp(key,"main_alias")) return is(q->alias,"main");
    if(!strcmp(key,"duplicate")) return contains(&imported_aliases,q->alias);
    if(!strcmp(key,"has_main")) return contains(&functions,(Span){"main",4});
    if(!strcmp(key,"named")) return imported_symbols.count!=0;
    if(!strcmp(key,"list_functions")) return list_functions.count!=0;
    if(!strcmp(key,"decimal_functions")) return decimal_functions.count!=0;
    if(!strcmp(key,"function")) return contains(&functions,q->symbol);
    if(!strcmp(key,"record")) return record_type(q->symbol)!=NULL;
    if(!strcmp(key,"text")) return contains(&shared_text,q->symbol);
    if(!strcmp(key,"integer")) return contains(&shared_ints,q->symbol);
    abort();
}
static int module_rule(Span symbol,Span alias) {
    ModuleQuery q={.symbol=symbol,.alias=alias};
    SeedMachine machine={.host=module_host,.context=&q};
    return (int)voiles_module_rules_entry(&machine);
}
#else
static int module_rule(Span symbol,Span alias) {
    if(alias.n) return symbol.p[0]=='_' || is(alias,"main") || contains(&imported_aliases,alias);
    if(contains(&functions,(Span){"main",4})) return 2;
    if(imported_symbols.count && (list_functions.count || decimal_functions.count)) return 3;
    for(size_t i=0;i<imported_symbols.count;i++) {
        Span n=imported_symbols.items[i];
        if(!contains(&functions,n) && !record_type(n) &&
           !contains(&shared_text,n) && !contains(&shared_ints,n)) return 4;
    }
    for(size_t i=0;i<calls.count;i++) if(!contains(&functions,calls.items[i])) return 5;
    for(size_t i=0;i<seed_bool_calls.count;i++) if(!contains(&functions,seed_bool_calls.items[i])) return 6;
    return 0;
}
#endif

static void check_module(Span symbol,Span alias) {
    static const char *const messages[]={
        NULL, "無效或重複的匯入名稱", "匯入模組不可包含 main",
        "具名匯入需要整數、布林或字串函式模組", "未知模組成員",
        "模組內有未知呼叫", "模組內有未知布林呼叫"
    };
    int result=module_rule(symbol,alias);
    if(result<0 || result>=(int)(sizeof messages/sizeof *messages)) abort();
    if(result) error(messages[result]);
}

#ifdef VOILES_IMPORTS
#include "event_unit.h"
#endif
typedef struct {
#ifdef VOILES_IMPORTS
    EventBudget budget;
    int records;
#endif
    size_t current, ordered, next, binding;
    Span module, symbol;
    const char *site;
    SeedModule *known, *cycle;
} ImportFrame;

/* 索引在擴容後仍有效。DFS 完成後才把 active_module 指向固定的表。 */
static size_t add_module(Span n,const char *path,const char *data,size_t parent) {
    size_t id=module_names.count, capacity=module_names.capacity;
    append(&module_names,n);
    if(capacity!=module_names.capacity) {
        if(module_names.capacity>SIZE_MAX/sizeof *modules) error("模組過多");
        SeedModule *p=realloc(modules,module_names.capacity*sizeof *p);
        if(!p) error("記憶體不足");
        modules=p;
    }
    modules[id]=(SeedModule){.path=path,.data=data,.body=data,.parent=parent};
    return id;
}

static void use_module(size_t i) {
    file=modules[i].path;
    source=modules[i].data;
    cursor=modules[i].body;
}

static void open_import(ImportFrame *frame) {
    Span module=frame->module;
    const char *slash=strrchr(file,'/');
    size_t prefix=slash ? (size_t)(slash-file)+1 : 0;
    char *path=malloc(prefix+module.n+sizeof ".voil");
    if(!path) error("記憶體不足");
    memcpy(path,file,prefix);
    memcpy(path+prefix,module.p,module.n);
    memcpy(path+prefix+module.n,".voil",sizeof ".voil");
    import_file=file; import_source=source; import_site=frame->site;
    char *data=load(path);
    import_file=NULL;
    modules[frame->current].body=cursor;
    modules[frame->current].child=module_names.count;
    frame->current=add_module(module,path,data,frame->current);
    use_module(frame->current);
}

static void select_module(ImportFrame *f) {
    size_t id=modules[f->next].order;
    active_module=&modules[id];
    use_module(id);
    imported_symbols.count=0;
    imported_aliases=active_module->aliases;
    f->binding=0;
    imported_records=record_count;
    imported_count=active_module->functions_begin=functions.count;
    imported_text_count=active_module->texts_begin=shared_text.count;
    active_module->ints_begin=shared_ints.count;
    reading_imported_entry=imported_records || imported_count || imported_text_count || shared_ints.count;
    diagnostic=(DiagnosticSite){0};
}

static void bind_import(size_t i) {
    Span n=active_module->symbols.items[i], owner=active_module->owners.items[i];
    SeedRecord *r=module_record(owner,n);
    if(r) n=r->name;
    else if(exported_index(owner,&functions,n)==SIZE_MAX &&
            exported_index(owner,&shared_ints,n)==SIZE_MAX &&
            exported_index(owner,&shared_text,n)==SIZE_MAX) {
        if(public_cli) {
            cursor=active_module->alias_sites.items[i].p;
            error("靜態錯誤: 找不到可匯入的公開宣告");
        }
        cursor=n.p;
        error("未知模組成員");
    }
    append(&imported_symbols,n);
}

static int import_action(ImportFrame *f,const char *key) {
    if(!strcmp(key,"module")) {
        space(); f->site=cursor;
        expect("import");
        f->module=name();
    } else if(!strcmp(key,"named")) {
        f->symbol=f->module;
        f->module=name();
    } else if(!strcmp(key,"alias") || !strcmp(key,"original") || !strcmp(key,"qualified")) {
        SeedModule *m=&modules[f->current];
        int qualified=!strcmp(key,"qualified");
        if(public_cli && !strcmp(key,"original")) {
            cursor=f->module.p+f->module.n;
            cursor+=strspn(cursor," \t");
            error("語法錯誤: 具名匯入需要 as 別名");
        }
        Span alias=qualified ? f->module : !strcmp(key,"alias") ? name() : f->symbol;
        if(contains(&m->qualifiers,alias) || contains(&m->aliases,alias)) {
            if(public_cli) { cursor=f->site; error("靜態錯誤: 匯入名稱已宣告"); }
            error("無效或重複的匯入名稱");
        }
        if(qualified) append(&m->qualifiers,alias);
        else {
            if(public_cli && f->symbol.p[0]=='_') {
                cursor=f->site;
                error("靜態錯誤: 找不到可匯入的公開宣告");
            }
            check_module(f->symbol,alias);
            if(public_cli) append(&m->alias_sites,(Span){f->site,0});
            append(&m->aliases,alias);
            append(&m->symbols,f->symbol);
            append(&m->owners,f->module);
        }
        f->known=module_for(f->module);
    } else if(!strcmp(key,"cycle")) {
        size_t line,column;
        voiles_position(source,f->site,&line,&column);
        fprintf(stderr,"%s:%zu:%zu: 循環匯入：%s",file,line,column,f->known->path);
        f->cycle=f->known;
    } else if(!strcmp(key,"link")) {
        f->cycle=&modules[f->cycle->child];
        fprintf(stderr," → %s",f->cycle->path);
    } else if(!strcmp(key,"open")) open_import(f);
    else if(!strcmp(key,"finish")) {
        SeedModule *m=&modules[f->current];
        m->body=cursor;
        m->finished=1;
        modules[f->ordered++].order=f->current;
        f->current=m->parent;
        if(f->current!=SIZE_MAX) use_module(f->current);
    } else if(!strcmp(key,"select")) select_module(f);
    else if(!strcmp(key,"bind")) bind_import(f->binding++);
    else if(!strcmp(key,"shared")) {
        read_shared_integers();
        read_shared_text();
    } else if(!strcmp(key,"record")) seed_record();
    else if(!strcmp(key,"signatures")) scan_scalar_signatures();
    else if(!strcmp(key,"parse")) parse_program();
    else if(!strcmp(key,"validate")) check_module((Span){0},(Span){0});
    else if(!strcmp(key,"advance")) {
        active_module->functions_end=functions.count;
        active_module->texts_end=shared_text.count;
        active_module->ints_end=shared_ints.count;
        active_module=NULL;
        ++f->next;
    } else if(!strcmp(key,"entry")) {
        if(module_names.count!=2 || active_module->qualifiers.count!=1) error("清單入口需要單一相鄰模組");
        entry_main(active_module->qualifiers.items[0]);
        return 1;
    } else abort();
    return 0;
}

#ifdef VOILES_IMPORTS
#include "seed_machine.h"
extern int64_t voiles_imports_entry(SeedMachine *);
static int64_t import_dispatch(void *context,const char *op,const char *key) {
    ImportFrame *f=context;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"import_take")) return take(key);
    if(!strcmp(op,"import_action")) {
        if(strcmp(key,"records")) return import_action(f,key);
        ImportFrame records={.records=1};
        SeedMachine machine={.context=&records,.host=import_dispatch};
        return run_event_unit(voiles_imports_entry,machine,&records.budget);
    }
    if(strcmp(op,"import_fact")) abort();
    if(!strcmp(key,"records")) return f->records;
    if(!strcmp(key,"more")) return take_event(&f->budget);
    if(!strcmp(key,"cycle")) return f->cycle!=NULL;
    if(!strcmp(key,"link")) return f->cycle!=&modules[f->current];
    if(!strcmp(key,"discover")) return f->current!=SIZE_MAX;
    if(!strcmp(key,"known")) return f->known!=NULL;
    if(!strcmp(key,"finished")) return f->known->finished;
    if(!strcmp(key,"pending")) return f->next<f->ordered;
    if(!strcmp(key,"select")) return active_module==NULL;
    if(!strcmp(key,"binding")) return f->binding<active_module->aliases.count;
    if(!strcmp(key,"named")) return imported_symbols.count!=0;
    if(!strcmp(key,"root")) return active_module==modules;
    if(!strcmp(key,"lists")) return list_functions.count!=0;
    abort();
}
static int read_import(ImportFrame *f) {
    SeedMachine machine={.context=f,.host=import_dispatch};
    return (int)run_event_unit(voiles_imports_entry,machine,&f->budget);
}
#else
static int read_import(ImportFrame *f) {
    while(f->current!=SIZE_MAX) {
        if(!at("import")) { import_action(f,"finish"); continue; }
        import_action(f,"module");
        if(take("from")) {
            import_action(f,"named");
            import_action(f,take("as")?"alias":"original");
        } else import_action(f,"qualified");
        if(!f->known) import_action(f,"open");
        else if(!f->known->finished) {
            import_action(f,"cycle");
            while(f->cycle!=&modules[f->current]) import_action(f,"link");
            return -1;
        }
    }
    while(f->next<f->ordered) {
        import_action(f,"select");
        while(f->binding<active_module->aliases.count) import_action(f,"bind");
        if(imported_symbols.count) import_action(f,"validate");
        if(active_module==modules) return list_functions.count ? import_action(f,"entry") : 0;
        import_action(f,"shared");
        while(at("struct")) import_action(f,"record");
        import_action(f,"signatures");
        import_action(f,"parse");
        import_action(f,"validate");
        import_action(f,"advance");
    }
    return 0;
}
#endif

static int parse_imported_entry(void) {
    space();
    const char *start=cursor;
    int imports=take("import") && !at("host");
    cursor=start;
    if(!imports) return 0;
    const char *base=strrchr(file,'/');
    base=base ? base+1 : file;
    size_t length=strlen(base);
    if(length>=5 && !strcmp(base+length-5,".voil")) length-=5;
    add_module((Span){base,length},file,source,SIZE_MAX);
    ImportFrame frame={0};
    int result=read_import(&frame);
    if(result==-1) { fprintf(stderr," → %s\n",frame.known->path); exit(1); }
    if(result<0) abort();
    return result;
}

static void release_module(size_t i) {
    SeedModule *m=&modules[i];
    /* 入口的路徑由 argv 借入，來源由驅動最後釋放。 */
    if(i) { free((void *)m->path); free((void *)m->data); }
    free(m->qualifiers.items); free(m->aliases.items);
    free(m->symbols.items); free(m->owners.items); free(m->alias_sites.items);
}
