/* 每個區塊在離開時將紀錄截回入口長度，包含重新賦值的事件。 */
typedef struct { Span binding; int moved; } NodeChange;
static struct { NodeChange *items; size_t count, capacity; } node_changes;

/* 名稱取最近的可見宣告。型別、借用及移交依原宣告位置比對，避免槽位重用。 */
/* 5、6 已由全域及共享宣告載入使用。 */
enum LookupKind { BY_NAME=1, BY_DECLARATION, BY_CHANGE, BY_FIRST_NAME, BY_FIRST_DECLARATION=7 };
typedef int (*NameFilter)(size_t,void *);
typedef Span (*NameReader)(const void *,size_t);
#ifdef VOILES_LOCAL_RULES
#include "indexed_unit.h"
extern int64_t voiles_local_rules_entry(SeedMachine *);
typedef struct {
    const Names *table;
    Span target;
    size_t next, limit, count;
    enum LookupKind kind;
    NameFilter filter;
    void *filter_context;
    NameReader reader;
    const void *data;
    size_t index;
    int identity, reverse;
} BindingSearch;

static int64_t binding_fact(void *context,const char *op,const char *key) {
    BindingSearch *q=context;
    if(strcmp(op,"local_fact")) abort();
    /* voil 在每段開始時選擇方向與比對依據。每筆只跨一次宿主邊界。 */
    if(!strcmp(key,"next_match")) {
        if(q->next==q->limit) return 0;
        q->index=q->reverse ? q->count-1-q->next : q->next;
        ++q->next;
        Span candidate=q->reader ? q->reader(q->data,q->index)
            : q->table ? q->table->items[q->index] : node_changes.items[q->index].binding;
        int matched=q->identity ? candidate.p==q->target.p : same(candidate,q->target);
        return matched ? 2 : 1;
    }
    if(!strcmp(key,"lookup")) return q->kind;
    if(!strcmp(key,"moved") && q->kind==BY_CHANGE) return node_changes.items[q->index].moved;
    if(!strcmp(key,"first_allowed")) return !q->filter || q->filter(q->index,q->filter_context);
    if(!strcmp(key,"reverse")) q->reverse=1;
    else if(!strcmp(key,"identity")) q->identity=1;
    else abort();
    return 0;
}
static int64_t run_lookup(BindingSearch *q) {
    SeedMachine machine={.context=q,.host=binding_fact};
    return run_indexed_unit(voiles_local_rules_entry,machine,&q->next,&q->limit,q->count,8192);
}
static size_t lookup_binding(BindingSearch q) {
    int64_t result=run_lookup(&q);
    if(result==1) return q.index;
    if(result) abort();
    return SIZE_MAX;
}
#endif
static size_t binding_index(const Names *table,Span target,size_t limit,enum LookupKind kind) {
#ifdef VOILES_LOCAL_RULES
    if(!table || limit>table->count || kind==BY_CHANGE) abort();
    return lookup_binding((BindingSearch){.table=table,.target=target,.count=limit,.kind=kind});
#else
    while(limit) {
        --limit;
        Span candidate=kind==BY_CHANGE ? node_changes.items[limit].binding : table->items[limit];
        if(kind==BY_NAME ? same(candidate,target) : candidate.p==target.p) return limit;
    }
#endif
    return SIZE_MAX;
}
/* 工廠及匯入表沿用第一個相符名稱，而非區域宣告的最近名稱。 */
static size_t first_match_scan(size_t limit,Span target,NameReader reader,const void *data,NameFilter filter,void *context,int identity) {
#ifdef VOILES_LOCAL_RULES
    return lookup_binding((BindingSearch){.target=target,.count=limit,
        .kind=identity ? BY_FIRST_DECLARATION : BY_FIRST_NAME,
        .reader=reader,.data=data,.filter=filter,.filter_context=context});
#else
    for(size_t i=0;i<limit;i++) {
        Span candidate=reader(data,i);
        if((identity ? candidate.p==target.p : same(candidate,target)) && (!filter || filter(i,context))) return i;
    }
#endif
    return SIZE_MAX;
}
static size_t first_name_scan(size_t limit,Span target,NameReader reader,const void *data,NameFilter filter,void *context) {
    return first_match_scan(limit,target,reader,data,filter,context,0);
}
static size_t first_identity_scan(size_t limit,Span target,NameReader reader,const void *data) {
    return first_match_scan(limit,target,reader,data,NULL,NULL,1);
}
#ifdef VOILES_LOCAL_RULES
/* 固定拼字表共用 local_rules.voil 的由前向後查詢。保留稀疏槽位，
   回傳由 1 起算的位置，0 僅代表查無名稱。 */
