/* 兩種宣告路徑使用相同的等待限制，保留原診斷位置與訊息。 */
typedef enum {
    WAIT_ENTRY, WAIT_TAIL, WAIT_PARAMETER, WAIT_RESULT,
    WAIT_RAW_PARAMETER, WAIT_FACTORY, WAIT_TEXT
} AwaitSite;
typedef struct { AwaitSite site; Span type; } AwaitQuery;

#ifdef VOILES_AWAIT_RULES
#include "seed_runtime.h"
extern int64_t voiles_await_rules_entry(SeedMachine *);
static int64_t await_host(void *context,const char *op,const char *key) {
    AwaitQuery *q=context;
    if(strcmp(op,"await_fact")) abort();
    if(!strcmp(key,"entry")) return q->site==WAIT_ENTRY;
    if(!strcmp(key,"main")) return is(q->type,"main");
    if(!strcmp(key,"comma")) return at(",");
    if(!strcmp(key,"tail")) return q->site==WAIT_TAIL;
    if(!strcmp(key,"int")) return is(q->type,"int");
    if(!strcmp(key,"bool")) return is(q->type,"bool");
    if(!strcmp(key,"parameter")) return q->site==WAIT_PARAMETER || q->site==WAIT_RAW_PARAMETER;
    if(!strcmp(key,"optional")) return optional_signature_mask(q->type)!=0;
    if(!strcmp(key,"collection")) return (q->site==WAIT_PARAMETER || q->site==WAIT_RESULT) && collection_type_kind(q->type)!=0;
    if(!strcmp(key,"factory")) return q->site==WAIT_FACTORY;
    if(!strcmp(key,"text_entry")) return q->site==WAIT_TEXT;
    abort();
}
static int await_rule(AwaitQuery query) {
    SeedMachine machine={.context=&query,.host=await_host};
    return (int)voiles_await_rules_entry(&machine);
}
#else
static int await_rule(AwaitQuery q) {
    if(q.site==WAIT_ENTRY) return is(q.type,"main");
    if(q.site==WAIT_TAIL) return at(",")?2:0;
    if(is(q.type,"int")) return 0;
    if(q.site==WAIT_RAW_PARAMETER) return 5;
    if(q.site==WAIT_PARAMETER)
        return optional_signature_mask(q.type)?3:collection_type_kind(q.type)?4:5;
    if(q.site==WAIT_FACTORY) return 9;
    if(q.site==WAIT_TEXT) return 10;
    if(is(q.type,"bool")) return 6;
    return optional_signature_mask(q.type)?7:collection_type_kind(q.type)?8:11;
}
#endif

static void check_await(AwaitSite site,Span type) {
    static const char *const messages[]={
        NULL,"main 必須是同步入口","直接等待限單一參數",
        "Optional 形參不符或跨等待","容器形參型別不符或跨等待","直接等待引數需要 int",
        "種子僅支援整數等待結果","Optional 返回不符或跨等待","容器返回型別不符或跨等待",
        "結構工廠需要無參數函式","需要整數入口","直接等待結果需要 int"
    };
    int code=await_rule((AwaitQuery){site,type});
    if(code<0 || code>=(int)(sizeof messages/sizeof *messages)) abort();
    if(code) error(messages[code]);
}
