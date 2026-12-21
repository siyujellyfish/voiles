/* Ordinary public calls evaluate arguments left to right, retaining text reads. */
static int uses_os;
#ifdef VOILES_STANDARD_CALLS
#include "event_unit.h"
#include "indexed_unit.h"
extern int64_t voiles_standard_calls_entry(SeedMachine *);
typedef enum { STD_RESULT, STD_AHEAD, STD_EMIT, STD_ITEMS, STD_EXPAND } StandardMode;
typedef struct {
    Span n, arg;
    StandardMode mode;
    size_t count, index, first, limit;
    EventBudget budget;
    const char *saved;
} StandardCall;

static int64_t standard_host(void *context,const char *op,const char *key) {
    StandardCall *c=context;
    if(!strcmp(op,"standard_name")) return is(c->n,key);
    if(!strcmp(op,"standard_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"standard_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"standard_step")) abort();
    if(!strcmp(key,"probe")) return c->mode==STD_RESULT || c->mode==STD_AHEAD;
    if(!strcmp(key,"ahead")) return c->mode==STD_AHEAD;
    if(!strcmp(key,"public")) return public_cli;
    if(!strcmp(key,"single")) return single_source_io;
    if(!strcmp(key,"host")) return host_imported;
    if(!strcmp(key,"empty")) return !c->n.n;
    if(!strcmp(key,"defined")) return contains(&source_function_names,c->n);
    if(!strcmp(key,"alias")) return contains(&imported_aliases,c->n);
    if(!strcmp(key,"reading")) return c->mode==STD_ITEMS;
    if(!strcmp(key,"writing")) return c->mode==STD_EXPAND;
    if(!strcmp(key,"event")) return take_event(&c->budget);
    if(!strcmp(key,"first")) return c->count==0;
    if(!strcmp(key,"fixed_count")) {
        if(c->count>2) abort();
        return (int)c->count;
    }
    if(!strcmp(key,"items") || !strcmp(key,"expand")) {
        SeedMachine machine={.context=c,.host=standard_host};
        c->mode=!strcmp(key,"items") ? STD_ITEMS : STD_EXPAND;
        int64_t result=c->mode==STD_ITEMS
            ? run_event_unit(voiles_standard_calls_entry,machine,&c->budget)
            : run_indexed_unit(voiles_standard_calls_entry,machine,&c->index,&c->limit,c->count,2048);
        c->mode=STD_EMIT;
        return result;
    }
    if(!strcmp(key,"after_name")) { cursor=c->n.p+c->n.n; return 0; }
    if(!strcmp(key,"os")) uses_os=1;
    else if(!strcmp(key,"integer")) {
        fprintf(out,"int64_t arg%zu; {\n",c->count);
        native_sum(0);
        fprintf(out,"arg%zu=operand_0; }\n",c->count++);
    } else if(!strcmp(key,"text_begin")) fprintf(out,"AUTO_TEXT arg%zu=",c->count++);
    else if(!strcmp(key,"local")) { c->arg=peek_word(); return text_name(c->arg); }
    else if(!strcmp(key,"source")) { c->saved=cursor; (void)name(); }
    else if(!strcmp(key,"rewind")) cursor=c->saved;
    else if(!strcmp(key,"retain")) fprintf(out,"retain(local_%zu)",text_id(c->arg));
    else if(!strcmp(key,"expression")) text_expression();
    else if(!strcmp(key,"skip_path")) c->index=c->first=1;
    else if(!strcmp(key,"next")) return c->index<c->limit;
    else if(!strcmp(key,"more")) return c->index<c->count;
    else if(!strcmp(key,"argument")) fprintf(out,"arg%zu",c->index++);
    else if(!strcmp(key,"length")) fprintf(out,"%zu",c->count-c->first);
    else abort();
    return 0;
}
static int standard_call(Span n,StandardMode mode) {
    StandardCall frame={.n=n,.mode=mode};
    SeedMachine machine={.context=&frame,.host=standard_host};
    return (int)voiles_standard_calls_entry(&machine);
}
static enum StandardResult standard_result(Span n) {
    return (enum StandardResult)standard_call(n,STD_RESULT);
}
static enum StandardResult standard_call_ahead(void) {
    const char *saved=cursor;
    int result=standard_call(peek_word(),STD_AHEAD);
    cursor=saved;
    return (enum StandardResult)result;
}
#else
static enum StandardResult standard_result(Span n) {
    if(!public_cli || single_source_io || host_imported || !n.n ||
       contains(&source_function_names,n) || contains(&imported_aliases,n)) return NOT_STANDARD;
    if(is(n,"arg") || is(n,"read_utf8") || is(n,"path_join")) return STANDARD_TEXT;
    if(is(n,"read_bytes")) return STANDARD_BYTES;
    if(is(n,"argc") || is(n,"stdout") || is(n,"stderr") || is(n,"write_utf8") ||
       is(n,"write_bytes") || is(n,"file_len") || is(n,"file_byte") || is(n,"process_run")) return STANDARD_INT;
    return NOT_STANDARD;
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
#endif

static void emit_standard(Span n) {
#ifdef VOILES_STANDARD_CALLS
    uses_text=1;
    int result=standard_call(n,STD_EMIT);
    if(result==-1) error("標準函式引數過多");
    if(result==-3) error("標準函式缺少引數");
    if(result) abort();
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
