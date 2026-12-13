/* 分支的退出狀態由 node_changes 的原始上限查詢。
   入口長度已還原，因此此處只能讀取，不可追加事件。 */
typedef struct {
    int kind, exits, tracking;
    size_t slot, end;
    int scan;
    size_t next, limit;
    Span binding;
    Names *changes;
} OwnershipQuery;
enum { IGNORE_CHANGE, KEEP_CHANGE, REJECT_CHANGE };
enum { SELECT_BOOL=1, SELECT_RECORD, SELECT_OPTIONAL, SELECT_LIST, SELECT_INT };

#ifdef VOILES_OWNERSHIP
#include "seed_runtime.h"
extern int64_t voiles_ownership_entry(SeedMachine *);
static int64_t ownership_fact(void *context,const char *op,const char *key) {
    OwnershipQuery *q=context;
    if(strcmp(op,"ownership_fact")) abort();
    if(!strcmp(key,"scan")) return q->scan;
    if(!strcmp(key,"next")) {
        if(q->next==q->limit) return 0;
        q->binding=node_changes.items[q->next++].binding;
        q->slot=declaration_index(&locals,q->binding);
        return 1;
    }
    if(!strcmp(key,"seen")) return declaration_in(q->changes,q->binding);
    if(!strcmp(key,"keep")) { append(q->changes,q->binding); return 0; }
    if(!strcmp(key,"branch")) return !q->kind;
    if(!strcmp(key,"boolean")) return bool_value_kind(q->kind);
    if(!strcmp(key,"record")) return q->kind>=RECORD_LIST_BASE;
    if(!strcmp(key,"optional")) return element_mask(q->kind)!=0;
    if(!strcmp(key,"nested")) return nested_kind(q->kind);
    if(!strcmp(key,"exits")) return q->exits;
    if(!strcmp(key,"loop")) return loop_depth!=0;
    if(!strcmp(key,"tracking")) return q->tracking;
    if(!strcmp(key,"visible")) return q->slot<locals.count;
    if(q->slot>=locals.count) abort();
    if(!strcmp(key,"outside")) return q->slot<collection_move_floor;
    if(!strcmp(key,"before")) return node_moved(locals.items[q->slot]);
    if(!strcmp(key,"after")) return node_moved_at(locals.items[q->slot],q->end);
    abort();
}
static int ownership_rule(OwnershipQuery query) {
    SeedMachine machine={.context=&query,.host=ownership_fact};
    return (int)voiles_ownership_entry(&machine);
}
/* 保留完整出口上限；分段只限制巡覽步數，不改變最終持有狀態。 */
static void scan_branch_changes(Names *changes,size_t end,int exits) {
    OwnershipQuery q={.scan=1,.exits=exits,.tracking=changes!=NULL,
                      .changes=changes,.next=node_changes.count,.end=end};
    while(q.next<end) {
        size_t remaining=end-q.next;
        q.limit=q.next+(remaining>8192 ? 8192 : remaining);
        SeedMachine machine={.context=&q,.host=ownership_fact};
        int64_t result=voiles_ownership_entry(&machine);
        if(result==REJECT_CHANGE) error("容器移交後仍有可達路徑");
        if(result!=IGNORE_CHANGE || q.next!=q.limit) abort();
    }
}
#else
static int ownership_rule(OwnershipQuery q) {
    if(q.kind) {
        if(bool_value_kind(q.kind)) return SELECT_BOOL;
        if(q.kind>=RECORD_LIST_BASE) return SELECT_RECORD;
        if(element_mask(q.kind)) return SELECT_OPTIONAL;
        return nested_kind(q.kind) ? SELECT_LIST : SELECT_INT;
    }
    if((q.exits && !loop_depth) || q.slot>=locals.count) return IGNORE_CHANGE;
    Span binding=locals.items[q.slot];
    int moved=node_moved_at(binding,q.end);
    if(moved==node_moved(binding)) return IGNORE_CHANGE;
    if(moved && (!q.tracking || (loop_depth && q.slot<collection_move_floor))) return REJECT_CHANGE;
    return q.tracking && !q.exits ? KEEP_CHANGE : IGNORE_CHANGE;
}
#endif
