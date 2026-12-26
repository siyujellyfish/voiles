/* Argument temporaries follow source order; the final call follows the
   declaration order. Each owned string is transferred exactly once. */
typedef struct {
    Span function;
    Names names, types;
    int scalar;
    Span result;
} SeedSignature;
static SeedSignature *signatures;
static Names source_function_names;
static size_t signature_count;
static unsigned call_depth;
static int none_result;

static Span signature_name(const void *data,size_t i) {
    return ((const SeedSignature *)data)[i].function;
}
static SeedSignature *signature_of(Span n) {
    size_t i=first_name_scan(signature_count,n,signature_name,signatures,NULL,NULL);
    return i==SIZE_MAX ? NULL : &signatures[i];
}

static void skip_block(void);
/* 下標為候選遮罩，空格保留給尚未開放的簽章。 */
static const char *const optional_types[9]={
    [1]="Optional[int]", [2]="Optional[bool]", [3]="Optional[int,bool]",
    [4]="Optional[str]", [8]="Optional[float]"
};
static int optional_signature_mask(Span t) {
#ifdef VOILES_LOCAL_RULES
    return (int)fixed_name_id(t,optional_types+1,sizeof optional_types/sizeof optional_types[0]-1);
#else
    for(int mask=1;mask<=8;mask++)
        if(optional_types[mask] && is(t,optional_types[mask])) return mask;
    return 0;
#endif
}
#ifdef VOILES_OPTIONAL_RULES
static int64_t signature_probe_host(void *context,const char *op,const char *key) {
    if(!strcmp(op,"optional_take")) return take(key);
    if(strcmp(op,"optional_fact")) abort();
    if(!strcmp(key,"scan")) return OPTIONAL_SIGNATURE;
    if(!strcmp(key,"collection")) {
        int *kind=context;
        *kind=scan_collection_type();
        return *kind;
    }
    if(!strcmp(key,"record_base")) return RECORD_LIST_BASE;
    abort();
}
#endif

static Span scan_signature_type(void) {
    const char *saved=cursor;
#ifdef VOILES_OPTIONAL_RULES
    int kind=0;
    SeedMachine machine={.context=&kind,.host=signature_probe_host};
    int64_t result=voiles_optional_rules_entry(&machine);
    if(result>0) {
        if(result>8 || !optional_types[result]) abort();
        return (Span){optional_types[result],strlen(optional_types[result])};
    }
    if(result==-1) {
        if(kind<=0 || kind>=RECORD_LIST_BASE) abort();
        return (Span){collection_types[kind],strlen(collection_types[kind])};
    }
    if(result==-2) {
        if(kind<RECORD_LIST_BASE || (size_t)(kind-RECORD_LIST_BASE)>=record_count) abort();
        return records[kind-RECORD_LIST_BASE].name;
    }
    if(result) abort();
#else
    if(take("Optional")) {
        int mask=scan_optional_candidates();
        if(mask>0 && mask<=8 && optional_types[mask])
            return (Span){optional_types[mask],strlen(optional_types[mask])};
        cursor=saved;
        return (Span){0};
    }
    int k=scan_collection_type();
    if(k>=RECORD_LIST_BASE) return records[k-RECORD_LIST_BASE].name;
    if(k) return (Span){collection_types[k],strlen(collection_types[k])};
#endif
    /* Optional 探測可能已略過空白或註解，兩條路徑失敗都須完整退回。 */
    cursor=saved;
    return (Span){0};
}
#ifdef VOILES_SIGNATURE_OUTPUT
static int node_signature_type(Span t);
#else
static int node_signature_type(Span t) {
    return collection_type_kind(t) || optional_signature_mask(t);
}
#endif

static void store_signature(SeedSignature sig) {
    SeedSignature *next=realloc(signatures,(signature_count+1)*sizeof *next);
    if(!next) error("記憶體不足");
    signatures=next;
    signatures[signature_count++]=sig;
}

/* 匯入模組與本檔同名的函式仍由正式宣告檢查拒絕。
   預掃描不以匯入簽章覆蓋本檔，也不搶先回報後面的宣告。 */
static int imported_signature(Span n) {
    return public_cli && active_module && first_name_prefix(&functions,n,imported_count)!=SIZE_MAX;
}
static void reject_hidden_call(Span target) {
    const char *saved=cursor;
    if(imported_signature(target) && contains(&source_function_names,target) &&
       uninitialized.count && take("(")) {
        Span arg=peek_word();
        if(arg.n) {
            cursor=arg.p+arg.n;
            if(at(")") || at(",")) require_initialized(arg);
        }
    }
    cursor=saved;
    error("不可直接呼叫未匯入的模組函式");
}

static void reject_duplicate_function(Span n) {
    if(public_cli && !single_source_io && !host_imported &&
       first_name_index(&functions,n)>=imported_count && contains(&functions,n)) {
        /* 已讀取第二個名稱，參考前端在同檔重複宣告的函式本體之後回報。 */
        const char *saved=cursor;
        while(!at("{") && !at("}") && !at("fn") && scan_seed_symbol(NULL)) {}
        if(at("{")) {
            skip_block();
            cursor+=strspn(cursor," \t");
            error("語法錯誤: 不得重複宣告函式名稱");
        }
        cursor=saved;
    }
    error("重複函式");
}

static void duplicate_parameter(Span parameter) {
    if(public_cli && !single_source_io && !host_imported) {
        cursor=parameter.p+parameter.n;
        space();
        error("語法錯誤: 函式參數名稱不得重複");
    }
    error("重複形參");
}

