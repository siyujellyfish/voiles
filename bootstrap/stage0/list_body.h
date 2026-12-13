/* The seed accepts a consumed integer buffer, boolean flags and one
   record-list result. Scalar conditions share the normal seed checker. */
static Names list_functions, writable_ints, list_results;
static size_t *list_flags;
static Span input_name, output_name;
static SeedRecord *element;
static size_t element_id;

static void fresh_name(Span n) {
    if(same(n,input_name) || same(n,output_name) || !local_allowed(DECLARE_UNIQUE,n))
        error("重複區域名稱");
}

#ifdef VOILES_LIST_BODY
#include "list_host.h"
#else
static void list_signature(Span fn,Span input) {
    if(rust || host_imported) error("清單函式需要獨立 C 模組");
    expect("["); expect("int"); expect("]");
    input_name=input;
    output_name=(Span){0};
    append(&list_functions,fn);
    while(take(",")) {
        Span flag=name();
        fresh_name(flag);
        expect(":"); expect("bool");
        append(&bool_consts,flag);
    }
    expect(")"); expect("->"); expect("list"); expect("[");
    element=record_type(name());
    if(!element) error("掃描器清單需要純整數結構");
    expect("]");
    for(size_t i=0;i<element->types.count;i++) if(!is(element->types.items[i],"int")) error("掃描器需要純整數結構");
    element_id=(size_t)(element-records);
    append(&list_results,element->name);
    size_t *flags=realloc(list_flags,list_functions.count*sizeof *flags);
    if(!flags) error("記憶體不足");
    list_flags=flags;
    list_flags[list_functions.count-1]=bool_consts.count;
    fprintf(out,"SeedList%zu v_",element_id);
    write_span(fn);
    fputs("(SeedMachine *s, unsigned depth, SeedInts input",out);
    for(size_t i=0;i<bool_consts.count;i++) {
        fputs(", _Bool b_",out);
        write_span(bool_consts.items[i]);
    }
    fputs(") {\nseed_enter(s,depth);\n",out);
    seed_returns_bool=0;
}

static void list_int_value(void) {
    if(take("len")) {
        expect("(");
        if(!same(name(),input_name)) error("需要整數清單");
        expect(")");
        fputs("input.count",out);
    } else if(take("-")) {
        fputs("-",out);
        integer_literal();
    } else atom();
}

static void list_integer(Span n,int declaration,int mutable) {
    size_t id=locals.count;
    if(declaration) {
        fresh_name(n);
        fprintf(out,"int64_t local_%zu;\n",id);
    } else {
        if(!contains(&writable_ints,n)) error("需要可變整數");
        id=local_index(n);
    }
    expect("=");
    fputs("{ int64_t value = ",out);
    list_int_value();
    fputs(";\n",out);
    while(take("*")) {
        fputs("value = seed_mul(value,",out);
        list_int_value();
        fputs(");\n",out);
    }
    while(at("+") || at("-")) {
        int minus=take("-");
        if(!minus) expect("+");
        fprintf(out,"value = seed_%s(value,",minus?"sub":"add");
        list_int_value();
        fputs(");\n",out);
    }
    fprintf(out,"local_%zu = value; }\n",id);
    if(declaration) {
        append(&locals,n);
        if(mutable) append(&writable_ints,n);
    }
}

static void append_element(void) {
    expect("."); expect("append"); expect("(");
    if(!same(name(),element->name)) error("追加元素型別不符");
    expect("(");
    Names fields={0};
    fputs("result.data=seed_reserve(",out);
    /* Grow before writing and evaluate each initializer in source order. */
    fputs("result.data,&result.capacity,result.count,sizeof *result.data);\n",out);
    do {
        Span field=name();
        if(contains(&fields,field)) error("重複欄位");
        append(&fields,field);
        expect("=");
        fprintf(out,"result.data[result.count].f%zu = ",field_index(element,field));
        list_int_value();
        fputs(";\n",out);
    } while(take(","));
    if(fields.count!=element->fields.count) error("需要完整欄位");
    free(fields.items);
    expect(")"); expect(")");
    fputs("++result.count;\n",out);
}

static void print_row(Span row) {
    fresh_name(row);
    expect("="); expect("f");
    StringToken frame=begin_string_token();
    expect("\"");
    fputs("printf(\"%lld %lld %lld\\n\"",out);
    for(int i=0;i<3;i++) {
        if(i && *cursor!=' ') error("需要空白分隔");
        if(i) ++cursor;
        fputs(",(long long)",out);
        if(take("{")) { local_value(name()); expect("}"); }
        else integer_literal();
    }
    expect("\\n\"");
    end_string_token(frame);
    expect("stdout"); expect("(");
    if(!same(name(),row)) error("需要輸出剛建立的字串");
    expect(")");
    fputs(");\n",out);
}

static void list_statements(unsigned depth);
static void list_block(unsigned depth,int borrow) {
    size_t ints=locals.count, vars=bool_vars.count, constants=bool_consts.count;
    size_t writable=writable_ints.count;
    fputs("{\n",out);
    if(borrow) {
        if(!same(name(),input_name)) error("需要輸入清單");
        expect("[");
        fprintf(out,"int64_t local_%zu = seed_index(input,",ints);
        list_int_value();
        fputs(");\n",out);
        expect("]"); expect("as");
        Span alias=name();
        fresh_name(alias);
        append(&locals,alias);
    }
    expect("{");
    list_statements(depth+1);
    expect("}");
    fputs("}\n",out);
    locals.count=ints;
    bool_vars.count=vars;
    bool_consts.count=constants;
    writable_ints.count=writable;
}

static void list_condition(unsigned depth,int loop) {
    if(depth>=192) error("控制流程過深");
    expect("(");
    fputs(loop?"for (;;) {\n":"{\n",out);
    boolean_expression();
    expect(")");
    fputs(loop?"if (!(done || part)) break;\n":"if (done || part) ",out);
    list_block(depth,0);
    if(!loop && take("else")) {
        fputs("else ",out);
        if(take("if")) list_condition(depth+1,0);
        else list_block(depth,0);
    }
    fputs("}\n",out);
}

static void list_statements(unsigned depth) {
    if(depth>=192) error("區塊過深");
    while(!at("}") && !at("return")) {
        if(take("if")) list_condition(depth,0);
        else if(take("while")) list_condition(depth,1);
        else if(take("with")) list_block(depth,1);
        else if(at_bool_binding()) {
            const char *saved=cursor;
            if(take("var") || take("const")) fresh_name(name());
            cursor=saved;
            bool_binding();
        } else {
            int mutable=take("var");
            int declaration=mutable || take("const");
            Span n=name();
            if(declaration) {
                expect(":");
                if(!mutable && take("str")) { print_row(n); continue; }
                if(take("list")) {
                    if(depth || !mutable || output_name.n) error("需要唯一的頂層結果清單");
                    fresh_name(n);
                    expect("[");
                    if(!same(name(),element->name)) error("返回清單型別不符");
                    expect("]"); expect("="); expect("["); expect("]");
                    output_name=n;
                    fprintf(out,"SeedList%zu result={0};\n",element_id);
                    continue;
                }
                expect("int");
            } else if(same(n,output_name)) { append_element(); continue; }
            list_integer(n,declaration,mutable);
        }
    }
    if(!depth && !at("return")) error("缺少清單返回");
}

static void list_result(void) {
    if(!same(name(),output_name)) error("需要移交結果清單");
    expect("."); expect("move"); expect("("); expect(")");
    fputs("free(input.data);\n",out);
    if(!at("}")) error("清單移交後需要結束函式");
    element=NULL;
    writable_ints.count=0;
}
#endif
