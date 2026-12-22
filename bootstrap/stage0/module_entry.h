/* A single sibling module stays alive until all source spans are released. */
static char *module_data, *module_path;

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
#include "seed_runtime.h"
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
        e->record=record_type(name());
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
    SeedRecord *record=record_type(name());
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
    if(!imported_symbols.count) return 0;
    if(list_functions.count || decimal_functions.count) return 3;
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
    const char *pass;
#endif
    Span module, symbol;
    const char *site, *entry_file, *entry_source, *body;
    char *path;
} ImportFrame;

static void open_import(ImportFrame *frame) {
    Span module=frame->module;
    frame->entry_file=file;
    frame->entry_source=source;
    frame->body=cursor;
    const char *slash=strrchr(file,'/');
    size_t prefix=slash ? (size_t)(slash-file)+1 : 0;
    char *path=malloc(prefix+module.n+sizeof ".voil");
    if(!path) error("記憶體不足");
    memcpy(path,file,prefix);
    memcpy(path+prefix,module.p,module.n);
    memcpy(path+prefix+module.n,".voil",sizeof ".voil");
    import_file=file; import_source=source; import_site=frame->site;
    file=frame->path=path;
    source=cursor=module_data=load(path);
    import_file=NULL;
}

static int import_action(ImportFrame *frame,const char *key) {
    if(!strcmp(key,"module")) frame->module=name();
    else if(!strcmp(key,"named")) {
        frame->symbol=frame->module;
        frame->module=name();
    } else if(!strcmp(key,"next")) {
        expect("import");
        frame->symbol=name();
        expect("from");
        entry_reference(frame->module);
    } else if(!strcmp(key,"alias") || !strcmp(key,"original")) {
        Span alias=!strcmp(key,"alias") ? name() : frame->symbol;
        check_module(frame->symbol,alias);
        append(&imported_symbols,frame->symbol);
        append(&imported_aliases,alias);
    } else if(!strcmp(key,"open")) open_import(frame);
    else if(!strcmp(key,"shared")) {
        read_shared_integers();
        read_shared_text();
        imported_text_count=shared_text.count;
    } else if(!strcmp(key,"record")) seed_record();
    else if(!strcmp(key,"signatures")) {
        imported_records=record_count;
        scan_scalar_signatures();
    } else if(!strcmp(key,"parse")) parse_program();
    else if(!strcmp(key,"validate")) check_module((Span){0},(Span){0});
    else if(!strcmp(key,"remember")) imported_count=functions.count;
    else if(!strcmp(key,"restore")) {
        file=frame->entry_file;
        source=frame->entry_source;
        cursor=frame->body;
        module_path=frame->path;
        reading_imported_entry=1;
    } else if(!strcmp(key,"qualified")) {
        qualified_module=frame->module;
        imported_count=functions.count;
    } else if(!strcmp(key,"entry")) {
        entry_main(frame->module);
        return 1;
    } else abort();
    return 0;
}

#ifdef VOILES_IMPORTS
#include "seed_runtime.h"
extern int64_t voiles_imports_entry(SeedMachine *);
static int64_t import_dispatch(void *context,const char *op,const char *key) {
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"import_take")) return take(key);
    ImportFrame *frame=context;
    if(!strcmp(op,"import_action")) {
        if(strcmp(key,"bindings") && strcmp(key,"records")) return import_action(frame,key);
        if(frame->pass) abort();
        frame->pass=key;
        SeedMachine machine={.context=frame,.host=import_dispatch};
        int64_t result=run_event_unit(voiles_imports_entry,machine,&frame->budget);
        frame->pass=NULL;
        return result;
    }
    if(strcmp(op,"import_fact")) abort();
    if(!strcmp(key,"bindings") || !strcmp(key,"records")) return frame->pass && !strcmp(key,frame->pass);
    if(!strcmp(key,"more")) return take_event(&frame->budget);
    if(!strcmp(key,"named")) return imported_symbols.count!=0;
    if(!strcmp(key,"lists")) return list_functions.count!=0;
    abort();
}
static int read_import(ImportFrame *frame) {
    SeedMachine machine={.context=frame,.host=import_dispatch};
    return (int)voiles_imports_entry(&machine);
}
#else
static int read_import(ImportFrame *frame) {
    import_action(frame,"module");
    if(take("from")) {
        import_action(frame,"named");
        import_action(frame,take("as")?"alias":"original");
        while(at("import")) {
            import_action(frame,"next");
            import_action(frame,take("as")?"alias":"original");
        }
    }
    import_action(frame,"open");
    if(at("import")) return -1;
    import_action(frame,"shared");
    while(at("struct")) import_action(frame,"record");
    import_action(frame,"signatures");
    import_action(frame,"parse");
    import_action(frame,"validate");
    if(imported_symbols.count) import_action(frame,"remember");
    import_action(frame,"restore");
    if(imported_symbols.count) return 0;
    return import_action(frame,list_functions.count?"entry":"qualified");
}
#endif

static int parse_imported_entry(void) {
    space();
    ImportFrame frame={.site=cursor};
    if(!take("import") || at("host")) { cursor=frame.site; return 0; }
    int result=read_import(&frame);
    if(result<0) error("種子只支援單層匯入");
    return result;
}