#ifdef VOILES_HEADER_SCAN
#include "event_unit.h"
extern int64_t voiles_header_scan_entry(SeedMachine *);
typedef struct {
    SeedSignature sig;
    Span parameter, type;
    const char *saved;
    int text_parameter;
} HeaderScan;
typedef struct {
    HeaderScan *frame;
    EventBudget budget;
    int parameters,started;
} HeaderPass;
static int64_t run_header_scan(HeaderScan *frame,int parameters);
static int64_t header_scan_host(void *context,const char *op,const char *key) {
    HeaderPass *pass=context;
    HeaderScan *f=pass->frame;
    SeedSignature *sig=&f->sig;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"scan_take")) return take(key);
    if(!strcmp(op,"scan_type")) {
        if(!strcmp(key,"node")) f->type=scan_signature_type();
        else if(take(key)) f->type=(Span){key,strlen(key)};
        else return 0;
        return f->type.n!=0;
    }
    if(strcmp(op,"scan_step")) abort();
    if(!strcmp(key,"parameters")) return pass->parameters;
    if(!strcmp(key,"more")) return take_event(&pass->budget);
    if(!strcmp(key,"first")) {
        int first=!pass->started;
        pass->started=1;
        return first;
    }
    if(!strcmp(key,"read_parameters")) {
        if(pass->parameters) abort();
        return run_header_scan(f,1);
    }
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"end")) { space(); return !*cursor; }
    if(!strcmp(key,"block")) { skip_block(); return 0; }
    if(!strcmp(key,"symbol")) return scan_seed_symbol("字串未結束");
    if(!strcmp(key,"begin")) {
        f->saved=cursor;
        f->text_parameter=0;
        *sig=(SeedSignature){.function=name(),.scalar=1};
        append(&source_function_names,sig->function);
        return 0;
    }
    if(!strcmp(key,"discard")) {
        free(sig->names.items);
        free(sig->types.items);
        cursor=f->saved;
        return 0;
    }
    if(!strcmp(key,"known")) {
        if(!signature_of(sig->function)) return 0;
        return imported_signature(sig->function) ? 2 : 1;
    }
    if(!strcmp(key,"text")) return is(f->type,"str");
    if(!strcmp(key,"remember_text")) { append(&text_results,sig->function); return 0; }
    if(!strcmp(key,"commit")) {
        sig->result=f->type;
        sig->scalar=!f->text_parameter;
        store_signature(*sig);
        return 0;
    }
    if(!strcmp(key,"name")) { f->parameter=name(); return 1; }
    if(!strcmp(key,"duplicate")) return contains(&sig->names,f->parameter);
    if(!strcmp(key,"text_parameter")) return f->text_parameter;
    if(!strcmp(key,"public")) return public_cli;
    if(!strcmp(key,"append")) {
        if(is(f->type,"str")) f->text_parameter=1;
        append(&sig->names,f->parameter);
        append(&sig->types,f->type);
        return 1;
    }
    if(!strcmp(key,"count")) return (int64_t)sig->names.count;
    if(!strcmp(key,"node")) return node_signature_type(f->type);
    if(!strcmp(key,"none")) return is(f->type,"none");
    if(!strcmp(key,"records")) return collection_type_kind(f->type)>=RECORD_LIST_BASE;
    if(!strcmp(key,"first_list")) return sig->types.count && is(sig->types.items[0],"list[int]");
    abort();
}
static int64_t run_header_scan(HeaderScan *frame,int parameters) {
    HeaderPass pass={.frame=frame,.parameters=parameters};
    SeedMachine machine={.context=&pass,.host=header_scan_host};
    return run_event_unit(voiles_header_scan_entry,machine,&pass.budget);
}
static void scan_scalar_signatures(void) {
    source_function_names.count=0;
    const char *saved=cursor;
    HeaderScan frame={0};
    switch(run_header_scan(&frame,0)) {
        case 0: cursor=saved; return;
        case -1: duplicate_parameter(frame.parameter); break;
        case -4: error("重複函式"); break;
        default: abort();
    }
}
#else
/* Collect only ordinary scalar headers. The real parser still validates
   each declaration and body; the table makes forward calls typed before
   argument emission. Resource signatures keep their existing path. */
static int scan_scalar_header(void) {
    const char *saved=cursor;
    int text_parameter=0;
    SeedSignature sig={.function=name(),.scalar=1};
    append(&source_function_names,sig.function);
    if(!take("(")) goto skip;
    do {
        if(at(")")) break;
        Span n=name(), kind;
        if(!take(":")) goto skip;
        if(take("int")) kind=(Span){"int",3};
        else if(take("float")) kind=(Span){"float",5};
        else if(take("bool")) kind=(Span){"bool",4};
        else if(take("str")) { kind=(Span){"str",3}; text_parameter=1; }
        else {
            kind=scan_signature_type();
            if(!kind.n) goto skip;
        }
        if(contains(&sig.names,n)) duplicate_parameter(n);
        append(&sig.names,n);
        append(&sig.types,kind);
    } while(take(","));
    if(!take(")") || !take("->")) goto skip;
    if(take("int")) sig.result=(Span){"int",3};
    else if(take("none")) sig.result=(Span){"none",4};
    else if(take("str")) sig.result=(Span){"str",3};
    else if(take("bool")) sig.result=(Span){"bool",4};
    else {
        sig.result=scan_signature_type();
        if(!sig.result.n) goto skip;
    }
    sig.scalar=!text_parameter;
    if((text_parameter && (sig.names.count==1 || !public_cli)) || (!sig.names.count && !node_signature_type(sig.result) && !is(sig.result,"none"))) {
        if(is(sig.result,"str") && at("{")) append(&text_results,sig.function);
        goto skip;
    }
    if(collection_type_kind(sig.result)>=RECORD_LIST_BASE && sig.types.count>1 &&
       is(sig.types.items[0],"list[int]")) goto skip;
    if(!at("{")) goto skip;
    if(signature_of(sig.function)) {
        if(imported_signature(sig.function)) goto skip;
        error("重複函式");
    }
    store_signature(sig);
    if(is(sig.result,"str")) append(&text_results,sig.function);
    return 1;
skip:
    free(sig.names.items); free(sig.types.items);
    cursor=saved;
    return 0;
}

