/* Argument temporaries follow source order; the final call follows the
   declaration order. Each owned string is transferred exactly once. */
typedef struct {
    Span function;
    Names names, types;
} SeedSignature;
static SeedSignature *signatures;
static size_t signature_count;
static unsigned call_depth;

static SeedSignature *signature_of(Span n) {
    for(size_t i=0;i<signature_count;i++)
        if(same(signatures[i].function,n)) return &signatures[i];
    return NULL;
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

static void multi_call(SeedSignature *sig) {
    if(++call_depth>128) error("呼叫巢狀過深");
    Names given={0}, borrowed={0};
    int named=0;
    fputs("({\n",out);
    for(size_t i=0;i<sig->names.count;i++) {
        if(i) expect(",");
        Span label=argument_label();
        size_t slot=i;
        if(label.n) {
            named=1;
            slot=0;
            while(slot<sig->names.count && !same(sig->names.items[slot],label)) ++slot;
            if(slot==sig->names.count) error("未知具名引數");
        } else if(named) error("具名引數之後需要參數名稱");
        if(contains(&given,sig->names.items[slot])) error("重複具名引數");
        append(&given,sig->names.items[slot]);
        if(is(sig->types.items[slot],"str")) {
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
                    if(contains(&borrowed,locals.items[id])) error("引數借用衝突");
                    cursor=saved;
                    text_expression();
                }
            } else text_expression();
            fputs(";\n",out);
        } else {
            fprintf(out,"int64_t arg_%zu; {\n",slot);
            native_sum(0);
            fprintf(out,"arg_%zu=operand_0; }\n",slot);
        }
    }
    expect(")");
    fputs("v_",out); write_span(sig->function); fputs("(s,depth+1",out);
    for(size_t i=0;i<sig->types.count;i++)
        fprintf(out,is(sig->types.items[i],"str")?",take(&arg_%zu)":",arg_%zu",i);
    fputs("); })",out);
    free(given.items); free(borrowed.items);
    --call_depth;
}
