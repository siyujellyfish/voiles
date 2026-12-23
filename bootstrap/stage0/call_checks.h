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

/* 每個函式只入列一次。incoming 及 next 用呼叫索引加一，calloc 的零值即空串列。
   函式索引、佇列和 g->current 保持從零起算，未解析目標仍用 SIZE_MAX。 */
#ifdef VOILES_CALL_CHECKS
#include "event_unit.h"
#endif
typedef struct { size_t incoming, queued; int waits; } CallNode;
typedef struct {
    /* nodes[i].queued 依入列順序索引，其餘欄位依函式編號索引。 */
    CallNode *nodes;
    size_t cursor, current, front, back, aliases_seen, last_read;
    size_t node_count, limit;
    int mode;
#ifdef VOILES_CALL_CHECKS
    EventBudget queue;
#endif
} CallGraph;

static void advance_alias_reads(CallGraph *g,size_t end);
static int next_call(CallGraph *g) {
    if(g->cursor==call_checks.count) { g->cursor=g->aliases_seen=g->last_read=0; return 0; }
    g->current=g->cursor++;
#ifndef VOILES_CALL_CHECKS
    advance_alias_reads(g,call_checks.items[g->current].alias_limit);
#endif
    return 1;
}
static int mark_caller(CallGraph *g) {
    size_t id=call_checks.items[g->current].caller;
#ifndef VOILES_CALL_CHECKS
    if(id==SIZE_MAX || g->nodes[id].waits) return 0;
#endif
    if(id>=g->node_count || g->back>=g->node_count) abort();
    g->nodes[id].waits=1;
    g->nodes[g->back++].queued=id;
    return 1;
}
static int next_incoming(CallGraph *g) {
    if(g->front>=g->back) abort();
    CallNode *node=&g->nodes[g->nodes[g->front].queued];
    if(!node->incoming) { ++g->front; return 0; }
    if(node->incoming>call_checks.count) abort();
    g->current=node->incoming-1;
    node->incoming=call_checks.items[g->current].next;
    return 1;
}
static int target_waits(CallGraph *g,CallCheck *c) {
    return c->callee!=SIZE_MAX && g->nodes[c->callee].waits;
}

/* 資料存取與反向邊追加分離；未命中的目標不加入任何邊。 */
static int resolve_callee(CallGraph *g) {
    CallCheck *c=&call_checks.items[g->current];
    c->callee=first_name_prefix(&functions,c->target,g->node_count);
    return c->callee!=SIZE_MAX;
}
static void link_callee(CallGraph *g) {
    CallCheck *c=&call_checks.items[g->current];
    size_t j=c->callee;
    c->next=g->nodes[j].incoming;
    g->nodes[j].incoming=g->current+1;
}

#ifdef VOILES_CALL_CHECKS
#include "indexed_unit.h"
extern int64_t voiles_call_checks_entry(SeedMachine *);
static int64_t call_host(void *context,const char *op,const char *fact) {
    CallGraph *g=context;
    if(!strcmp(op,"next_call")) {
        if((g->mode==3 || g->mode==5) && g->cursor==g->limit) return 0;
        return next_call(g);
    }
    if(!strcmp(op,"mark_caller")) return mark_caller(g);
    if(!strcmp(op,"next_incoming")) {
        if(g->mode!=4) abort();
        if(g->front==g->back) return -1;
        if(!take_event(&g->queue)) return -2;
        return next_incoming(g);
    }
    if(strcmp(op,"call_fact")) abort();
    if(!strcmp(fact,"mode")) return g->mode;
    if(g->mode==1) {
        if(!strcmp(fact,"edge_next")) {
            if(g->cursor==g->limit) return 0;
            g->current=g->cursor++;
            return 1;
        }
        if(!strcmp(fact,"resolve")) return resolve_callee(g);
        if(!strcmp(fact,"link")) { link_callee(g); return 0; }
        abort();
    }
    if(g->mode==2) {
        if(!strcmp(fact,"read_next")) {
            if(g->aliases_seen==g->limit) return 0;
            ++g->aliases_seen;
            return 1;
        }
        if(!strcmp(fact,"later")) {
            size_t read=last_alias_read[g->aliases_seen-1];
            return read!=SIZE_MAX && read>g->last_read;
        }
        if(!strcmp(fact,"keep_read")) { g->last_read=last_alias_read[g->aliases_seen-1]; return 0; }
        abort();
    }
    CallCheck *c=&call_checks.items[g->current];
    if(!strcmp(fact,"caller")) return c->caller!=SIZE_MAX;
    if(!strcmp(fact,"marked")) {
        if(c->caller>=g->node_count) abort();
        return g->nodes[c->caller].waits;
    }
    if(!strcmp(fact,"awaited")) return c->awaited;
    if(!strcmp(fact,"async")) return contains(&async_functions,c->target);
    if(!strcmp(fact,"reads_text")) return c->reads_text;
    if(!strcmp(fact,"consumes")) return contains(&consuming,c->target);
    if(!strcmp(fact,"active_view")) return c->active_view;
    if(!strcmp(fact,"future_read")) {
        if(g->mode!=5 || c->alias_limit<g->aliases_seen) abort();
        advance_alias_reads(g,c->alias_limit);
        return g->last_read>g->current;
    }
    if(!strcmp(fact,"target_waits")) return target_waits(g,c);
    abort();
}
/* 內層巡覽使用獨立預算，不重設外層的呼叫及別名游標。 */
static void advance_alias_reads(CallGraph *g,size_t end) {
    int saved_mode=g->mode;
    size_t saved_limit=g->limit;
    g->mode=2;
    SeedMachine machine={.context=g,.host=call_host};
    if(run_indexed_unit(voiles_call_checks_entry,machine,&g->aliases_seen,&g->limit,end,8192)) abort();
    g->mode=saved_mode;
    g->limit=saved_limit;
}
static void build_call_edges(CallGraph *g) {
    g->mode=1;
    SeedMachine machine={.context=g,.host=call_host};
    if(run_indexed_unit(voiles_call_checks_entry,machine,&g->cursor,&g->limit,call_checks.count,8192)) abort();
    g->mode=0;
    g->cursor=0;
}
/* 檢查與傳播保留獨立階段，失敗時 current 指向原順序首個錯誤。
   每次最多 2048 個呼叫或佇列事件，內層別名巡覽另有預算。 */
static int call_pass(CallGraph *g,int mode) {
    g->mode=mode;
    SeedMachine machine={.context=g,.host=call_host};
    int64_t result=run_indexed_unit(voiles_call_checks_entry,machine,&g->cursor,&g->limit,call_checks.count,2048);
    if(result) return (int)result;
    g->cursor=g->aliases_seen=g->last_read=0;
    return 0;
}
static int check_graph(CallGraph *g) {
    int result=call_pass(g,3);
    if(result) return result;
    g->mode=4;
    SeedMachine machine={.context=g,.host=call_host};
    if(run_event_unit(voiles_call_checks_entry,machine,&g->queue) || g->front!=g->back) abort();
    result=call_pass(g,5);
    g->mode=0;
    return result;
}
#else
static void advance_alias_reads(CallGraph *g,size_t end) {
    while(g->aliases_seen<end) {
        size_t read=last_alias_read[g->aliases_seen++];
        if(read!=SIZE_MAX && read>g->last_read) g->last_read=read;
    }
}
static void build_call_edges(CallGraph *g) {
    for(size_t i=0;i<call_checks.count;i++) {
        g->current=i;
        if(resolve_callee(g)) link_callee(g);
    }
}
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
    g.node_count=count;
    build_call_edges(&g);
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