static void scan_scalar_signatures(void) {
    source_function_names.count=0;
    if(rust || at("import")) return;
    const char *saved=cursor;
    for(;;) {
        space();
        if(!*cursor) break;
        if(take("fn")) { (void)scan_scalar_header(); continue; }
        if(*cursor=='{') { skip_block(); continue; }
        (void)scan_seed_symbol("字串未結束");
    }
    cursor=saved;
}

#endif
#include "await_rules.h"

/* 透過原有的形參續讀逐項核對。預讀已登記時不再建立第二份參數表。 */
static void mixed_parameter(SeedSignature *draft,const SeedSignature *known,size_t index,Span n,Span type) {
    if(known) {
        if(index>=known->names.count || !same(known->names.items[index],n) ||
           !(type.n ? same(known->types.items[index],type) : is(known->types.items[index],"int")))
            error("多參數簽章不符");
    } else {
        append(&draft->names,n);
        append(&draft->types,type);
    }
    append(&multi_parameters,n);
    append(&locals,n);
}

#ifdef VOILES_FUNCTION_HEADERS
#include "indexed_unit.h"
#include "event_unit.h"
extern int64_t voiles_function_headers_entry(SeedMachine *);
typedef struct {
    SeedSignature *sig;
    const SeedSignature *known;
    size_t index, limit;
    Span n, type;
    EventBudget budget;
    int asynchronous, phase, scanned;
} FunctionHeader;

static int64_t function_host(void *context,const char *op,const char *key) {
    FunctionHeader *h=context;
    SeedSignature *sig=h->sig;
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"scan_take")) return take(key);
    if(!strcmp(op,"function_fact")) {
        if(!strcmp(key,"entry")) return 0;
        if(!strcmp(key,"phase")) return h->phase;
        if(!strcmp(key,"more")) return take_event(&h->budget);
        if(!strcmp(key,"typed")) return h->type.n!=0;
        if(!strcmp(key,"main")) return is(sig->function,"main");
        if(!strcmp(key,"shared")) return shared_text.count!=0;
        if(!strcmp(key,"async")) return h->asynchronous;
        if(!strcmp(key,"first")) return h->index==1;
        if(!strcmp(key,"optional")) return optional_signature_mask(h->type);
        if(!strcmp(key,"collection")) return collection_type_kind(h->type);
        return is(h->type,key);
    }
    if(strcmp(op,"function_step")) abort();
    if(!strcmp(key,"next")) {
        if(h->index==h->limit) return 0;
        if(h->index>=sig->names.count) abort();
        h->type=sig->types.items[h->index++];
        return 1;
    }
    if(!strcmp(key,"name")) {
        h->n=name();
        return same(h->n,sig->names.items[h->index-1]);
    }
    if(!strcmp(key,"unique")) { h->n=name(); return !contains(&locals,h->n); }
    if(!strcmp(key,"read_type")) h->type=name();
    else if(!strcmp(key,"text_local")) { uses_text=1; append(&text_locals,h->n); }
    else if(!strcmp(key,"append")) {
        mixed_parameter(sig,h->known,h->index++,h->n,h->type);
    } else if(!strcmp(key,"result")) { h->type=sig->result; seed_returns_bool=0; }
    else if(!strcmp(key,"wait_parameter")) check_await(WAIT_PARAMETER,h->type);
    else if(!strcmp(key,"wait_result")) check_await(WAIT_RESULT,h->type);
    else if(!strcmp(key,"bool")) { expect("bool"); append(&bool_consts,h->n); }
    else if(!strcmp(key,"float")) { expect("float"); append(&decimal_locals,h->n); uses_decimal=1; }
    else if(!strcmp(key,"local")) append(&locals,h->n);
    else if(!strcmp(key,"candidates")) return h->scanned=scan_optional_candidates();
    else if(!strcmp(key,"scan_collection")) return h->scanned=scan_collection_type();
    else if(!strcmp(key,"optional") || !strcmp(key,"return_optional")) {
        if(!strcmp(key,"optional")) register_optional(h->n,h->scanned);
        else optional_result=h->scanned;
        uses_nodes=uses_text=1;
    } else if(!strcmp(key,"collection")) register_collection(h->n,h->scanned);
    else if(!strcmp(key,"return_collection")) {
        collection_result=h->scanned;
        uses_nodes=uses_text=1;
    } else if(!strcmp(key,"return_bool")) {
        expect("bool"); seed_returns_bool=1; append(&seed_bool_functions,sig->function);
    } else if(!strcmp(key,"return_none")) { expect("none"); none_result=1; }
    else if(!strcmp(key,"return_text")) {
        expect("str"); uses_text=text_result=1;
        if(!sig->scalar) append(&text_results,sig->function);
    }
    else abort();
    return 0;
}
static int function_header_phase(FunctionHeader *h,int phase) {
    h->phase=phase;
    SeedMachine machine={.context=h,.host=function_host};
    return (int)voiles_function_headers_entry(&machine);
}
static int scalar_header(FunctionHeader *h) {
    int result=function_header_phase(h,0);
    if(result) return result;
    h->phase=1;
    SeedMachine machine={.context=h,.host=function_host};
    result=(int)run_indexed_unit(voiles_function_headers_entry,machine,&h->index,&h->limit,h->sig->names.count,2048);
    if(result) return result;
    return function_header_phase(h,2);
}
/* 混合形參由來源增長，段末不消耗下一個逗號。 */
static int mixed_header(FunctionHeader *h) {
    int result=function_header_phase(h,5);
    if(result) return result;
    h->phase=3;
    SeedMachine machine={.context=h,.host=function_host};
    result=(int)run_event_unit(voiles_function_headers_entry,machine,&h->budget);
    if(result) return result;
    return function_header_phase(h,4);
}
#endif

