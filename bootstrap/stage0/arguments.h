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

static SeedSignature *signature_of(Span n) {
    for(size_t i=0;i<signature_count;i++)
        if(same(signatures[i].function,n)) return &signatures[i];
    return NULL;
}

static void skip_block(void);
static int optional_signature_mask(Span t) {
    return is(t,"Optional[bool]")?2:is(t,"Optional[int]")?1:is(t,"Optional[int,bool]")?3:is(t,"Optional[str]")?4:is(t,"Optional[float]")?8:0;
}
static Span scan_signature_type(void) {
    const char *saved=cursor;
    if(take("Optional")) {
        int mask=scan_optional_candidates();
        if(mask==2) return (Span){"Optional[bool]",14};
        if(mask==4) return (Span){"Optional[str]",13};
        if(mask==8) return (Span){"Optional[float]",15};
        if(mask==1) return (Span){"Optional[int]",13};
        if(mask==3) return (Span){"Optional[int,bool]",18};
        cursor=saved;
        return (Span){0};
    }
    int k=scan_collection_type();
    if(k>=RECORD_LIST_BASE) return records[k-RECORD_LIST_BASE].name;
    if(k) return (Span){collection_types[k],strlen(collection_types[k])};
    return (Span){0};
}
static int node_signature_type(Span t) {
    return collection_type_kind(t) || optional_signature_mask(t);
}

/* Collect only ordinary scalar headers. The real parser still validates
   each declaration and body; the table makes forward calls typed before
   argument emission. Resource signatures keep their existing path. */
static int scan_scalar_header(void) {
    const char *saved=cursor;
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
        else {
            kind=scan_signature_type();
            if(!kind.n) goto skip;
        }
        if(contains(&sig.names,n)) error("重複形參");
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
    if(!sig.names.count && !node_signature_type(sig.result) && !is(sig.result,"none")) goto skip;
    if(collection_type_kind(sig.result)>=RECORD_LIST_BASE && sig.types.count>1 &&
       is(sig.types.items[0],"list[int]")) goto skip;
    if(!at("{")) goto skip;
    if(signature_of(sig.function)) error("重複函式");
    SeedSignature *next=realloc(signatures,(signature_count+1)*sizeof *next);
    if(!next) error("記憶體不足");
    signatures=next;
    signatures[signature_count++]=sig;
    if(is(sig.result,"str")) append(&text_results,sig.function);
    return 1;
skip:
    free(sig.names.items); free(sig.types.items);
    cursor=saved;
    return 0;
}

static void scan_scalar_signatures(void) {
    source_function_names.count=0;
    if(rust || tokens || at("import")) return;
    const char *saved=cursor;
    for(;;) {
        space();
        if(!*cursor) break;
        if(take("fn")) { (void)scan_scalar_header(); continue; }
        if(*cursor=='{') { skip_block(); continue; }
        if(*cursor=='"') {
            ++cursor;
            while(*cursor && *cursor!='"') {
                if(*cursor=='\\' && cursor[1]) ++cursor;
                ++cursor;
            }
            if(!*cursor) error("字串未結束");
            ++cursor;
        } else if(word(*cursor)) {
            while(word(*cursor)) ++cursor;
        } else ++cursor;
    }
    cursor=saved;
}

static void scalar_declaration(SeedSignature *sig,int asynchronous,const char *function_site) {
    if(is(sig->function,"main")) {
        if(public_cli && !single_source_io) {
            cursor=function_site;
            error("靜態錯誤: 跨檔直線執行需要已驗證的 int 函式簽章");
        }
        error("main 不接受參數");
    }
    if(shared_text.count) error("共享字串子集僅支援無參數函式");
    expect("(");
    for(size_t i=0;i<sig->names.count;i++) {
        if(i) expect(",");
        Span n=name();
        if(!same(n,sig->names.items[i])) error("形參名稱不符");
        expect(":");
        if(is(sig->types.items[i],"bool")) {
            if(asynchronous) error("直接等待引數需要 int");
            expect("bool");
            append(&bool_consts,n);
        } else {
            int kind=collection_type_kind(sig->types.items[i]);
            int mask=optional_signature_mask(sig->types.items[i]);
            if(mask) {
                if(asynchronous || !take("Optional") || scan_optional_candidates()!=mask) error("Optional 形參不符或跨等待");
                register_optional(n,mask); uses_nodes=uses_text=1;
            } else if(kind) {
                if(asynchronous || scan_collection_type()!=kind) error("容器形參型別不符或跨等待");
                register_collection(n,kind);
            } else if(is(sig->types.items[i],"float")) {
                if(asynchronous) error("直接等待引數需要 int");
                expect("float"); append(&decimal_locals,n); uses_decimal=1;
            } else expect("int");
            append(&locals,n);
        }
    }
    (void)take(",");
    expect(")"); expect("->");
    seed_returns_bool=is(sig->result,"bool");
    if(seed_returns_bool) {
        if(asynchronous) error("種子僅支援整數等待結果");
        expect("bool");
        append(&seed_bool_functions,sig->function);
    } else if(is(sig->result,"none")) {
        if(asynchronous) error("直接等待結果需要 int");
        expect("none"); none_result=1;
    } else if(is(sig->result,"str")) {
        if(asynchronous) error("直接等待結果需要 int");
        expect("str"); uses_text=text_result=1;
    } else if((optional_result=optional_signature_mask(sig->result))) {
        if(asynchronous || !take("Optional") || scan_optional_candidates()!=optional_result) error("Optional 返回不符或跨等待");
        uses_nodes=uses_text=1;
    } else if((collection_result=collection_type_kind(sig->result))) {
        if(asynchronous || scan_collection_type()!=collection_result) error("容器返回型別不符或跨等待");
        uses_nodes=uses_text=1;
    } else expect("int");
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
}

