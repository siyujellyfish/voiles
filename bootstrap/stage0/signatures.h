/* 各表按解析順序遍歷，完整走完一張表時自動重置。 */
#ifdef VOILES_SIGNATURES
#include "seed_runtime.h"
extern int64_t voiles_signatures_entry(SeedMachine *);
typedef struct {
    size_t cursor, parameter, budget;
    Span target;
    int phase, paused, module;
} SignatureCursor;

static int64_t signature_host(void *context,const char *op,const char *key) {
    SignatureCursor *s=context;
    if(!strcmp(op,"next_signature")) {
        const Names *table=NULL;
        if(!strcmp(key,"boolean")) table=&seed_bool_calls;
        else if(!strcmp(key,"scalar")) table=&calls;
        else if(!strcmp(key,"unary")) table=&unary_calls;
        else if(!strcmp(key,"nullary")) table=&nullary_calls;
        else abort();
        if(s->cursor==table->count) return 0;
        if(s->cursor>table->count) abort();
        if(!s->budget) { s->paused=1; return 0; }
        --s->budget;
        s->target=table->items[s->cursor++];
        return 1;
    }
    if(strcmp(op,"signature_fact")) abort();
    if(!strcmp(key,"argument")) return 0;
    if(!strcmp(key,"phase")) return s->phase;
    if(!strcmp(key,"paused")) return s->paused;
    if(!strcmp(key,"module")) return s->module;
    if(!strcmp(key,"mark_module")) { s->module=1; return 0; }
    if(!strcmp(key,"advance_phase")) {
        if(s->paused) abort();
        s->cursor=0;
        s->parameter=SIZE_MAX;
        s->target=(Span){0};
        return ++s->phase;
    }
    if(!strcmp(key,"main")) return contains(&functions,(Span){"main",4});
    if(!strcmp(key,"lists")) return list_functions.count!=0;
    if(!strcmp(key,"bool_result")) return contains(&seed_bool_functions,s->target);
    if(!strcmp(key,"decimal_result")) return contains(&decimal_functions,s->target);
    if(!strcmp(key,"list_result")) return contains(&list_functions,s->target);
    if(!strcmp(key,"declared")) return contains(&functions,s->target);
    if(!strcmp(key,"has_signature")) return signature_of(s->target)!=NULL;
    if(!strcmp(key,"has_parameter")) {
        size_t j=first_name_index(&unary_functions,s->target);
        s->parameter=j;
        return j!=SIZE_MAX;
    }
    if(!strcmp(key,"rust")) return rust;
    size_t i=s->cursor-1, j=s->parameter;
    if(i>=unary_calls.count || j>=unary_functions.count) abort();
    if(!strcmp(key,"named")) return named_arguments.items[i].n!=0;
    if(!strcmp(key,"same_name")) return same(named_arguments.items[i],parameters.items[j]);
    if(!strcmp(key,"same_type")) {
        Span a=argument_types.items[i], b=parameter_types.items[j];
        return a.n==b.n && (!a.n || same(a,b));
    }
    abort();
}
static int verify_signatures(void) {
    /* -2 僅表示仍有記錄待讀。整批共用預算，階段與模組狀態跨批保留。 */
    SignatureCursor state={.parameter=SIZE_MAX};
    for(;;) {
        state.budget=2048;
        state.paused=0;
        SeedMachine machine={.host=signature_host,.context=&state};
        int64_t result=voiles_signatures_entry(&machine);
        if(result!=-2) {
            if(state.paused || result < -1 || result>9) abort();
            return (int)result;
        }
        if(state.budget || !state.paused) abort();
    }
}
#else
static int verify_signatures(void) {
    for(size_t i=0;i<seed_bool_calls.count;i++)
        if(!contains(&seed_bool_functions,seed_bool_calls.items[i])) return 1;
    for(size_t i=0;i<calls.count;i++)
        if(contains(&seed_bool_functions,calls.items[i])) return 2;
    for(size_t i=0;i<unary_calls.count;i++) {
        size_t j=0;
        while(j<unary_functions.count && !same(unary_functions.items[j],unary_calls.items[i])) ++j;
        if(j==unary_functions.count) return 3;
        if(!rust && named_arguments.items[i].n && !same(named_arguments.items[i],parameters.items[j]))
            return 4;
        Span expected=parameter_types.items[j], actual=argument_types.items[i];
        if(expected.n!=actual.n || (expected.n && !same(expected,actual))) return 5;
    }
    for(size_t i=0;i<calls.count;i++) if(contains(&decimal_functions,calls.items[i])) return 6;
    for(size_t i=0;i<nullary_calls.count;i++)
        if(contains(&unary_functions,nullary_calls.items[i]) || signature_of(nullary_calls.items[i])) return 3;
    int module=list_functions.count && !contains(&functions,(Span){"main",4});
    if(!module && !contains(&functions,(Span){"main",4})) return 7;
    for(size_t i=0;i<list_functions.count;i++) if(contains(&calls,list_functions.items[i])) return 8;
    for(size_t i=0;i<calls.count;i++)
        if(!contains(&functions,calls.items[i])) return 9;
    return -module;
}
#endif

static int verify_program_calls(void) {
    static const char *const messages[]={
        NULL,
        "呼叫需要 bool 返回函式",
        "呼叫需要 int 返回函式",
        "實參數量不符",
        "未知具名參數",
        "實參型別不符",
        "需要 float 呼叫位置",
        "缺少 main",
        "清單函式不可當作整數呼叫",
        "呼叫未宣告函式",
    };
    verify_calls();
    int result=verify_signatures();
    free(seed_bool_calls.items); free(seed_bool_functions.items);
    if(result==7 && single_source_io) {
        fprintf(stderr,"%s: 靜態錯誤: 首版單檔來源缺少合法的 fn main()\n",file);
        exit(1);
    }
    if(result < -1 || result >= (int)(sizeof messages/sizeof *messages)) abort();
    if(result>0) error(messages[result]);
    return result==-1;
}
