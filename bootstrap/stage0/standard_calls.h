/* Ordinary public calls evaluate arguments left to right, retaining text reads. */
static int uses_os;
#ifdef VOILES_STANDARD_CALLS
#include "seed_runtime.h"
extern int64_t voiles_standard_calls_entry(SeedMachine *);
static void standard_text_argument(void);
typedef struct { Span n; int probe; size_t count, index, first; } StandardCall;
static int64_t standard_host(void *context,const char *op,const char *key) {
    StandardCall *c=context;
    if(!strcmp(op,"standard_name")) return is(c->n,key);
    if(!strcmp(op,"standard_take")) return take(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"standard_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"standard_step")) abort();
    if(!strcmp(key,"probe")) return c->probe;
    if(!strcmp(key,"os")) uses_os=1;
    else if(!strcmp(key,"integer")) {
        fprintf(out,"int64_t arg%zu; {\n",c->count);
        native_sum(0);
        fprintf(out,"arg%zu=operand_0; }\n",c->count++);
    } else if(!strcmp(key,"text")) {
        fprintf(out,"AUTO_TEXT arg%zu=",c->count++);
        standard_text_argument();
        fputs(";\n",out);
    } else if(!strcmp(key,"skip_path")) c->index=c->first=1;
    else if(!strcmp(key,"more")) return c->index<c->count;
    else if(!strcmp(key,"argument")) fprintf(out,"arg%zu",c->index++);
    else if(!strcmp(key,"length")) fprintf(out,"%zu",c->count-c->first);
    else abort();
    return 0;
}
static int standard_call(Span n,int probe) {
    StandardCall frame={.n=n,.probe=probe};
    SeedMachine machine={.context=&frame,.host=standard_host};
    return (int)voiles_standard_calls_entry(&machine);
}
#endif

static enum StandardResult standard_result(Span n) {
    if(!public_cli || single_source_io || host_imported || !n.n ||
       contains(&source_function_names,n) || contains(&imported_aliases,n)) return NOT_STANDARD;
#ifdef VOILES_STANDARD_CALLS
    return (enum StandardResult)standard_call(n,1);
#else
    if(is(n,"arg") || is(n,"read_utf8") || is(n,"path_join")) return STANDARD_TEXT;
    if(is(n,"read_bytes")) return STANDARD_BYTES;
    if(is(n,"argc") || is(n,"stdout") || is(n,"stderr") || is(n,"write_utf8") ||
       is(n,"write_bytes") || is(n,"file_len") || is(n,"file_byte") || is(n,"process_run")) return STANDARD_INT;
    return NOT_STANDARD;
#endif
}

static enum StandardResult standard_call_ahead(void) {
    Span n=peek_word();
    enum StandardResult result=standard_result(n);
    if(result==NOT_STANDARD) return result;
    const char *saved=cursor;
    cursor=n.p+n.n;
    int call=at("(");
    cursor=saved;
    return call ? result : NOT_STANDARD;
}

static void standard_text_argument(void) {
    Span n=peek_word();
    if(text_name(n)) {
        const char *saved=cursor;
        (void)name();
        if(at(",") || at(")")) {
            fprintf(out,"retain(local_%zu)",text_id(n));
            return;
        }
        cursor=saved;
    }
    text_expression();
}

static void emit_standard(Span n) {
#ifdef VOILES_STANDARD_CALLS
    uses_text=1;
    int result=standard_call(n,0);
    if(result==-1) error("標準函式引數過多");
    if(result==-2) error("標準函式缺少引數");
#else
    size_t count=0,minimum=1,maximum=1;
    int join=is(n,"path_join"), write=is(n,"write_utf8"), byte=is(n,"file_byte");
    int bytes=is(n,"write_bytes"), process=is(n,"process_run"), argument=is(n,"arg");
    if(join || write || byte) minimum=maximum=2;
    if(bytes || process) maximum=SIZE_MAX;
    if(is(n,"argc")) minimum=maximum=0;
    uses_text=1;
    if(join || write || byte || bytes || process || is(n,"file_len")) uses_os=1;
    expect("(");
    fputs("({ ",out);
    if(!take(")")) {
        do {
            if(count==maximum) error("標準函式引數過多");
            if(argument || ((byte || bytes) && count>0)) {
                fprintf(out,"int64_t arg%zu; {\n",count);
                native_sum(0);
                fprintf(out,"arg%zu=operand_0; }\n",count);
            } else {
                fprintf(out,"AUTO_TEXT arg%zu=",count);
                standard_text_argument();
                fputs(";\n",out);
            }
            ++count;
        } while(take(","));
        expect(")");
    }
    if(count<minimum) error("標準函式缺少引數");
    if(argument) fputs("argument(arg0,SEED_SITE)",out);
    else if(is(n,"argc")) fputs("((int64_t)arg_count)",out);
    else if(join) fputs("join_text_path(arg0,arg1,SEED_SITE)",out);
    else if(write) fputs("write_data(arg0,arg1->data,arg1->size,SEED_SITE)",out);
    else if(byte) fputs("file_byte(arg0,arg1,SEED_SITE)",out);
    else if(is(n,"file_len")) fputs("file_size(arg0,SEED_SITE)",out);
    else if(is(n,"read_utf8")) fputs("read_text(arg0,SEED_SITE)",out);
    else if(is(n,"read_bytes")) fputs("read_byte_list(arg0,SEED_SITE)",out);
    else if(process || bytes) {
        if(process) fputs("run_process((Text*[]){",out);
        else fputs("write_list(arg0,",out);
        size_t first=bytes?1:0;
        if(first<count) {
            if(bytes) fputs("(int64_t[]){",out);
            for(size_t i=first;i<count;++i) fprintf(out,"%sarg%zu",i==first?"":",",i);
            fputs("}",out);
        } else fputs("NULL",out);
        fprintf(out,",%zu,SEED_SITE)",count-first);
    } else fprintf(out,"print_text(%s,arg0,SEED_SITE)",is(n,"stdout")?"stdout":"stderr");
    fputs("; })",out);
#endif
}
