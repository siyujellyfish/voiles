static int simple_local_ahead(void) {
    if(!rust && !host_imported && (at("var") || at("const"))) return 1;
    return at_bool_binding() || at_record_binding() || at_decimal_binding() || at_text_binding() || at_native_statement();
}

#ifdef VOILES_BINDINGS
extern int64_t voiles_bindings_entry(SeedMachine *);

static int64_t binding_action(void *context,const char *op,const char *arg) {
    (void)context;
    (void)arg;
    if(!strcmp(op,"at_simple_local")) return simple_local_ahead();
    if(strcmp(op,"simple_local")) abort();
    const char *start=cursor;
    native_simple();
    if(cursor<=start) error("區域語句解析未前進");
    return 0;
}
#endif

extern int64_t voiles_seed_entry(SeedMachine *);
static int64_t parser_dispatch(void *context,const char *op,const char *arg) {
    if(!strcmp(op,"parser_phase")) return *(int *)context;
    if(!strcmp(op,"local_run")) {
        int phase=2, resume=0;
        SeedMachine local={.host=parser_dispatch,.context=&phase};
        if(run_source_unit(voiles_seed_entry,local,&resume,1)) abort();
        return 0;
    }
    if(!strcmp(op,"at")) return at(arg);
    if(!strcmp(op,"at_end")) return at_end();
    if(!strcmp(op,"is_bool_return")) return seed_returns_bool;
    if(!strcmp(op,"at_simple_local")) return simple_local_ahead();
    if(!strcmp(op,"at_bool_value")) return at_boolean_condition();
    if(!strcmp(op,"simple_local")) {
#ifdef VOILES_BINDINGS
        SeedMachine machine={.host=binding_action};
        int resume=0;
        if(run_source_unit(voiles_bindings_entry,machine,&resume,2)!=0) abort();
        return 0;
#else
        do { native_simple(); } while(!rust && simple_local_ahead());
#endif
    }
    else if(!strcmp(op,"seed_match")) { if(!native_match()) error("match 缺少返回"); }
    else if(!strcmp(op,"seed_with")) { if(!native_with()) error("元素借用區塊缺少返回"); }
    else if(!strcmp(op,"seed_try")) { if(!native_try()) error("例外處理缺少回傳"); }
    else if(!strcmp(op,"seed_single_global")) single_global();
    else if(!strcmp(op,"seed_record")) seed_record();
    else if(!strcmp(op,"seed_bool_result")) boolean_result();
    else if(!strcmp(op,"seed_bool_branch")) boolean_branch();
    else if(!strcmp(op,"seed_term")) term_chain(arg);
    else if(!strcmp(op,"seed_local")) begin_local();
    else if(!strcmp(op,"seed_local_end")) { end_local(); finish_declaration(); }
    else if(!strcmp(op,"seed_add")) additive_term(arg);
    else if(!strcmp(op,"seed_import")) import_host();
    else if(!strcmp(op,"seed_function")) begin_function();
    else if(!strcmp(op,"seed_open")) begin_body();
    else if(!strcmp(op,"seed_close")) end_body();
    else if(!strcmp(op,"seed_return")) begin_return();
    else if(!strcmp(op,"seed_return_end")) end_return();
    else if(!strcmp(op,"seed_if")) begin_if();
    else if(!strcmp(op,"seed_compare")) comparison();
    else if(!strcmp(op,"seed_branch")) branch();
    else if(!strcmp(op,"seed_else")) alternative();
    else if(!strcmp(op,"seed_end")) close_block();
    else error("此階段無法執行該宿主操作");
    return 0;
}
