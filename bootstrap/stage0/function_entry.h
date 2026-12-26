/* 函式入口與已登錄簽章共用 function_headers.voil。每次宣告各有自己的游標與參數。 */
typedef struct {
    Span n, parameter, type;
    SeedRecord *record;
    const char *saved, *site;
    int asynchronous;
} FunctionEntry;

static int64_t function_entry_host(void *context,const char *op,const char *key) {
    FunctionEntry *e=context;
    if(!strcmp(op,"emit")) { fputs(key,out); return 0; }
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"scan_take")) return take(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"function_fact")) {
        if(!strcmp(key,"entry")) return 1;
        if(!strcmp(key,"single")) return single_source_io;
        if(!strcmp(key,"previous_factory")) return returned_record!=NULL;
        if(!strcmp(key,"rust")) return rust;
        if(!strcmp(key,"host")) return host_imported;
        if(!strcmp(key,"async")) return e->asynchronous;
        if(!strcmp(key,"alias")) return import_name_taken(e->n);
        if(!strcmp(key,"type_name")) return record_type(e->n)!=NULL;
        if(!strcmp(key,"known")) return contains(&functions,e->n);
        if(!strcmp(key,"global")) return contains(&single_globals,e->n);
        if(!strcmp(key,"scalar")) {
            SeedSignature *sig=signature_of(e->n);
            return sig && sig->scalar;
        }
        if(!strcmp(key,"shared")) return shared_text.count!=0;
        if(!strcmp(key,"main")) return is(e->n,"main");
        if(!strcmp(key,"record")) return e->record!=NULL;
        if(!strcmp(key,"owns_text")) return e->record->owns_text;
        if(!strcmp(key,"text_result")) return text_result;
        if(!strcmp(key,"factory")) return record_type(peek_word())!=NULL;
        if(!strcmp(key,"parameter")) return e->parameter.n!=0;
        abort();
    }
    if(strcmp(op,"function_step")) abort();
    if(!strcmp(key,"reset")) {
        diagnostic=(DiagnosticSite){0};
        delayed_names.count=delayed_sites.count=0;
        single_outer_return=0;
        none_result=decimal_result=text_result=collection_result=optional_result=seed_returns_bool=0;
        space();
        e->site=cursor;
    } else if(!strcmp(key,"clear_factory")) { returned_record=NULL; set_handler(0); }
    else if(!strcmp(key,"async")) e->asynchronous=1;
    else if(!strcmp(key,"name")) e->n=name();
    else if(!strcmp(key,"save")) e->saved=cursor;
    else if(!strcmp(key,"restore")) cursor=e->saved;
    else if(!strcmp(key,"space")) space();
    else if(!strcmp(key,"wait_entry")) {
        check_await(WAIT_ENTRY,e->n);
        append(&async_functions,e->n);
    } else if(!strcmp(key,"register")) { append(&functions,e->n); locals.count=0; }
    else if(!strcmp(key,"flags")) bool_vars.count=bool_consts.count=0;
    else if(!strcmp(key,"globals")) load_single_globals();
    else if(!strcmp(key,"parameter")) e->parameter=name();
    else if(!strcmp(key,"wait_raw")) check_await(WAIT_RAW_PARAMETER,peek_word());
    else if(!strcmp(key,"list")) {
        uses_nodes=uses_text=1;
        e->type=(Span){"list[int]",9};
        register_collection(e->parameter,1);
    } else if(!strcmp(key,"text")) {
        uses_text=1;
        e->type=(Span){"str",3};
        append(&text_locals,e->parameter);
    } else if(!strcmp(key,"type")) {
        e->record=visible_record(name());
        if(e->record) e->type=e->record->name;
    } else if(!strcmp(key,"symbol")) write_span(e->n);
    else if(!strcmp(key,"unwind")) owned_record_parameter=1;
    else if(!strcmp(key,"record_id")) fprintf(out,"%zu",(size_t)(e->record-records));
    else if(!strcmp(key,"record")) {
        append(&record_bindings,e->parameter);
        append(&binding_types,e->type);
    } else if(!strcmp(key,"wait_tail")) check_await(WAIT_TAIL,e->parameter);
    else if(!strcmp(key,"unary")) {
        append(&parameters,e->parameter);
        append(&parameter_types,e->type);
        append(&locals,e->parameter);
        append(&unary_functions,e->n);
    } else if(!strcmp(key,"shared")) {
        load_shared_slots();
    } else if(!strcmp(key,"wait_bool")) check_await(WAIT_RESULT,(Span){"bool",4});
    else if(!strcmp(key,"boolean")) { seed_returns_bool=1; append(&seed_bool_functions,e->n); }
    else if(!strcmp(key,"wait_text")) check_await(WAIT_TEXT,(Span){"str",3});
    else if(!strcmp(key,"text_result")) { text_result=uses_text=1; append(&text_results,e->n); }
    else if(!strcmp(key,"wait_factory")) check_await(WAIT_FACTORY,peek_word());
    else if(!strcmp(key,"factory")) {
        returned_record=record_type(name());
        set_handler(0);
        append(&factories,e->n);
        append(&factory_types,returned_record->name);
    } else abort();
    return 0;
}

static int read_function_entry(FunctionEntry *e) {
    SeedMachine machine={.context=e,.host=function_entry_host};
    switch(voiles_function_headers_entry(&machine)) {
        case 0: return 0;
        case 5: return 1; /* 結構形參的宣告與清理由 voil 產生。 */
        case 1: decimal_signature(e->n,e->parameter); return 1;
        case 2: list_signature(e->n,e->parameter); return 1;
        case 3: multi_signature(e->n,e->parameter,e->type); return 1;
        case 4: scalar_declaration(signature_of(e->n),e->asynchronous,e->site); return 1;
        case -1: error("main 不接受參數"); break;
        case -2: error("共享字串子集僅支援無參數函式"); break;
        case -3: error("清單參數需要原生輸出"); break;
        case -4: error("未支援的參數型別"); break;
        case -5: cursor=e->site; error("靜態錯誤: 首版入口 fn main() 必須標註 -> int"); break;
        case -6: reject_main_result(e->site,"main 必須返回 int"); break;
        case -7: reject_main_result(e->site,"需要整數入口"); break;
        case -8: error("結構工廠需要無參數函式"); break;
        case -9: error("語法錯誤: 首版頂層只接受 fn、const、var 宣告"); break;
        case -10: error("語法錯誤: 首版函式不得有參數"); break;
        case -11: reject_duplicate_function(e->n); break;
        case -12: error("重複頂層名稱"); break;
        default: abort();
    }
    abort();
}