static void multi_signature(Span n,Span parameter,Span type) {
    if(type.n && !is(type,"str")) error("多參數目前需要 int 或 str");
    SeedSignature *next=realloc(signatures,(signature_count+1)*sizeof *next);
    if(!next) error("記憶體不足");
    signatures=next;
    SeedSignature *sig=&signatures[signature_count++];
    *sig=(SeedSignature){.function=n};
    append(&multi_parameters,parameter);
    append(&sig->names,parameter);
    append(&sig->types,type);
    append(&locals,parameter);
    while(take(",")) {
        Span arg=name();
        if(contains(&locals,arg)) error("重複形參");
        expect(":");
        Span kind=name();
        if(is(kind,"str")) {
            uses_text=1;
            append(&text_locals,arg);
        } else if(!is(kind,"int")) error("不支援的多參數型別");
        append(&multi_parameters,arg);
        append(&sig->names,arg);
        append(&sig->types,kind);
        append(&locals,arg);
    }
    expect(")"); expect("->");
    seed_returns_bool=take("bool");
    if(seed_returns_bool) append(&seed_bool_functions,n);
    else if(take("str")) {
        text_result=uses_text=1;
        append(&text_results,n);
    } else expect("int");
    fputs(text_result?"static Text *v_":"static int64_t v_",out);
    write_span(n);
    fputs("(SeedMachine *s,unsigned depth",out);
    for(size_t i=0;i<sig->types.count;i++)
        fprintf(out,is(sig->types.items[i],"str")?",Text *argument_%zu":",int64_t local_%zu",i);
    fputs("){\nseed_enter(s,depth);\n",out);
    for(size_t i=0;i<sig->types.count;i++)
        if(is(sig->types.items[i],"str")) fprintf(out,"AUTO_TEXT local_%zu=argument_%zu;\n",i,i);
}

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

/* 每次呼叫持有各自的參數表，求值仍保持來源順序。 */
typedef struct {
    const SeedSignature *signature;
    unsigned char *given;
    size_t slot;
    int named, labeled;
} ArgumentOrder;

#ifdef VOILES_SIGNATURES
#include "seed_runtime.h"
extern int64_t voiles_signatures_entry(SeedMachine *);
static int64_t argument_fact(void *context,const char *op,const char *key) {
    ArgumentOrder *order=context;
    if(strcmp(op,"signature_fact")) abort();
    if(!strcmp(key,"argument")) return 1;
    if(!strcmp(key,"labeled")) return order->labeled;
    if(!strcmp(key,"after_named")) return order->named;
    if(!strcmp(key,"found")) return order->slot<order->signature->names.count;
    if(order->slot>=order->signature->names.count) abort();
    if(!strcmp(key,"given")) return order->given[order->slot];
    abort();
}
#endif

static size_t argument_slot(ArgumentOrder *order,size_t position) {
    Span label=argument_label();
    const Names *names=&order->signature->names;
    order->labeled=label.n!=0;
    order->slot=position;
    if(order->labeled) {
        size_t slot=0;
        while(slot<names->count && !same(names->items[slot],label)) ++slot;
        order->slot=slot;
    }
#ifdef VOILES_SIGNATURES
    SeedMachine machine={.context=order,.host=argument_fact};
    int64_t failure=voiles_signatures_entry(&machine);
#else
    int failure=0;
    if(order->slot==names->count) failure=1;
    else if(!order->labeled && order->named) failure=2;
    else if(order->given[order->slot]) failure=3;
#endif
    if(failure==1) error("未知具名引數");
    if(failure==2) error("具名引數之後需要參數名稱");
    if(failure==3) error("重複具名引數");
    if(failure || order->slot>=names->count) abort();
    order->named |= order->labeled;
    order->given[order->slot]=1;
    return order->slot;
}

