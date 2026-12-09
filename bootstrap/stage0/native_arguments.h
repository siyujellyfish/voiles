/* Keep each call independent while parsing nested arguments. Resolve names
   after all declarations, so forward calls use the same rules as recursion. */
typedef struct SeedArguments {
    Span target;
    Names names;
    unsigned char *flags;
    size_t id;
    struct SeedArguments *next;
} SeedArguments;
static SeedArguments *signatures, *applications;
static unsigned call_depth;
static void native_sum(unsigned depth);

static SeedArguments *new_arguments(SeedArguments **head,Span target) {
    SeedArguments *a=calloc(1,sizeof *a);
    if(!a) error("記憶體不足");
    a->target=target;
    a->next=*head;
    a->id=*head ? (*head)->id+1 : 0;
    return *head=a;
}
static SeedArguments *signature_for(Span target) {
    for(SeedArguments *a=signatures;a;a=a->next)
        if(same(a->target,target)) return a;
    return NULL;
}
static void add_argument(SeedArguments *a,Span n,int flag) {
    size_t capacity=a->names.capacity;
    append(&a->names,n);
    if(capacity!=a->names.capacity) {
        a->flags=realloc(a->flags,a->names.capacity);
        if(!a->flags) error("記憶體不足");
    }
    a->flags[a->names.count-1]=flag;
}
static void release_arguments(SeedArguments *a) {
    while(a) {
        SeedArguments *next=a->next;
        free(a->flags); free(a->names.items);
        free(a);
        a=next;
    }
}
static Span argument_label(void) {
    const char *saved=cursor;
    Span label=peek_word();
    if(label.n) {
        cursor=label.p+label.n;
        if(!starts("==") && take("=")) return label;
    }
    cursor=saved;
    return (Span){0};
}
static int record_transfer(void) {
    Span n=peek_word();
    if(!n.n || !contains(&locals,n) || !local_record_type(locals.items[local_index(n)]).n)
        return 0;
    const char *saved=cursor;
    cursor=n.p+n.n;
    int move=take(".") && take("move");
    cursor=saved;
    return move;
}
static void scalar_arguments(Span target) {
    if(++call_depth>128) error("呼叫巢狀過深");
    SeedArguments *a=new_arguments(&applications,target);
    /* GNU C statement expressions keep evaluation inside the enclosing
       short-circuit operand. Only the finished values are reordered. */
    fputs("({\n",out);
    do {
        Span label=argument_label();
        size_t i=a->names.count;
        if(i && !!label.n!=!!a->names.items[0].n) error("位置實參與具名實參不得混用");
        if(label.n && contains(&a->names,label)) error("重複具名實參");
        int flag=starts("not") || starts("true") || starts("false") || bool_name(peek_word());
        add_argument(a,label,flag);
        fprintf(out,"int64_t arg_%zu; {\n",i);
        if(flag) {
            boolean_expression();
            fprintf(out,"arg_%zu=done || part; }\n",i);
        } else {
            native_sum(0);
            fprintf(out,"arg_%zu=operand_0; }\n",i);
        }
    } while(take(","));
    expect(")");
    fputs("v_",out); write_span(target); fputs("(s, depth + 1",out);
    for(size_t i=0;i<a->names.count;i++) {
        if(a->names.items[0].n) fprintf(out,", slot_%zu_%zu",a->id,i);
        else fprintf(out,", arg_%zu",i);
    }
    fputs("); })",out);
    --call_depth;
}
static void resolve_arguments(int emit) {
    for(SeedArguments *a=applications;a;a=a->next) {
        SeedArguments *sig=signature_for(a->target);
        if(!sig || sig->names.count!=a->names.count) error("實參數量或型別不符");
        if(!a->names.items[0].n) {
            if(memcmp(sig->flags,a->flags,a->names.count)) error("實參型別不符");
            continue;
        }
        for(size_t i=0;i<sig->names.count;i++) {
            size_t j=0;
            while(j<a->names.count && !same(sig->names.items[i],a->names.items[j])) ++j;
            if(j==a->names.count) error("具名實參與形參不符");
            if(sig->flags[i]!=a->flags[j]) error("實參型別不符");
            if(emit) printf("#define slot_%zu_%zu arg_%zu\n",a->id,i,j);
        }
    }
}