#ifdef VOILES_SIGNATURE_OUTPUT
#include "indexed_unit.h"
extern int64_t voiles_signature_output_entry(SeedMachine *);
typedef struct {
    SeedSignature *sig;
    size_t index, slot, limit;
    Span type;
    int prototype, phase;
} SignatureOutput;

static int64_t signature_output_host(void *context,const char *op,const char *key) {
    SignatureOutput *f=context;
    SeedSignature *sig=f->sig;
    if(!strcmp(op,"output_fact")) {
        if(!strcmp(key,"phase")) return f->phase;
        if(!strcmp(key,"prototype")) return f->prototype;
        if(!strcmp(key,"scalar")) return sig->scalar;
        if(!strcmp(key,"return_collection")) return collection_result;
        if(!strcmp(key,"return_optional")) return optional_result;
        if(!strcmp(key,"return_text")) return text_result;
        if(!strcmp(key,"collection")) return collection_type_kind(f->type);
        if(!strcmp(key,"optional")) return optional_signature_mask(f->type);
        if(!strcmp(key,"text")) return is(f->type,"str");
        if(!strcmp(key,"bool")) return is(f->type,"bool");
        abort();
    }
    if(strcmp(op,"output_step")) abort();
    if(!strcmp(key,"next")) {
        if(f->index==f->limit) return 0;
        f->type=sig->types.items[f->index++];
        return 1;
    }
    if(f->prototype) {
        fputs(!strcmp(key,"node")?", Node *":!strcmp(key,"text")?", Text *":", int64_t",stdout);
        return 0;
    }
    if(!strcmp(key,"return_node")) fputs("static Node *v_",out);
    else if(!strcmp(key,"return_text")) fputs("static Text *v_",out);
    else if(!strcmp(key,"return_scalar")) fputs("static int64_t v_",out);
    else if(!strcmp(key,"open")) {
        write_span(sig->function);
        fputs(sig->scalar?"(SeedMachine *s, unsigned depth":"(SeedMachine *s,unsigned depth",out);
    } else if(!strcmp(key,"node")) fprintf(out,", Node *argument_%zu",f->slot++);
    else if(!strcmp(key,"text")) fprintf(out,",Text *argument_%zu",f->slot++);
    else if(!strcmp(key,"integer")) fprintf(out,sig->scalar?", int64_t local_%zu":",int64_t local_%zu",f->slot++);
    else if(!strcmp(key,"bool")) {
        fputs(", int64_t b_",out);
        write_span(sig->names.items[f->index-1]);
    } else if(!strcmp(key,"body")) {
        fputs(sig->scalar?") {\nseed_enter(s, depth);\n":"){\nseed_enter(s,depth);\n",out);
        f->index=f->slot=0;
    } else if(!strcmp(key,"own_node")) fprintf(out,"AUTO_NODE local_%zu=argument_%zu;\n",f->slot,f->slot);
    else if(!strcmp(key,"own_text")) fprintf(out,"AUTO_TEXT local_%zu=argument_%zu;\n",f->slot,f->slot);
    else if(!strcmp(key,"advance")) ++f->slot;
    else abort();
    return 0;
}
/* 預掃描、呼叫與原型共用形參分類，不假造簽章也不產生文字。 */
static int node_signature_type(Span t) {
    SignatureOutput frame={.phase=4,.type=t};
    SeedMachine machine={.context=&frame,.host=signature_output_host};
    return (int)voiles_signature_output_entry(&machine);
}
static void signature_output_phase(SignatureOutput *f,int phase) {
    f->phase=phase;
    SeedMachine machine={.context=f,.host=signature_output_host};
    if(phase==1 || phase==3) {
        if(run_indexed_unit(voiles_signature_output_entry,machine,&f->index,&f->limit,f->sig->types.count,2048)) abort();
    } else if(voiles_signature_output_entry(&machine)) abort();
}
static void emit_signature(SeedSignature *sig,int prototype) {
    SignatureOutput frame={.sig=sig,.prototype=prototype};
    if(!prototype) signature_output_phase(&frame,0);
    signature_output_phase(&frame,1);
    if(!prototype) {
        signature_output_phase(&frame,2);
        signature_output_phase(&frame,3);
    }
}
#endif