static void multi_call(SeedSignature *sig) {
    if(++call_depth>128) error("呼叫巢狀過深");
    Names borrowed={0};
    ArgumentOrder order={.signature=sig,.given=calloc(sig->names.count,1)};
    if(sig->names.count && !order.given) error("記憶體不足");
    fputs("({\n",out);
    for(size_t i=0;i<sig->names.count;i++) {
        if(i) expect(",");
        size_t slot=argument_slot(&order,i);
        int kind=collection_type_kind(sig->types.items[slot]);
        int mask=optional_signature_mask(sig->types.items[slot]);
        if(mask) {
            if(public_cli && !single_source_io && !(mask&2) && (at("true") || at("false")) &&
               return_site && return_site==last_emitted_site) {
                cursor=return_site;
                error("靜態錯誤: 需要已驗證的 int 返回值");
            }
            fprintf(out,"AUTO_NODE arg_%zu=NULL; {\n",slot);
            optional_value(mask,OPTIONAL_ARGUMENT);
            fprintf(out,"arg_%zu=move_node(&candidate); }\n",slot);
        } else if(kind) {
            Span n=name();
            size_t id=collection_slot(n,2);
            if(collection_kind(n)!=kind || !at(".")) {
                reject_collection_return();
                error("容器實參型別不符");
            }
            expect("."); expect("move"); expect("("); expect(")");
#ifndef VOILES_BORROWS
            record_node_state(locals.items[id],1);
#endif
            /* 先核對並求完全部引數，再真正移交所有權。 */
            fprintf(out,"Node **arg_%zu=&local_%zu;\n",slot,id);
        } else if(is(sig->types.items[slot],"float")) {
            fprintf(out,"int64_t arg_%zu=",slot);
            decimal_expression(); fputs(";\n",out);
        } else if(is(sig->types.items[slot],"str")) {
            fprintf(out,"AUTO_TEXT arg_%zu=",slot);
            Span n=peek_word();
            if(n.n && text_name(n)) {
                const char *saved=cursor;
                (void)name();
                size_t id=text_id(n);
                if(at(",") || at(")")) {
                    if(contains(&consuming,sig->function)) error("字串需要移交");
                    append(&borrowed,locals.items[id]);
                    fprintf(out,"retain(local_%zu)",id);
                } else {
                    if(contains(&borrowed,locals.items[id])) value_failure("引數借用衝突");
                    cursor=saved;
                    text_expression();
                }
            } else text_expression();
            fputs(";\n",out);
        } else {
            fprintf(out,"int64_t arg_%zu; {\n",slot);
            if(is(sig->types.items[slot],"bool")) {
                boolean_expression();
                fprintf(out,"arg_%zu=done || part; }\n",slot);
            } else {
                native_sum(0);
                fprintf(out,"arg_%zu=operand_0; }\n",slot);
            }
        }
    }
    if(sig->scalar) (void)take(",");
    expect(")");
    fputs("v_",out); write_span(sig->function); fputs("(s,depth+1",out);
    for(size_t i=0;i<sig->types.count;i++)
        fprintf(out,optional_signature_mask(sig->types.items[i])?",move_node(&arg_%zu)":collection_type_kind(sig->types.items[i])?",move_node(arg_%zu)":is(sig->types.items[i],"str")?",take(&arg_%zu)":",arg_%zu",i);
    fputs("); })",out);
    free(order.given); free(borrowed.items);
    --call_depth;
}

/* 容器結果不能經純量入口隱含轉型。 */
static int at_collection_call(void) {
    Span n=peek_word();
    const char *saved=cursor;
    cursor=n.p+n.n;
    if(qualified_module.n && same(n,qualified_module) && take(".")) (void)name();
    int found=n.n && at("(");
    cursor=saved;
    return found;
}
static void collection_call(int kind) {
    Span target=name();
    int qualified=qualified_module.n && same(target,qualified_module) && take(".");
    if(qualified) {
        target=name();
        size_t i=0;
        while(i<imported_count && !same(functions.items[i],target)) ++i;
        if(target.p[0]=='_' || i==imported_count) error("未知或私有清單函式");
    }
    SeedSignature *sig=signature_of(target);
    if(!sig || collection_type_kind(sig->result)!=kind || (imported_count && !qualified))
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
    if(!result || (result&~mask) || imported_count) error("Optional 返回候選不符");
    expect("(");
    fputs("SEED_CHECK(",out); multi_call(sig); remember_call(target,0); fputs(")",out);
}
