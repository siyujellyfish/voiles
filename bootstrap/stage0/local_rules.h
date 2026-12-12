/* 只在初始化分析時查詢宣告身分。布林名稱獨立儲存，沒有 locals 槽位。 */
#ifdef VOILES_LOCAL_RULES
#include "seed_runtime.h"
extern int64_t voiles_local_rules_entry(SeedMachine *);
static int64_t local_fact(void *context,const char *op,const char *key) {
    LocalQuery *q=context;
    Span n=q->name;
    if(strcmp(op,"local_fact")) abort();
    if(!strcmp(key,"join")) return q->kind==JOIN_PATHS;
    if(!strcmp(key,"other_exits")) return q->other_exits;
    if(!strcmp(key,"current_exits")) return q->current_exits;
    if(!strcmp(key,"pending")) return q->kind==PENDING_READ;
    if(!strcmp(key,"write_bool")) return q->kind==WRITE_BOOL;
    if(!strcmp(key,"mutable_bool")) return contains(&bool_vars,n);
    if(!strcmp(key,"container_binding")) return q->kind==DECLARE_COLLECTION;
    if(!strcmp(key,"integer")) return q->kind==DECLARE_INT;
    if(!strcmp(key,"bool_name")) return bool_name(n);
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"visible")) return q->index!=SIZE_MAX;
    if(!strcmp(key,"pending_name")) return contains(&uninitialized,n);
    if(q->index==SIZE_MAX) abort();
    Span slot=locals.items[q->index];
    if(!strcmp(key,"pending_slot")) return declaration_in(&uninitialized,slot);
    if(!strcmp(key,"outer")) return nesting && q->index<scope_base[nesting-1].ints;
    if(!strcmp(key,"text")) return text_name(n);
    if(!strcmp(key,"decimal")) return decimal_name(n);
    if(!strcmp(key,"optional")) return optional_int_name(n);
    if(!strcmp(key,"collection")) return collection_kind(n)!=0;
    if(!strcmp(key,"record")) return local_record_type(slot).n!=0;
    if(!strcmp(key,"borrowed")) return declaration_in(&borrowed_nodes,slot);
    abort();
}
static int local_rule(LocalQuery q) {
    SeedMachine machine={.host=local_fact,.context=&q};
    return (int)voiles_local_rules_entry(&machine);
}
#else
static int local_rule(LocalQuery q) {
    if(q.kind==JOIN_PATHS) return !q.current_exits + 2*!q.other_exits;
    if(q.kind==PENDING_READ) return q.index==SIZE_MAX ? contains(&uninitialized,q.name)
        : declaration_in(&uninitialized,locals.items[q.index]);
    if(q.kind==WRITE_BOOL) return contains(&bool_vars,q.name);
    if(bool_name(q.name)) return 0;
    if(q.index==SIZE_MAX) return 1;
    if(q.kind==DECLARE_COLLECTION) return nesting && q.index<scope_base[nesting-1].ints && collection_kind(q.name);
    Span slot=locals.items[q.index];
    return q.kind==DECLARE_INT && !rust && nesting && q.index<scope_base[nesting-1].ints &&
        !text_name(q.name) && !decimal_name(q.name) && !optional_int_name(q.name) &&
        !collection_kind(q.name) && !local_record_type(slot).n && !declaration_in(&borrowed_nodes,slot);
}
#endif