static void scalar_declaration(SeedSignature *sig,int asynchronous,const char *function_site) {
#ifdef VOILES_FUNCTION_HEADERS
    FunctionHeader frame={.sig=sig,.asynchronous=asynchronous};
    int result=scalar_header(&frame);
    if(result==-1) {
#else
    if(is(sig->function,"main")) {
#endif
        if(program_diagnostics && !single_source_io) {
            cursor=function_site;
            error("靜態錯誤: 跨檔直線執行需要已驗證的 int 函式簽章");
        }
        error("main 不接受參數");
    }
#ifdef VOILES_FUNCTION_HEADERS
    if(result==-2) error("共享字串子集僅支援無參數函式");
    if(result==-3) error("形參名稱不符");
    if(result==-4) error("Optional 形參不符或跨等待");
    if(result==-5) error("容器形參型別不符或跨等待");
    if(result==-6) error("Optional 返回不符或跨等待");
    if(result==-7) error("容器返回型別不符或跨等待");
#else
    if(shared_text.count) error("共享字串子集僅支援無參數函式");
    expect("(");
    for(size_t i=0;i<sig->names.count;i++) {
        if(i) expect(",");
        Span n=name();
        if(!same(n,sig->names.items[i])) error("形參名稱不符");
        expect(":");
        if(asynchronous) check_await(WAIT_PARAMETER,sig->types.items[i]);
        if(is(sig->types.items[i],"bool")) {
            expect("bool");
            append(&bool_consts,n);
        } else {
            int kind=collection_type_kind(sig->types.items[i]);
            int mask=optional_signature_mask(sig->types.items[i]);
            if(mask) {
                if(!take("Optional") || scan_optional_candidates()!=mask) error("Optional 形參不符或跨等待");
                register_optional(n,mask); uses_nodes=uses_text=1;
            } else if(kind) {
                if(scan_collection_type()!=kind) error("容器形參型別不符或跨等待");
                register_collection(n,kind);
            } else if(is(sig->types.items[i],"float")) {
                expect("float"); append(&decimal_locals,n); uses_decimal=1;
            } else expect("int");
            append(&locals,n);
        }
    }
    (void)take(",");
    expect(")"); expect("->");
    if(asynchronous) check_await(WAIT_RESULT,sig->result);
    seed_returns_bool=is(sig->result,"bool");
    if(seed_returns_bool) {
        expect("bool");
        append(&seed_bool_functions,sig->function);
    } else if(is(sig->result,"none")) {
        expect("none"); none_result=1;
    } else if(is(sig->result,"str")) {
        expect("str"); uses_text=text_result=1;
    } else if((optional_result=optional_signature_mask(sig->result))) {
        if(!take("Optional") || scan_optional_candidates()!=optional_result) error("Optional 返回不符或跨等待");
        uses_nodes=uses_text=1;
    } else if((collection_result=collection_type_kind(sig->result))) {
        if(scan_collection_type()!=collection_result) error("容器返回型別不符或跨等待");
        uses_nodes=uses_text=1;
    } else expect("int");
#endif
#ifdef VOILES_SIGNATURE_OUTPUT
    emit_signature(sig,0);
#else
    fputs((collection_result || optional_result)?"static Node *v_":text_result?"static Text *v_":"static int64_t v_",out); write_span(sig->function);
    fputs("(SeedMachine *s, unsigned depth",out);
    size_t slot=0;
    for(size_t i=0;i<sig->names.count;i++) {
        if(is(sig->types.items[i],"bool")) {
            fputs(", int64_t b_",out); write_span(sig->names.items[i]);
        } else if(node_signature_type(sig->types.items[i])) fprintf(out,", Node *argument_%zu",slot++);
        else fprintf(out,", int64_t local_%zu",slot++);
    }
    fputs(") {\nseed_enter(s, depth);\n",out);
    slot=0;
    for(size_t i=0;i<sig->names.count;i++) {
        if(is(sig->types.items[i],"bool")) continue;
        if(node_signature_type(sig->types.items[i])) fprintf(out,"AUTO_NODE local_%zu=argument_%zu;\n",slot,slot);
        ++slot;
    }
#endif
}

static void multi_signature(Span n,Span parameter,Span type) {
    /* 宣告完成前不公開部分形參。前向呼叫使用預讀表，重讀後只保留一份。 */
    SeedSignature draft={.function=n};
    SeedSignature *sig=signature_of(n);
    size_t count=0;
#ifdef VOILES_FUNCTION_HEADERS
    FunctionHeader frame={.sig=&draft,.known=sig,.n=parameter,.type=type};
    seed_returns_bool=0;
    int result=mixed_header(&frame);
    if(result==-8) error("重複形參");
    if(result==-9) error("不支援的多參數型別");
    if(result==-10) error("多參數目前需要 int 或 str");
    if(result) abort();
    count=frame.index;
#else
    if(type.n && !is(type,"str")) error("多參數目前需要 int 或 str");
    mixed_parameter(&draft,sig,count++,parameter,type);
    while(take(",")) {
        Span arg=name();
        if(contains(&locals,arg)) error("重複形參");
        expect(":");
        Span kind=name();
        if(is(kind,"str")) {
            uses_text=1;
            append(&text_locals,arg);
        } else if(!is(kind,"int")) error("不支援的多參數型別");
        mixed_parameter(&draft,sig,count++,arg,kind);
    }
    expect(")"); expect("->");
    seed_returns_bool=take("bool");
    if(seed_returns_bool) append(&seed_bool_functions,n);
    else if(take("str")) {
        text_result=uses_text=1;
        append(&text_results,n);
    } else expect("int");
#endif
    if(sig) {
        if(sig->scalar || sig->names.count!=count) error("多參數簽章不符");
    } else {
        store_signature(draft);
        sig=&signatures[signature_count-1];
    }
#ifdef VOILES_SIGNATURE_OUTPUT
    emit_signature(sig,0);
#else
    fputs(text_result?"static Text *v_":"static int64_t v_",out);
    write_span(n);
    fputs("(SeedMachine *s,unsigned depth",out);
    for(size_t i=0;i<sig->types.count;i++)
        fprintf(out,is(sig->types.items[i],"str")?",Text *argument_%zu":",int64_t local_%zu",i);
    fputs("){\nseed_enter(s,depth);\n",out);
    for(size_t i=0;i<sig->types.count;i++)
        if(is(sig->types.items[i],"str")) fprintf(out,"AUTO_TEXT local_%zu=argument_%zu;\n",i,i);
#endif
}

/* 每次呼叫持有各自的參數表，求值仍保持來源順序。 */
typedef struct {
    const SeedSignature *signature;
    unsigned char *given;
    int named;
} ArgumentOrder;

#ifdef VOILES_SIGNATURES
#include "seed_machine.h"
extern int64_t voiles_signatures_entry(SeedMachine *);
/* 試讀只寫這一筆暫存，通過順序與重複檢查後才更新呼叫狀態。 */
typedef struct {
    ArgumentOrder *order;
    const char *saved;
    Span label;
    size_t slot;
} ArgumentProbe;
static int64_t argument_fact(void *context,const char *op,const char *key) {
    ArgumentProbe *q=context;
    ArgumentOrder *order=q->order;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"scan_take")) return take(key);
    if(strcmp(op,"signature_fact")) abort();
    if(!strcmp(key,"argument")) return order ? 1 : 2;
    if(!strcmp(key,"word")) {
        q->label=peek_word();
        if(!q->label.n) return 0;
        cursor=q->label.p+q->label.n;
        return 1;
    }
    if(!strcmp(key,"restore")) { cursor=q->saved; return 0; }
    if(!order) abort();
    if(!strcmp(key,"resolve")) {
        q->slot=first_name_index(&order->signature->names,q->label);
        return q->slot!=SIZE_MAX;
    }
    if(!strcmp(key,"in_range")) return q->slot<order->signature->names.count;
    if(!strcmp(key,"after_named")) return order->named;
    if(q->slot>=order->signature->names.count) abort();
    if(!strcmp(key,"given")) return order->given[q->slot];
    if(!strcmp(key,"accept_named")) order->named=1;
    else if(strcmp(key,"accept")) abort();
    order->given[q->slot]=1;
    return 0;
}
static int argument_probe(ArgumentProbe *q) {
    SeedMachine machine={.context=q,.host=argument_fact};
    return (int)voiles_signatures_entry(&machine);
}
static Span argument_label(void) {
    ArgumentProbe q={.saved=cursor};
    return argument_probe(&q) ? q.label : (Span){0};
}
static int resolve_argument(ArgumentOrder *order,size_t *slot) {
    ArgumentProbe q={.order=order,.saved=cursor,.slot=*slot};
    int result=argument_probe(&q);
    if(!result) *slot=q.slot;
    return result;
}
#else
static Span argument_label(void) {
    const char *saved=cursor;
    Span n=peek_word();
    if(n.n) {
        cursor=n.p+n.n;
        if(!at("==") && take("=")) return n;
        cursor=saved;
    }
    return (Span){0};
}

