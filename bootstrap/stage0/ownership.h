/* 分支的退出狀態由 node_changes 的原始上限查詢。
   入口長度已還原，因此此處只能讀取，不可追加事件。 */
typedef struct {
    int kind, exits, tracking;
    size_t slot, end;
} OwnershipQuery;
enum { IGNORE_CHANGE, KEEP_CHANGE, REJECT_CHANGE };
enum { SELECT_BOOL=1, SELECT_RECORD, SELECT_OPTIONAL, SELECT_LIST, SELECT_INT };

#ifdef VOILES_OWNERSHIP
#include "seed_runtime.h"
extern int64_t voiles_ownership_entry(SeedMachine *);
static int64_t ownership_fact(void *context,const char *op,const char *key) {
    OwnershipQuery *q=context;
    if(strcmp(op,"ownership_fact")) abort();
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
