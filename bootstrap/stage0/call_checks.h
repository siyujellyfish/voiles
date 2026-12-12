/* 參數、回傳及借用檢查可在函式宣告之前遇到呼叫。記錄來源語句，
   待所有簽章與消耗行為確定後，再驗證呼叫型態和跨函式等待。 */
typedef struct {
    Span target;
    size_t caller, callee, next;
    DiagnosticSite site;
    int awaited, reads_text, active_view;
    size_t alias_limit;
} CallCheck;
static struct { CallCheck *items; size_t count, capacity; } call_checks;

static size_t remember_call(Span target,int awaited) {
    if(call_checks.count==call_checks.capacity) {
        if(call_checks.capacity>SIZE_MAX/2/sizeof(CallCheck)) error("呼叫表過大");
        size_t cap=call_checks.capacity ? call_checks.capacity*2 : 32;
        CallCheck *next=realloc(call_checks.items,cap*sizeof *next);
        if(!next) error("記憶體不足");
        call_checks.items=next;
        call_checks.capacity=cap;
    }
    size_t index=call_checks.count++;
    call_checks.items[index]=(CallCheck){
        .caller=functions.count ? functions.count-1 : SIZE_MAX,
        .target=target,.site=diagnostic,.awaited=awaited,
        .active_view=selections.count!=0,.alias_limit=aliases.count
    };
    parsed_calls=call_checks.count;
    return index;
}

/* 每個函式只入列一次。反向邊以呼叫編號串接，SIZE_MAX 代表空串列。 */
typedef struct { size_t incoming, queued; int waits; } CallNode;
typedef struct {
    /* nodes[i].queued 依入列順序索引，其餘欄位依函式編號索引。 */
    CallNode *nodes;
    size_t cursor, current, front, back, aliases_seen, last_read;
} CallGraph;

static int next_call(CallGraph *g) {
    if(g->cursor==call_checks.count) { g->cursor=g->aliases_seen=g->last_read=0; return 0; }
    g->current=g->cursor++;
    CallCheck *c=&call_checks.items[g->current];
    /* 別名依宣告順序追加，只需要目前前綴的最晚讀取。 */
    while(g->aliases_seen<c->alias_limit) {
        size_t read=last_alias_read[g->aliases_seen++];
        if(read>g->last_read) g->last_read=read;
    }
    return 1;
}
static int mark_caller(CallGraph *g) {
    size_t id=call_checks.items[g->current].caller;
    if(id==SIZE_MAX || g->nodes[id].waits) return 0;
    g->nodes[id].waits=1;
    g->nodes[g->back++].queued=id;
    return 1;
}
static int next_incoming(CallGraph *g) {
    if(g->front>=g->back) abort();
    CallNode *node=&g->nodes[g->nodes[g->front].queued];
    if(node->incoming==SIZE_MAX) { ++g->front; return 0; }
    g->current=node->incoming;
    node->incoming=call_checks.items[g->current].next;
    return 1;
}
static int target_waits(CallGraph *g,CallCheck *c) {
    return c->callee!=SIZE_MAX && g->nodes[c->callee].waits;
}

#ifdef VOILES_CALL_CHECKS
#include "seed_runtime.h"
extern int64_t voiles_call_checks_entry(SeedMachine *);
static int64_t call_host(void *context,const char *op,const char *fact) {
    CallGraph *g=context;
    if(!strcmp(op,"next_call")) return next_call(g);
    if(!strcmp(op,"mark_caller")) return mark_caller(g);
    if(!strcmp(op,"next_incoming")) return next_incoming(g);
    if(strcmp(op,"call_fact")) abort();
    CallCheck *c=&call_checks.items[g->current];
    if(!strcmp(fact,"awaited")) return c->awaited;
    if(!strcmp(fact,"async")) return contains(&async_functions,c->target);
    if(!strcmp(fact,"reads_text")) return c->reads_text;
    if(!strcmp(fact,"consumes")) return contains(&consuming,c->target);
    if(!strcmp(fact,"active_view")) return c->active_view;
    if(!strcmp(fact,"future_read")) return g->last_read>g->current;
    if(!strcmp(fact,"target_waits")) return target_waits(g,c);
    abort();
}
static int check_graph(CallGraph *g) {
    SeedMachine machine={.context=g,.host=call_host};
    return (int)voiles_call_checks_entry(&machine);
}
#else
static int check_graph(CallGraph *g) {
    while(next_call(g)) {
        CallCheck *c=&call_checks.items[g->current];
        if(c->awaited!=contains(&async_functions,c->target)) return 1;
        if(c->reads_text && contains(&consuming,c->target)) return 2;
        if(c->awaited) mark_caller(g);
    }
    while(g->front<g->back) while(next_incoming(g)) mark_caller(g);
    while(next_call(g)) {
        CallCheck *c=&call_checks.items[g->current];
        if((c->awaited || target_waits(g,c)) &&
           (c->active_view || g->last_read>g->current)) return 3;
    }
    return 0;
}
#endif
static void verify_calls(void) {
    CallGraph g={0};
    size_t count=async_functions.count ? functions.count : 0;
    g.nodes=calloc(count,sizeof *g.nodes);
    if(!g.nodes && count) error("記憶體不足");
    for(size_t i=0;i<count;i++) g.nodes[i].incoming=SIZE_MAX;
    for(size_t i=0;i<call_checks.count;i++) {
        CallCheck *c=&call_checks.items[i];
        c->callee=SIZE_MAX;
        for(size_t j=0;j<count;j++) if(same(functions.items[j],c->target)) {
            c->callee=j;
            c->next=g.nodes[j].incoming;
            g.nodes[j].incoming=i;
            break;
        }
    }
    int failure=check_graph(&g);
    if(failure) {
        CallCheck c=call_checks.items[g.current];
        if(failure==1) value_failure_at(c.site,c.awaited ? "等待需要 async 函式" : "async 呼叫需要直接等待");
        if(failure==2) value_failure_at(c.site,"需要明確移交字串");
        if(failure!=3) abort();
        statement_error(c.site,"靜態錯誤: VB15-01-A：有效借用不得跨直接 await");
        error("有效借用不能跨越等待");
    }
    free(g.nodes);
    free(call_checks.items);
    free(async_functions.items);
}
