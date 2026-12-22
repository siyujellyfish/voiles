/* 初代與後代共用欄位求值和診斷。清單暫存值不會進入 locals。 */
typedef enum { CONSTRUCT_RECORD, MOVE_RECORD, CALL_METHOD, WRITE_FIELD } RecordOperation;
typedef struct {
    RecordOperation op;
    SeedRecord *type;
    size_t id, index, limit;
    Names *supplied, *pending;
    Span field;
    int element, mutable, same_result, writes;
} RecordQuery;

static void field_default(SeedRecord *,size_t,size_t);

#ifdef VOILES_RECORD_RULES
#include "indexed_unit.h"
extern int64_t voiles_record_rules_entry(SeedMachine *);
static int64_t record_host(void *context,const char *op,const char *key) {
    RecordQuery *q=context;
    if(!strcmp(op,"record_next")) {
        if(q->index==q->limit) return 0;
        if(q->index>=q->type->fields.count) abort();
        q->field=q->type->fields.items[q->index++];
        return 1;
    }
    if(!strcmp(op,"record_action")) {
        if(!strcmp(key,"default")) field_default(q->type,q->id,q->index-1);
        else if(!strcmp(key,"pending")) append(q->pending,q->field);
        else abort();
        return 0;
    }
    if(strcmp(op,"record_fact")) abort();
    if(!strcmp(key,"construct")) return q->op==CONSTRUCT_RECORD;
    if(!strcmp(key,"last_segment")) return q->limit==q->type->fields.count;
    if(!strcmp(key,"move")) return q->op==MOVE_RECORD;
    if(!strcmp(key,"method")) return q->op==CALL_METHOD;
    if(!strcmp(key,"supplied")) return contains(q->supplied,q->field);
    if(!strcmp(key,"default")) return q->type->defaults.items[q->index-1].n!=0;
    if(!strcmp(key,"element")) return q->element;
    if(!strcmp(key,"partial")) return q->pending && q->pending->count;
    if(!strcmp(key,"mutable")) return q->mutable;
    if(!strcmp(key,"same_type")) return q->type && record_type(local_record_type(locals.items[q->id]))==q->type;
    if(!strcmp(key,"borrowed")) return declaration_in(&borrowed_nodes,locals.items[q->id]);
    if(!strcmp(key,"moved")) return node_moved(locals.items[q->id]);
    if(!strcmp(key,"unfinished")) {
        Names *fields=pending_fields(locals.items[q->id]);
        return fields && fields->count;
    }
    if(!strcmp(key,"same_result")) return q->same_result;
    if(!strcmp(key,"writes")) return q->writes;
    if(!strcmp(key,"constant")) return contains(&q->type->constants,q->field);
    if(!strcmp(key,"missing")) return contains(q->pending,q->field);
    abort();
}
static int record_rule(RecordQuery q) {
    SeedMachine machine={.context=&q,.host=record_host};
    /* 空結構仍須進入一次，執行最後一段的完整性檢查。 */
    if(q.op==CONSTRUCT_RECORD && q.type->fields.count) {
        return (int)run_indexed_unit(voiles_record_rules_entry,machine,&q.index,&q.limit,q.type->fields.count,2048);
    }
    return (int)voiles_record_rules_entry(&machine);
}
#else
static int record_rule(RecordQuery q) {
    if(q.op==CONSTRUCT_RECORD) {
        for(size_t i=0;i<q.type->fields.count;i++) {
            Span f=q.type->fields.items[i];
            if(contains(q.supplied,f)) continue;
            if(q.type->defaults.items[i].n) field_default(q.type,q.id,i);
            else if(q.element) return 1;
            else append(q.pending,f);
        }
        return q.pending && q.pending->count && !q.mutable ? 2 : 0;
    }
    if(q.op==MOVE_RECORD) {
        Span owner=locals.items[q.id];
        if(!q.type || record_type(local_record_type(owner))!=q.type) return 3;
        if(declaration_in(&borrowed_nodes,owner)) return 4;
        if(node_moved(owner)) return 8;
        Names *fields=pending_fields(owner);
        return fields && fields->count ? 9 : 0;
    }
    if(q.op==CALL_METHOD) return !q.same_result || (q.writes && !q.mutable) ? 5 : 0;
    if(contains(&q.type->constants,q.field)) return 6;
    return q.pending && q.pending->count && !contains(q.pending,q.field) ? 7 : 0;
}
#endif
static void check_record(RecordQuery query) {
    switch(record_rule(query)) {
        case 0: return;
        case 1: error("清單元素需要完整初始化"); break;
        case 2: error("不可變結構需要完整初始化"); break;
        case 3: value_failure("移交的結構型別不符"); break;
        case 4: error("不可移交借用元素"); break;
        case 5: value_failure("方法回傳型別或可變性不符"); break;
        case 6: value_failure("不可寫入 const 欄位"); break;
        case 7: value_failure("請先初始化剩餘欄位"); break;
        case 8: value_failure("結構已移交"); break;
        case 9: value_failure("結構仍有未初始化欄位"); break;
        default: abort();
    }
}