static int resolve_argument(ArgumentOrder *order,size_t *slot) {
    Span label=argument_label();
    const Names *names=&order->signature->names;
    size_t target=label.n ? first_name_index(names,label) : *slot;
    if(target>=names->count) return 1;
    if(!label.n && order->named) return 2;
    if(order->given[target]) return 3;
    order->named |= label.n!=0;
    order->given[target]=1;
    *slot=target;
    return 0;
}
#endif

static size_t argument_slot(ArgumentOrder *order,size_t position) {
    int failure=resolve_argument(order,&position);
    if(failure==1) reject_return_call("未知具名引數");
    if(failure==2) error("具名引數之後需要參數名稱");
    if(failure==3) {
        /* 參考前端的純具名引數沿用建構式語法。位置引數重複指定仍保留原診斷。 */
        if(public_cli && !single_source_io && !host_imported && order->named) {
            --cursor;
            error("靜態錯誤: VB16：DuplicateField，建立結構時不得重複指定同一欄位");
        }
        error("重複具名引數");
    }
    if(failure || position>=order->signature->names.count) abort();
    return position;
}

typedef struct {
    ArgumentOrder order;
    Names borrowed;
    size_t index, slot, limit;
#ifdef VOILES_CALL_ARGUMENTS
    int phase;
    const char *text_start;
    size_t text_owner;
#endif
} CallArguments;

/* 先按來源位置取得引數，再依形參位置傳給被呼叫端。 */
static int call_step(CallArguments *f,const char *key) {
    const SeedSignature *sig=f->order.signature;
    if(!strcmp(key,"next")) {
        if(f->index==f->limit) return 0;
        f->slot=f->index++;
        return 1;
    }
    if(!strcmp(key,"resolve")) { f->slot=argument_slot(&f->order,f->slot); return 0; }
    if(!strcmp(key,"invoke")) {
        fputs("v_",out); write_span(sig->function); fputs("(s,depth+1",out);
        f->index=0;
        return 0;
    }
    size_t slot=f->slot;
    if(!strcmp(key,"move_optional")) fprintf(out,",move_node(&arg_%zu)",slot);
    else if(!strcmp(key,"move_collection")) fprintf(out,",move_node(arg_%zu)",slot);
    else if(!strcmp(key,"move_text")) fprintf(out,",take(&arg_%zu)",slot);
    else if(!strcmp(key,"copy")) fprintf(out,",arg_%zu",slot);
#ifdef VOILES_CALL_ARGUMENTS
    else if(!strcmp(key,"reject_optional")) {
        cursor=return_site;
        error("靜態錯誤: 需要已驗證的 int 返回值");
    }
#endif
    else if(!strcmp(key,"optional")) {
        int mask=optional_signature_mask(sig->types.items[slot]);
#ifndef VOILES_CALL_ARGUMENTS
        if(program_diagnostics && !single_source_io && !(mask&2) && (at("true") || at("false")) &&
           return_site && return_site==last_emitted_site) {
            cursor=return_site;
            error("靜態錯誤: 需要已驗證的 int 返回值");
        }
#endif
        fprintf(out,"AUTO_NODE arg_%zu=NULL; {\n",slot);
        optional_value(mask,OPTIONAL_ARGUMENT);
        fprintf(out,"arg_%zu=move_node(&candidate); }\n",slot);
    } else if(!strcmp(key,"collection")) {
        int kind=collection_type_kind(sig->types.items[slot]);
        Span n=name();
        size_t id=checked_collection_slot(n,COLLECTION_ARGUMENT,kind,NULL);
        /* 先核對並求完全部引數，再真正移交所有權。 */
        fprintf(out,"Node **arg_%zu=&local_%zu;\n",slot,id);
    } else if(!strcmp(key,"float")) {
        fprintf(out,"int64_t arg_%zu=",slot);
        decimal_expression(); fputs(";\n",out);
#ifdef VOILES_CALL_ARGUMENTS
    } else if(!strcmp(key,"text_begin")) {
        fprintf(out,"AUTO_TEXT arg_%zu=",slot);
    } else if(!strcmp(key,"text_source")) {
        f->text_start=cursor;
        f->text_owner=text_id(name());
    } else if(!strcmp(key,"require_move")) {
        error("字串需要移交");
    } else if(!strcmp(key,"conflict")) {
        value_failure("引數借用衝突");
    } else if(!strcmp(key,"retain")) {
        append(&f->borrowed,locals.items[f->text_owner]);
        fprintf(out,"retain(local_%zu)",f->text_owner);
    } else if(!strcmp(key,"rewind")) {
        cursor=f->text_start;
    } else if(!strcmp(key,"expression")) {
        text_expression();
    } else if(!strcmp(key,"text_end")) {
        fputs(";\n",out);
#else
    } else if(!strcmp(key,"text")) {
        fprintf(out,"AUTO_TEXT arg_%zu=",slot);
        Span n=peek_word();
        if(n.n && text_name(n)) {
            const char *saved=cursor;
            (void)name();
            size_t id=text_id(n);
            if(at(",") || at(")")) {
                if(contains(&consuming,sig->function)) error("字串需要移交");
                append(&f->borrowed,locals.items[id]);
                fprintf(out,"retain(local_%zu)",id);
            } else {
                if(contains(&f->borrowed,locals.items[id])) value_failure("引數借用衝突");
                cursor=saved;
                text_expression();
            }
        } else text_expression();
        fputs(";\n",out);
#endif
    } else {
        fprintf(out,"int64_t arg_%zu; {\n",slot);
        if(!strcmp(key,"bool")) {
            boolean_expression();
            fprintf(out,"arg_%zu=done || part; }\n",slot);
        } else {
            native_sum(0);
            fprintf(out,"arg_%zu=operand_0; }\n",slot);
        }
    }
    return 0;
}