static Span fixed_name_reader(const void *data,size_t i) {
    const char *spelling=((const char *const *)data)[i];
    return spelling ? (Span){spelling,strlen(spelling)} : (Span){0};
}
static size_t fixed_name_id(Span target,const char *const *table,size_t count) {
    if(!target.n) return 0;
    size_t i=first_name_scan(count,target,fixed_name_reader,table,NULL,NULL);
    return i==SIZE_MAX ? 0 : i+1;
}
#endif
static Span names_reader(const void *data,size_t i) {
    return ((const Names *)data)->items[i];
}
static size_t first_name_filtered(const Names *table,Span target,size_t limit,NameFilter filter,void *context) {
    if(limit>table->count) abort();
    return first_name_scan(limit,target,names_reader,table,filter,context);
}
static inline size_t first_name_index(const Names *table,Span target) {
    return first_name_filtered(table,target,table->count,NULL,NULL);
}
/* 只問名稱是否存在；仍採拼字而非來源身分，空表不啟動機器。 */
static inline int contains(const Names *names,Span n) {
    return first_name_index(names,n)!=SIZE_MAX;
}
static inline size_t first_name_prefix(const Names *table,Span target,size_t limit) {
    return first_name_filtered(table,target,limit,NULL,NULL);
}
static int imported_int_filter(size_t index,void *context) {
    (void)context;
    return contains(&shared_ints,imported_symbols.items[index]);
}
static size_t imported_int_index(Span n) {
    return first_name_filtered(&imported_aliases,n,imported_aliases.count,imported_int_filter,NULL);
}
static size_t visible_slot(Span n) {
    return binding_index(&locals,n,locals.count,BY_NAME);
}
static size_t declaration_index(const Names *table,Span n) {
    return binding_index(table,n,table->count,BY_DECLARATION);
}
static int declaration_in(const Names *table,Span n) {
    return declaration_index(table,n)!=SIZE_MAX;
}
static int local_in(const Names *table,Span n) {
    size_t id=visible_slot(n);
#ifdef VOILES_LOCAL_RULES
    return local_rule((LocalQuery){.kind=LOCAL_MEMBER,.index=id,.lookup=table});
#else
    return id!=SIZE_MAX && declaration_in(table,locals.items[id]);
#endif
}

static int node_moved_at(Span binding,size_t limit) {
    /* 已截回入口的分支仍須讀取先前保存的出口上限。 */
    if(limit>node_changes.capacity) abort();
#ifdef VOILES_LOCAL_RULES
    BindingSearch q={.kind=BY_CHANGE,.target=binding,.count=limit};
    int64_t state=run_lookup(&q);
    if(state<0 || state>2) abort();
    return state==2;
#else
    size_t i=binding_index(NULL,binding,limit,BY_CHANGE);
    return i!=SIZE_MAX && node_changes.items[i].moved;
#endif
}

static int node_moved(Span binding) {
    return node_moved_at(binding,node_changes.count);
}

static void record_node_state(Span binding,int moved) {
    if(node_changes.count==node_changes.capacity) {
        if(node_changes.capacity>SIZE_MAX/2/sizeof(NodeChange)) error("持有狀態表過大");
        size_t capacity=node_changes.capacity ? node_changes.capacity*2 : 32;
        NodeChange *items=realloc(node_changes.items,capacity*sizeof *items);
        if(!items) error("記憶體不足");
        node_changes.items=items;
        node_changes.capacity=capacity;
    }
    node_changes.items[node_changes.count++]=(NodeChange){binding,moved};
}

/* 保留分支、迴圈對字串及結構移交的既有限制，重新賦值不算新移交。 */
static size_t restricted_moves;
static void transfer_binding(Span binding) {
    record_node_state(binding,1);
    ++restricted_moves;
}
