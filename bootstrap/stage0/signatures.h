static int same_argument_type(Span a,Span b) {
    if(a.n!=b.n || !a.n) return a.n==b.n;
    if(a.p==b.p) return 1;
    if(!same(a,b)) return 0;
    return !active_module || record_type(a)==record_type(b);
}

static int signature_failure(int code,const ReturnSite *rows,size_t index) {
    if(rows && rows[index].message)
        report_statement((DiagnosticSite){.origin=rows[index].origin},rows[index].message);
    return code;
}

/* 各表按解析順序遍歷，完整走完一張表時自動重置。 */
#ifdef VOILES_SIGNATURES
#include "event_unit.h"
extern int64_t voiles_signatures_entry(SeedMachine *);
typedef struct {
    size_t cursor, parameter;
    EventBudget budget;
    Span target;
    int phase, module;
} SignatureCursor;

static int64_t signature_host(void *context,const char *op,const char *key) {
    SignatureCursor *s=context;
#ifdef VOILES_SINGLE_EXPR
    if(!strcmp(op,"next_signature") && !strcmp(key,"single")) {
        if(s->cursor==single_call_count) return 0;
        if(s->cursor>single_call_count) abort();
        if(!take_event(&s->budget)) return 0;
        s->target=single_calls[s->cursor++].name;
        return 1;
    }
    if(!strcmp(op,"signature_fact") && !strcmp(key,"single_role")) {
        if(!s->cursor || s->cursor>single_call_count) abort();
        return single_calls[s->cursor-1].role;
    }
#endif
    if(!strcmp(op,"next_signature")) {
        const Names *table=NULL;
        if(!strcmp(key,"boolean")) table=&seed_bool_calls;
        else if(!strcmp(key,"scalar")) table=&calls;
        else if(!strcmp(key,"unary")) table=&unary_calls;
        else if(!strcmp(key,"nullary")) table=&nullary_calls;
        else abort();
        if(s->cursor==table->count) return 0;
        if(s->cursor>table->count) abort();
        if(!take_event(&s->budget)) return 0;
        s->target=table->items[s->cursor++];
        return 1;
    }
    if(strcmp(op,"signature_fact")) abort();
    if(!strcmp(key,"argument")) return 0;
    if(!strcmp(key,"phase")) return s->phase;
    if(!strcmp(key,"paused")) return s->budget.paused;
    if(!strcmp(key,"module")) return s->module;
    if(!strcmp(key,"mark_module")) { s->module=1; return 0; }
    if(!strcmp(key,"advance_phase")) {
        if(s->budget.paused) abort();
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
        return same_argument_type(a,b);
    }
    abort();
}
static int verify_signatures(void) {
    /* -2 僅表示仍有記錄待讀。整批共用預算，階段與模組狀態跨批保留。 */
    SignatureCursor state={.parameter=SIZE_MAX};
#ifdef VOILES_SINGLE_EXPR
    if(single_call_count) state.phase=-2;
#endif
    SeedMachine machine={.host=signature_host,.context=&state};
    int64_t result=run_event_unit(voiles_signatures_entry,machine,&state.budget);
#ifdef VOILES_SINGLE_EXPR
    if(result>=10 && result<=13) {
        if(!state.cursor || state.cursor>single_call_count) abort();
        const SingleCall *call=&single_calls[state.cursor-1];
        cursor=result==10 ? call->name.p : call->site;
        return (int)result;
    }
#endif
    if(result < -1 || result>9) abort();
    if(result>0 && result!=7) {
        if(!state.cursor) abort();
        const ReturnSite *rows=state.phase==0 ? bool_sites : state.phase==2 ? unary_sites : state.phase==4 ? nullary_sites : scalar_sites;
        return signature_failure((int)result,rows,state.cursor-1);
    }
    return (int)result;
}
#else
static int verify_signatures(void) {
    for(size_t i=0;i<seed_bool_calls.count;i++)
        if(!contains(&seed_bool_functions,seed_bool_calls.items[i])) return signature_failure(1,bool_sites,i);
    for(size_t i=0;i<calls.count;i++)
        if(contains(&seed_bool_functions,calls.items[i])) return signature_failure(2,scalar_sites,i);
    for(size_t i=0;i<unary_calls.count;i++) {
        size_t j=0;
        while(j<unary_functions.count && !same(unary_functions.items[j],unary_calls.items[i])) ++j;
        if(j==unary_functions.count) return signature_failure(3,unary_sites,i);
        if(!rust && named_arguments.items[i].n && !same(named_arguments.items[i],parameters.items[j]))
            return signature_failure(4,unary_sites,i);
        Span expected=parameter_types.items[j], actual=argument_types.items[i];
        if(!same_argument_type(expected,actual)) return signature_failure(5,unary_sites,i);
    }
    for(size_t i=0;i<calls.count;i++) if(contains(&decimal_functions,calls.items[i])) return signature_failure(6,scalar_sites,i);
    for(size_t i=0;i<nullary_calls.count;i++)
        if(contains(&unary_functions,nullary_calls.items[i]) || signature_of(nullary_calls.items[i])) return signature_failure(3,nullary_sites,i);
    int module=list_functions.count && !contains(&functions,(Span){"main",4});
    if(!module && !contains(&functions,(Span){"main",4})) return 7;
    for(size_t i=0;i<list_functions.count;i++) if(contains(&calls,list_functions.items[i])) return signature_failure(8,scalar_sites,i);
    for(size_t i=0;i<calls.count;i++)
        if(!contains(&functions,calls.items[i])) return signature_failure(9,scalar_sites,i);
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
        "靜態錯誤: 找不到合法的無參數函式宣告",
        "靜態錯誤: 回傳值型別與函式標註不一致",
        "靜態錯誤: 整數加減左運算元必須為 int",
        "靜態錯誤: 整數加減右運算元必須為 int",
    };
    verify_calls();
    int result=verify_signatures();
    free(bool_sites); bool_sites=NULL;
    free(scalar_sites); free(unary_sites); free(nullary_sites);
    scalar_sites=unary_sites=nullary_sites=NULL;
#ifdef VOILES_SINGLE_EXPR
    free(single_calls);
    single_calls=NULL;
    single_call_capacity=single_call_count=0;
#endif
    free(seed_bool_calls.items); free(seed_bool_functions.items);
    if(result==7 && single_source_io) {
        fprintf(stderr,"%s: 靜態錯誤: 首版單檔來源缺少合法的 fn main()\n",file);
        exit(1);
    }
    if(result < -1 || result >= (int)(sizeof messages/sizeof *messages)) abort();
    if(result>0) error(messages[result]);
    return result==-1;
}
