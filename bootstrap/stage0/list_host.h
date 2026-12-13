/* One frame per statement or nested scope. The parser depth is independent
   of the call budget of an individual generated helper. */
#include "seed_runtime.h"
extern int64_t voiles_list_body_entry(SeedMachine *);
typedef struct {
    const char *mode, *saved;
    unsigned depth;
    Span n, input, field;
    Names fields;
    StringToken format;
    size_t type, flag, id, ints, vars, constants, writable;
} BufferFrame;
static void run_buffer(BufferFrame frame);

static int64_t buffer_fact(BufferFrame *f,const char *key) {
    if(!strcmp(key,"depth")) return f->depth;
    if(!strcmp(key,"unsupported")) return rust || host_imported;
    if(!strcmp(key,"record")) { element=record_type(name()); return element!=NULL; }
    if(!strcmp(key,"more_types")) return f->type<element->types.count;
    if(!strcmp(key,"integer_field")) return is(element->types.items[f->type++],"int");
    if(!strcmp(key,"more_flags")) return f->flag<bool_consts.count;
    if(!strcmp(key,"input")) return same(name(),input_name);
    if(!strcmp(key,"element")) return same(name(),element->name);
    if(!strcmp(key,"writable")) return contains(&writable_ints,f->n);
    if(!strcmp(key,"duplicate")) {
        f->field=name();
        if(contains(&f->fields,f->field)) return 1;
        append(&f->fields,f->field);
        return 0;
    }
    if(!strcmp(key,"complete")) return f->fields.count==element->fields.count;
    if(!strcmp(key,"space")) {
        if(*cursor!=' ') return 0;
        ++cursor;
        return 1;
    }
    if(!strcmp(key,"row")) return same(name(),f->n);
    if(!strcmp(key,"result")) return same(name(),output_name);
    if(!strcmp(key,"output")) return output_name.n!=0;
    if(!strcmp(key,"target")) return same(f->n,output_name);
    if(!strcmp(key,"boolean")) return at_bool_binding();
    return !strcmp(f->mode,key);
}

static void buffer_signature(BufferFrame *f) {
    element_id=(size_t)(element-records);
    append(&list_results,element->name);
    size_t *flags=realloc(list_flags,list_functions.count*sizeof *flags);
    if(!flags) error("記憶體不足");
    list_flags=flags;
    list_flags[list_functions.count-1]=bool_consts.count;
    fprintf(out,"SeedList%zu v_",element_id);
    write_span(f->n);
    seed_returns_bool=0;
}

static void buffer_step(BufferFrame *f,const char *key) {
    if(!strcmp(key,"register")) {
        input_name=f->input;
        output_name=(Span){0};
        append(&list_functions,f->n);
    } else if(!strcmp(key,"fresh")) { f->field=name(); fresh_name(f->field); }
    else if(!strcmp(key,"flag")) append(&bool_consts,f->field);
    else if(!strcmp(key,"signature")) buffer_signature(f);
    else if(!strcmp(key,"emit_flag")) write_span(bool_consts.items[f->flag++]);
    else if(!strcmp(key,"literal")) integer_literal();
    else if(!strcmp(key,"atom")) atom();
    else if(!strcmp(key,"declare")) {
        fresh_name(f->n);
        f->id=locals.count;
        fprintf(out,"int64_t local_%zu;\n",f->id);
    } else if(!strcmp(key,"lookup")) f->id=local_index(f->n);
    else if(!strcmp(key,"store")) fprintf(out,"local_%zu = value; }\n",f->id);
    else if(!strcmp(key,"local")) append(&locals,f->n);
    else if(!strcmp(key,"alias")) append(&locals,f->field);
    else if(!strcmp(key,"writable")) append(&writable_ints,f->n);
    else if(!strcmp(key,"field"))
        fprintf(out,"result.data[result.count].f%zu = ",field_index(element,f->field));
    else if(!strcmp(key,"check")) fresh_name(f->n);
    else if(!strcmp(key,"format")) {
        f->format=begin_string_token();
        expect("\"");
        fputs("printf(\"%lld %lld %lld\\n\"",out);
    } else if(!strcmp(key,"read")) local_value(name());
    else if(!strcmp(key,"newline")) {
        expect("\\n\"");
        end_string_token(f->format);
    }
    else if(!strcmp(key,"finish")) { element=NULL; writable_ints.count=0; }
    else if(!strcmp(key,"save")) {
        f->ints=locals.count;
        f->vars=bool_vars.count;
        f->constants=bool_consts.count;
        f->writable=writable_ints.count;
    } else if(!strcmp(key,"restore")) {
        locals.count=f->ints;
        bool_vars.count=f->vars;
        bool_consts.count=f->constants;
        writable_ints.count=f->writable;
    } else if(!strcmp(key,"index")) fprintf(out,"int64_t local_%zu = seed_index(input,",f->ints);
    else if(!strcmp(key,"condition")) boolean_expression();
    else if(!strcmp(key,"mark")) f->saved=cursor;
    else if(!strcmp(key,"rewind")) cursor=f->saved;
    else if(!strcmp(key,"boolean")) bool_binding();
    else if(!strcmp(key,"name")) f->n=name();
    else if(!strcmp(key,"output")) {
        output_name=f->n;
        fprintf(out,"SeedList%zu result={0};\n",element_id);
    } else abort();
}

static int64_t buffer_host(void *context,const char *op,const char *key) {
    BufferFrame *f=context;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"buffer_take")) return take(key);
    if(!strcmp(op,"buffer_fact")) return buffer_fact(f,key);
    if(!strcmp(op,"expect")) expect(key);
    else if(!strcmp(op,"buffer_step")) buffer_step(f,key);
    else if(!strcmp(op,"buffer_line")) fprintf(out,"%s\n",key);
    else if(!strcmp(op,"buffer_write")) fputs(key,out);
    else if(!strcmp(op,"buffer_run")) {
        unsigned deeper=!strcmp(key,"nested") || !strcmp(key,"else_if");
        run_buffer((BufferFrame){.mode=key,.depth=f->depth+deeper});
    } else abort();
    return 0;
}

static void run_buffer(BufferFrame frame) {
    static const char *const messages[]={
        NULL,"清單函式需要獨立 C 模組","掃描器清單需要純整數結構","掃描器需要純整數結構",
        "需要整數清單","需要可變整數","追加元素型別不符","重複欄位","需要完整欄位",
        "需要空白分隔","需要輸出剛建立的字串","需要移交結果清單","清單移交後需要結束函式",
        "需要輸入清單","控制流程過深","需要唯一的頂層結果清單","返回清單型別不符",
        "區塊過深","缺少清單返回"
    };
    SeedMachine machine={.context=&frame,.host=buffer_host};
    int64_t result=voiles_list_body_entry(&machine);
    free(frame.fields.items);
    if(result>0 || result<=-(int64_t)(sizeof messages/sizeof *messages)) abort();
    if(result) error(messages[-result]);
}
static void list_signature(Span fn,Span input) {
    run_buffer((BufferFrame){.mode="signature",.n=fn,.input=input});
}
static void print_row(Span row) { run_buffer((BufferFrame){.mode="print",.n=row}); }
static void list_statements(unsigned depth) { run_buffer((BufferFrame){.mode="body",.depth=depth}); }
static void list_result(void) { run_buffer((BufferFrame){.mode="return"}); }