static void check_next_argument(void) {
    if(public_cli && !single_source_io && !host_imported && at(",")) {
        space();
        error("語法錯誤: 需要合法的名稱或型別名稱");
    }
}

#ifdef VOILES_CALL_ARGUMENTS
#include "indexed_unit.h"
extern int64_t voiles_call_arguments_entry(SeedMachine *);
static void call_arguments_phase(CallArguments *f,int phase);
static int64_t call_arguments_host(void *context,const char *op,const char *key) {
    CallArguments *f=context;
    if(!strcmp(op,"call_step") && !f->phase) {
        if(!strcmp(key,"begin")) fputs("({\n",out);
        else if(!strcmp(key,"evaluate_all")) call_arguments_phase(f,1);
        else if(!strcmp(key,"invoke")) return call_step(f,key);
        else if(!strcmp(key,"transfer_all")) call_arguments_phase(f,2);
        else if(!strcmp(key,"end")) fputs("); })",out);
        else abort();
        return 0;
    }
    if(!strcmp(op,"expect")) {
        expect(key);
        if(!strcmp(key,",")) check_next_argument();
        return 0;
    }
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"call_step")) return call_step(f,key);
    if(strcmp(op,"call_kind")) abort();
    if(!strcmp(key,"phase")) return f->phase;
    if(!strcmp(key,"first")) return f->index==1;
    if(!strcmp(key,"trailing")) return f->order.signature->scalar || public_cli;
    if(!strcmp(key,"program")) return program_diagnostics;
    if(!strcmp(key,"single")) return single_source_io;
    if(!strcmp(key,"return")) return return_site!=NULL;
    if(!strcmp(key,"same")) return return_site==last_emitted_site;
    if(!strcmp(key,"text_local")) { Span n=peek_word(); return n.n && text_name(n); }
    if(!strcmp(key,"consuming")) return contains(&consuming,f->order.signature->function);
    if(!strcmp(key,"borrowed")) return contains(&f->borrowed,locals.items[f->text_owner]);
    Span type=f->order.signature->types.items[f->slot];
    if(!strcmp(key,"optional")) return optional_signature_mask(type);
    if(!strcmp(key,"collection")) return collection_type_kind(type)!=0;
    return is(type,key);
}
/* 跨段保留同一呼叫的 given、借用表、來源游標與形參位置。 */
static void call_arguments_phase(CallArguments *f,int phase) {
    if(f->phase || f->index) abort();
    f->phase=phase;
    SeedMachine machine={.context=f,.host=call_arguments_host};
    if(run_indexed_unit(voiles_call_arguments_entry,machine,&f->index,&f->limit,
                        f->order.signature->names.count,2048)) abort();
    f->phase=0;
}
#endif

static int multi_call(SeedSignature *sig) {
    if(++call_depth>128) error("呼叫巢狀過深");
    CallArguments frame={.order={.signature=sig,.given=calloc(sig->names.count,1)},
                         .limit=sig->names.count};
    if(sig->names.count && !frame.order.given) error("記憶體不足");
#ifdef VOILES_CALL_ARGUMENTS
    SeedMachine machine={.context=&frame,.host=call_arguments_host};
    if(voiles_call_arguments_entry(&machine)) abort();
#else
    fputs("({\n",out);
    while(call_step(&frame,"next")) {
        if(frame.index>1) { expect(","); check_next_argument(); }
        call_step(&frame,"resolve");
        Span type=sig->types.items[frame.slot];
        call_step(&frame,optional_signature_mask(type)?"optional":collection_type_kind(type)?"collection":
                  is(type,"float")?"float":is(type,"str")?"text":is(type,"bool")?"bool":"integer");
    }
    if((sig->scalar || public_cli) && take(",")) check_next_argument();
    expect(")");
    call_step(&frame,"invoke");
    while(call_step(&frame,"next")) {
        Span type=sig->types.items[frame.slot];
        call_step(&frame,optional_signature_mask(type)?"move_optional":collection_type_kind(type)?"move_collection":
                  is(type,"str")?"move_text":"copy");
    }
    fputs("); })",out);
#endif
    int reads_text=frame.borrowed.count!=0;
    free(frame.order.given); free(frame.borrowed.items);
    --call_depth;
    return reads_text;
}


