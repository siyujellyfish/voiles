/* A single sibling module stays alive until all source spans are released. */
static char *module_data;

static void entry_reference(Span expected) {
    if(!same(name(),expected)) error("名稱或型別不符");
}

static Span entry_binding(void) {
    Span n=name();
    fresh_name(n);
    expect(":");
    return n;
}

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
    fputs("int main(int argc,char **argv) {\nSeedMachine machine={0};\n",out);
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
    fputs("free(items.data);\nreturn seed_result(",out);
    integer_literal();
    fputs(");\n}\n",out);
    expect("}");
    if(!at_end()) error("入口後有多餘宣告");
}

static int parse_imported_entry(void) {
    const char *saved=cursor;
    if(!take("import") || at("host")) { cursor=saved; return 0; }
    Span module=name(), symbol={0}, alias={0};
    if(take("from")) {
        symbol=module;
        module=name();
        alias=take("as") ? name() : symbol;
        if(symbol.p[0]=='_' || is(alias,"main")) error("無效的匯入名稱");
    }
    const char *entry_file=file, *entry_source=source, *body=cursor;
    const char *slash=strrchr(file,'/');
    size_t prefix=slash ? (size_t)(slash-file)+1 : 0;
    char *path=malloc(prefix+module.n+sizeof ".voil");
    if(!path) error("記憶體不足");
    memcpy(path,file,prefix);
    memcpy(path+prefix,module.p,module.n);
    memcpy(path+prefix+module.n,".voil",sizeof ".voil");
    file=path;
    source=cursor=module_data=load(path);
    if(at("import")) error("種子只支援單層匯入");
    parse_program();
    if(contains(&functions,(Span){"main",4})) error("匯入模組不可包含 main");
    if(symbol.n) {
        if(!contains(&functions,symbol) || list_functions.count || record_count)
            error("具名匯入需要純量函式模組");
        for(size_t i=0;i<calls.count;i++)
            if(!contains(&functions,calls.items[i])) error("模組內有未知呼叫");
        for(size_t i=0;i<seed_bool_calls.count;i++)
            if(!contains(&functions,seed_bool_calls.items[i])) error("模組內有未知布林呼叫");
        imported_count=functions.count;
        append(&imported_symbols,symbol);
        append(&imported_aliases,alias);
    }
    file=entry_file;
    source=entry_source;
    cursor=body;
    free(path);
    if(symbol.n) {
        while(take("import")) {
            symbol=name(); expect("from");
            if(!same(module,name())) error("種子只支援一個來源模組");
            alias=take("as") ? name() : symbol;
            if(symbol.p[0]=='_' || !contains(&functions,symbol)) error("未知或私有函式");
            if(is(alias,"main") || contains(&imported_aliases,alias)) error("重複或無效匯入名稱");
            append(&imported_symbols,symbol);
            append(&imported_aliases,alias);
        }
        return 0;
    }
    entry_main(module);
    return 1;
}