/* 容器結果不能經純量入口隱含轉型。 */
#ifdef VOILES_BORROWS
/* 呼叫結果尚無區域槽位，只提供簽章與模組事實。 */
typedef struct { int mode,result,target,imported,qualified; } NodeCall;
static int64_t node_call_fact(void *context,const char *op,const char *fact) {
    const NodeCall *q=context;
    if(strcmp(op,"collection_fact")) abort();
    if(!strcmp(fact,"access")) return q->mode;
    if(!strcmp(fact,"actual")) return q->result;
    if(!strcmp(fact,"target")) return q->target;
    if(!strcmp(fact,"imported")) return q->imported;
    if(!strcmp(fact,"qualified")) return q->qualified;
    abort();
}
static int node_call_allowed(NodeCall q) {
    SeedMachine machine={.context=&q,.host=node_call_fact};
    return voiles_collection_entry(&machine)==0;
}
#endif
static int collection_call_allowed(int result,int kind,int imported,int qualified) {
#ifdef VOILES_BORROWS
    return node_call_allowed((NodeCall){CALL_COLLECTION,result,kind,imported,qualified});
#else
    return result && result==kind && (!imported || qualified);
#endif
}
static int optional_call_allowed(int result,int mask,int imported) {
#ifdef VOILES_BORROWS
    return node_call_allowed((NodeCall){CALL_OPTIONAL,result,mask,imported,0});
#else
    return result && !(result&~mask) && !imported;
#endif
}

#ifdef VOILES_NODE_CALLS
#include "seed_machine.h"
extern int64_t voiles_node_calls_entry(SeedMachine *);
typedef struct {
    int probe,optional,target,qualified;
    Span name, owner;
    SeedSignature *sig;
} NodeInvocation;

static int64_t node_invoke_host(void *context,const char *op,const char *key) {
    NodeInvocation *f=context;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"invoke_take")) return take(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"invoke_write")) { fputs(key,out); return 0; }
    if(!strcmp(op,"invoke_step")) {
        if(!strcmp(key,"peek")) {
            f->name=peek_word();
            cursor=f->name.p+f->name.n;
            return f->name.n!=0;
        }
        if(!strcmp(key,"name")) f->name=name();
        else if(!strcmp(key,"member")) { f->owner=f->name; f->name=name(); f->qualified=1; }
        else if(!strcmp(key,"multi")) multi_call(f->sig);
        else if(!strcmp(key,"remember")) remember_call(f->name,0);
        else abort();
        return 0;
    }
    if(strcmp(op,"invoke_fact")) abort();
    if(!strcmp(key,"probe")) return f->probe;
    if(!strcmp(key,"optional")) return f->optional;
    if(!strcmp(key,"module")) return is_qualifier(f->name);
    if(!strcmp(key,"qualified")) return f->qualified;
    if(!strcmp(key,"private")) return f->name.p[0]=='_';
    if(!strcmp(key,"exported")) return exported_index(f->owner,&functions,f->name)!=SIZE_MAX;
    f->sig=signature_of(f->name);
    if(!strcmp(key,"optional_result")) return f->sig && optional_signature_mask(f->sig->result);
    if(!strcmp(key,"optional_allowed")) {
        int mask=f->sig ? optional_signature_mask(f->sig->result) : 0;
        return optional_call_allowed(mask,f->target,imported_count!=0);
    }
    if(!strcmp(key,"collection_allowed")) {
        int kind=f->sig ? collection_type_kind(f->sig->result) : 0;
        return collection_call_allowed(kind,f->target,imported_count!=0,f->qualified);
    }
    abort();
}
static int node_invocation(NodeInvocation frame) {
    const char *saved=cursor;
    SeedMachine machine={.context=&frame,.host=node_invoke_host};
    int result=(int)voiles_node_calls_entry(&machine);
    if(frame.probe) {
        cursor=saved;
        if(result!=0 && result!=1) abort();
        return result;
    }
    if(result==-1) error("未知或私有清單函式");
    if(result==-2) error("需要同型容器結果函式");
    if(result==-3) error("Optional 返回候選不符");
    if(result) abort();
    return 0;
}
static int at_collection_call(void) {
    return node_invocation((NodeInvocation){.probe=1});
}
static int at_optional_call(void) {
    return node_invocation((NodeInvocation){.probe=1,.optional=1});
}
static void collection_call(int kind) {
    node_invocation((NodeInvocation){.target=kind});
}
static void optional_call(int mask) {
    node_invocation((NodeInvocation){.optional=1,.target=mask});
}
#else
static int at_collection_call(void) {
    Span n=peek_word();
    const char *saved=cursor;
    cursor=n.p+n.n;
    if(is_qualifier(n) && take(".")) (void)name();
    int found=n.n && at("(");
    cursor=saved;
    return found;
}
static void collection_call(int kind) {
    Span target=name();
    int qualified=is_qualifier(target) && take(".");
    if(qualified) {
        Span owner=target;
        target=name();
        size_t i=exported_index(owner,&functions,target);
        if(target.p[0]=='_' || i==SIZE_MAX) error("未知或私有清單函式");
    }
    SeedSignature *sig=signature_of(target);
    int result=sig?collection_type_kind(sig->result):0;
    if(!collection_call_allowed(result,kind,imported_count!=0,qualified))
        error("需要同型容器結果函式");
    expect("(");
    fputs("SEED_CHECK(",out);
    multi_call(sig);
    remember_call(target,0);
    fputs(")",out);
}

static int at_optional_call(void) {
    Span n=peek_word();
    SeedSignature *sig=signature_of(n);
    return sig && optional_signature_mask(sig->result) && at_collection_call();
}
static void optional_call(int mask) {
    Span target=name();
    SeedSignature *sig=signature_of(target);
    int result=sig?optional_signature_mask(sig->result):0;
    if(!optional_call_allowed(result,mask,imported_count!=0)) error("Optional 返回候選不符");
    expect("(");
    fputs("SEED_CHECK(",out); multi_call(sig); remember_call(target,0); fputs(")",out);
}
#endif
