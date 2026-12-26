/* Integer collections use the same owned nodes as the public C backend. */
static Names borrowed_nodes, selections;
/* 1～4 保留既有整數及巢狀清單的種類；其餘是純量布林清單與字典。 */
enum { BOOL_LIST=5, BOOL_BOOL_DICT, INT_INT_DICT, INT_BOOL_DICT, BOOL_INT_DICT, STR_BOOL_DICT, OPTIONAL_INT_LIST, STR_OPTIONAL_INT_DICT, OPTIONAL_UNION_LIST, STR_OPTIONAL_UNION_DICT, OPTIONAL_STRING_LIST, STR_OPTIONAL_STRING_DICT, OPTIONAL_INT_STRING_LIST, STR_OPTIONAL_INT_STRING_DICT, OPTIONAL_BOOL_STRING_LIST, STR_OPTIONAL_BOOL_STRING_DICT, OPTIONAL_ALL_LIST, STR_OPTIONAL_ALL_DICT, OPTIONAL_BOOL_LIST, STR_OPTIONAL_BOOL_DICT, OPTIONAL_FLOAT_LIST, STR_OPTIONAL_FLOAT_DICT };

enum { RECORD_LIST_BASE=STR_OPTIONAL_FLOAT_DICT+1 };
static Names collection_bindings;
static int *collection_kinds;

/* key=0 表示清單。兩個解析入口共用種類編號，保留各自的錯誤位置。 */
#ifdef VOILES_CONTAINER_TYPES
#include "seed_machine.h"
extern int64_t voiles_container_types_entry(SeedMachine *);
enum { IS_DICT=1, TEXT_KEY, BOOL_KEY, BOOL_VALUE, ELEMENT_MASK, NESTED_LIST, PROBE_COLLECTION,
       SIGNATURE_KIND, VISIBLE_COLLECTION };
typedef struct {
    int query, kind, key, nested, optional, boolean;
    SeedRecord *record;
    Span type, owner;
    size_t slot;
} ContainerType;
static int builtin_collection(Span type);
static int declared_collection(Span declaration);
static int64_t container_host(void *context,const char *op,const char *key) {
    ContainerType *t=context;
    if(t->query==PROBE_COLLECTION) {
        if(!strcmp(op,"collection_take")) return take(key);
        if(!strcmp(op,"expect")) { expect(key); return 0; }
    }
    if(strcmp(op,"container_fact")) abort();
    if(!strcmp(key,"query")) return t->query;
    if(!strcmp(key,"kind")) return t->kind;
    if(!strcmp(key,"key")) return t->key;
    if(!strcmp(key,"nested")) return t->nested;
    if(!strcmp(key,"optional")) return t->optional;
    if(!strcmp(key,"boolean")) return t->boolean;
    if(t->query==SIGNATURE_KIND) {
        if(!strcmp(key,"builtin")) return builtin_collection(t->type);
        if(strcmp(key,"record")) abort();
        SeedRecord *record=record_type(t->type);
        return record ? RECORD_LIST_BASE+(int)(record-records) : 0;
    }
    if(t->query==VISIBLE_COLLECTION) {
        if(!strcmp(key,"visible")) return t->slot!=SIZE_MAX;
        if(!strcmp(key,"declared") && t->slot<locals.count) return declared_collection(locals.items[t->slot]);
        abort();
    }
    if(t->query!=PROBE_COLLECTION) abort();
    if(!strcmp(key,"qualified")) return is_qualifier(t->owner=peek_word());
    if(!strcmp(key,"name")) { (void)name(); return 0; }
    if(!strcmp(key,"private")) { Span n=peek_word(); return n.n && n.p[0]=='_'; }
    if(!strcmp(key,"imported")) return reading_imported_entry;
    if(!strcmp(key,"record")) {
        t->record=is_qualifier(t->owner) ? module_record(t->owner,peek_word()) : record_type(peek_word());
        return t->record ? RECORD_LIST_BASE+(int)(t->record-records) : 0;
    }
    if(!strcmp(key,"owns_text") && t->record) return t->record->owns_text;
    if(!strcmp(key,"candidates")) return scan_optional_candidates();
    abort();
}
static int container_query(ContainerType t) {
    SeedMachine machine={.context=&t,.host=container_host};
    return (int)voiles_container_types_entry(&machine);
}
static int container_type(int key,int nested,int optional,int boolean) {
    return container_query((ContainerType){.key=key,.nested=nested,.optional=optional,.boolean=boolean});
}
static int container_property(int kind,int query) {
    return container_query((ContainerType){.query=query,.kind=kind});
}
static int dict_kind(int kind) { return container_property(kind,IS_DICT); }
static int text_key_kind(int kind) { return container_property(kind,TEXT_KEY); }
static int bool_key_kind(int kind) { return container_property(kind,BOOL_KEY); }
static int bool_value_kind(int kind) { return container_property(kind,BOOL_VALUE); }
static int element_mask(int kind) { return container_property(kind,ELEMENT_MASK); }
static int nested_kind(int kind) { return container_property(kind,NESTED_LIST); }
#else
static int dict_kind(int kind) { return kind==2 || kind==4 || (kind>=BOOL_BOOL_DICT && kind<=STR_BOOL_DICT) || (kind>=OPTIONAL_INT_LIST && kind<RECORD_LIST_BASE && (kind-OPTIONAL_INT_LIST)%2==1); }
static int text_key_kind(int kind) { return kind==2 || kind==4 || kind==STR_BOOL_DICT || (kind>=OPTIONAL_INT_LIST && kind<RECORD_LIST_BASE && (kind-OPTIONAL_INT_LIST)%2==1); }
static int bool_key_kind(int kind) { return kind==BOOL_BOOL_DICT || kind==BOOL_INT_DICT; }
static int bool_value_kind(int kind) {
    return kind==BOOL_LIST || kind==BOOL_BOOL_DICT || kind==INT_BOOL_DICT || kind==STR_BOOL_DICT;
}
static const int element_masks[]={1,3,4,5,6,7,2,8};
_Static_assert(sizeof element_masks/sizeof *element_masks*2==RECORD_LIST_BASE-OPTIONAL_INT_LIST,"Optional kinds");
static int element_mask(int kind) {
    return kind>=OPTIONAL_INT_LIST && kind<RECORD_LIST_BASE ? element_masks[(kind-OPTIONAL_INT_LIST)/2] : 0;
}
static int optional_collection_kind(int mask,int dict) {
    for(size_t i=0;i<sizeof element_masks/sizeof *element_masks;i++)
        if(mask==element_masks[i]) return OPTIONAL_INT_LIST+(int)(2*i)+dict;
    return 0;
}
static int nested_kind(int kind) { return kind==3 || kind==4; }
static int container_type(int key,int nested,int optional,int boolean) {
    if(nested) return boolean || key>1 ? 0 : (key?4:3);
    if(optional) return key>1 ? 0 : optional_collection_kind(optional,key!=0);
    if(!key) return boolean?BOOL_LIST:1;
    if(key==1) return boolean?STR_BOOL_DICT:2;
    if(key==2) return boolean?INT_BOOL_DICT:INT_INT_DICT;
    return boolean?BOOL_BOOL_DICT:BOOL_INT_DICT;
}
#endif
static int uses_nodes, collection_result, optional_result;
static Names optional_integer_values, optional_boolean_values;
/* 候選位元依序為 int、bool、str、float。0 表示探測失敗或沒有直接回傳證明。 */
#ifdef VOILES_OPTIONAL_RULES
#include "seed_machine.h"
extern int64_t voiles_optional_rules_entry(SeedMachine *);
enum { OPTIONAL_CANDIDATES=1, OPTIONAL_SIGNATURE, OPTIONAL_REGISTER, OPTIONAL_LOOKUP };
typedef struct { int scan, test, alternative, mask; Span declaration; } OptionalQuery;
static Names *optional_table(const char *key) {
    if(!strcmp(key,"declared")) return &optional_ints;
    if(!strcmp(key,"int")) return &optional_integer_values;
    if(!strcmp(key,"bool")) return &optional_boolean_values;
    if(!strcmp(key,"str")) return &optional_strings;
    if(!strcmp(key,"float")) return &optional_decimals;
    abort();
}
static int64_t optional_host(void *context,const char *op,const char *key) {
    OptionalQuery *q=context;
    if(!strcmp(op,"optional_take") && q->scan==OPTIONAL_CANDIDATES)
        return take(key);
    if(!strcmp(op,"optional_bind") && q->scan==OPTIONAL_REGISTER) {
        append(optional_table(key),q->declaration);
        return 0;
    }
    if(strcmp(op,"optional_fact")) abort();
    if(!strcmp(key,"scan")) return q->scan;
    if(!strcmp(key,"test")) return q->test;
    if(!strcmp(key,"alternative")) return q->alternative;
    if(!strcmp(key,"mask")) return q->mask;
    if(q->scan==OPTIONAL_LOOKUP) {
        if(!strcmp(key,"visible")) return q->declaration.p!=NULL;
        return declaration_in(optional_table(key),q->declaration);
    }
    abort();
}
static int optional_rule(OptionalQuery q) {
    SeedMachine machine={.host=optional_host,.context=&q};
    return (int)voiles_optional_rules_entry(&machine);
}
static int optional_mask_at(size_t id) {
    Span declaration=id==SIZE_MAX ? (Span){0} : locals.items[id];
    return optional_rule((OptionalQuery){.scan=OPTIONAL_LOOKUP,.declaration=declaration});
}
static void register_optional(Span n,int mask) {
    if(optional_rule((OptionalQuery){.scan=OPTIONAL_REGISTER,.mask=mask,.declaration=n})) abort();
}
#else
static int optional_mask_at(size_t id) {
    if(id==SIZE_MAX) return 0;
    Span d=locals.items[id];
    if(!declaration_in(&optional_ints,d)) return 0;
    return declaration_in(&optional_integer_values,d) | (declaration_in(&optional_boolean_values,d)<<1) |
           (declaration_in(&optional_strings,d)<<2) | (declaration_in(&optional_decimals,d)<<3);
}
static void register_optional(Span n,int mask) {
    append(&optional_ints,n);
    if(mask&1) append(&optional_integer_values,n);
    if(mask&2) append(&optional_boolean_values,n);
    if(mask&4) append(&optional_strings,n);
    if(mask&8) append(&optional_decimals,n);
}
#endif
static int optional_mask(Span n) {
    return optional_mask_at(visible_slot(n));
}
static int return_candidate(int test,int alternative,int mask) {
#ifdef VOILES_OPTIONAL_RULES
    return optional_rule((OptionalQuery){.test=test,.alternative=alternative,.mask=mask});
#else
    if(!alternative && test==2) return 1;
    if(!alternative && test==4) return 4;
    if(test!=(alternative ? 0 : 1)) return 0;
    return mask==1 || mask==4 || mask==8 ? mask : 0;
#endif
}

static int scan_optional_candidates(void) {
    const char *saved=cursor;
#ifdef VOILES_OPTIONAL_RULES
    int mask=optional_rule((OptionalQuery){.scan=OPTIONAL_CANDIDATES});
    if(mask) return mask;
#else
    int mask=0;
    if(take("[")) {
        do {
            int bit=take("int")?1:take("bool")?2:take("str")?4:take("float")?8:0;
            if(!bit || (mask&bit)) goto fail;
            mask|=bit;
        } while(take(","));
        if(take("]") && mask>=1 && mask<=8) return mask;
    }
fail:
#endif
    cursor=saved;
    return 0;
}
static const char *const collection_types[]={
    "", "list[int]", "dict{str,int}", "list[list[int]]", "dict{str,list[int]}",
    "list[bool]", "dict{bool,bool}", "dict{int,int}", "dict{int,bool}",
    "dict{bool,int}", "dict{str,bool}", "list[Optional[int]]", "dict{str,Optional[int]}", "list[Optional[int,bool]]", "dict{str,Optional[int,bool]}",
    "list[Optional[str]]", "dict{str,Optional[str]}", "list[Optional[int,str]]", "dict{str,Optional[int,str]}", "list[Optional[bool,str]]", "dict{str,Optional[bool,str]}", "list[Optional[int,bool,str]]", "dict{str,Optional[int,bool,str]}",
    "list[Optional[bool]]", "dict{str,Optional[bool]}", "list[Optional[float]]", "dict{str,Optional[float]}"
};
_Static_assert(sizeof collection_types/sizeof *collection_types==RECORD_LIST_BASE,"collection types");
static int builtin_collection(Span type) {
#ifdef VOILES_LOCAL_RULES
    return (int)fixed_name_id(type,collection_types+1,RECORD_LIST_BASE-1);
#else
    for(int k=1;k<RECORD_LIST_BASE;k++) if(is(type,collection_types[k])) return k;
    return 0;
#endif
}


static int collection_type_kind(Span type) {
#ifdef VOILES_CONTAINER_TYPES
    return container_query((ContainerType){.query=SIGNATURE_KIND,.type=type});
#else
    SeedRecord *record=record_type(type);
    if(record) return RECORD_LIST_BASE+(int)(record-records);
    return builtin_collection(type);
#endif
}

/* 前置簽章掃描不能吞掉掃描器專用 list[Record] ABI。 */
static int scan_collection_type(void) {
    const char *saved=cursor;
#ifdef VOILES_CONTAINER_TYPES
    int kind=container_query((ContainerType){.query=PROBE_COLLECTION});
    if(kind==-1) error("私有結構");
    if(kind==-2) error("結構清單目前限純值欄位");
    if(kind<0) abort();
    if(!kind) cursor=saved;
    return kind;
#else
    int dict=take("dict"), key=0, nested=0, optional=0, boolean=0;
    if(dict) {
        if(!take("{")) goto fail;
        if(take("str")) key=1;
        else if(take("int")) key=2;
        else if(take("bool")) key=3;
        else goto fail;
        if(!take(",")) goto fail;
    } else if(!take("list") || !take("[")) goto fail;
    if(!dict) {
        Span n=peek_word();
        Span owner=n;
        if(is_qualifier(owner)) {
            (void)name(); expect("."); n=peek_word();
            if(n.n && n.p[0]=='_') error("私有結構");
        } else if(reading_imported_entry && record_type(n)) goto fail;
        SeedRecord *r=is_qualifier(owner) ? module_record(owner,n) : record_type(n);
        if(r) {
            (void)name(); expect("]");
            if(r->owns_text) error("結構清單目前限純值欄位");
            return RECORD_LIST_BASE+(int)(r-records);
        }
    }
    nested=take("list");
    if(nested && !take("[")) goto fail;
    optional=take("Optional");
    if(optional) {
        if(nested || (dict && key!=1)) goto fail;
        optional=scan_optional_candidates();
        if(!optional) goto fail;
    } else {
        boolean=take("bool");
        if(!boolean && !take("int")) goto fail;
    }
    int kind=container_type(key,nested,optional,boolean);
    if(!kind || (nested && !take("]"))) goto fail;
    if(!take(dict?"}":"]")) goto fail;
    return kind;
fail:
    cursor=saved;
    return 0;
#endif
}
static void register_collection(Span n,int kind) {
    if(kind<=0 || (kind>=RECORD_LIST_BASE && (size_t)(kind-RECORD_LIST_BASE)>=record_count)) abort();
    size_t capacity=collection_bindings.capacity;
    append(&collection_bindings,n);
    if(collection_bindings.capacity!=capacity) {
        int *next=realloc(collection_kinds,collection_bindings.capacity*sizeof *next);
        if(!next) error("記憶體不足");
        collection_kinds=next;
    }
    collection_kinds[collection_bindings.count-1]=kind;
    uses_nodes=uses_text=1;
}
static int at_collection_call(void);
static void collection_call(int kind);

static int declared_collection(Span d) {
    size_t i=declaration_index(&collection_bindings,d);
    return i==SIZE_MAX ? 0 : collection_kinds[i];
}
static int collection_kind(Span n) {
    size_t id=visible_slot(n);
#ifdef VOILES_CONTAINER_TYPES
    return container_query((ContainerType){.query=VISIBLE_COLLECTION,.slot=id});
#else
    return id==SIZE_MAX ? 0 : declared_collection(locals.items[id]);
#endif
}

static size_t collection_move_floor;
/* 數值與 collection_access.voil 的 access 約定相同。 */
enum CollectionMode {
    READ_COLLECTION, WRITE_COLLECTION, MOVE_COLLECTION, COPY_OPTIONAL, MOVE_DECLARATION,
    MOVE_ARGUMENT, MOVE_RETURN, RESTORE_OPTIONAL, JOIN_COLLECTION, READ_OPTIONAL,
    CALL_OPTIONAL, COLLECTION_ARGUMENT, COLLECTION_DIAGNOSTIC, CALL_COLLECTION, OPTIONAL_DIAGNOSTIC
};
#ifdef VOILES_BORROWS
extern int64_t voiles_collection_entry(SeedMachine *);
/* 查找後只保留該槽位，候選、借用和移交不可分別再次按拼字查找。 */
typedef struct { size_t slot; int access, target; } CollectionAccess;

static int64_t collection_fact(void *context,const char *op,const char *fact) {
    CollectionAccess *query=context;
    if(query->access==MOVE_COLLECTION || query->access==COLLECTION_ARGUMENT) {
        if(!strcmp(op,"at")) return at(fact);
        if(!strcmp(op,"expect")) { expect(fact); return 0; }
    }
    if(!strcmp(op,"collection_state")) {
        if(strcmp(fact,"moved") && strcmp(fact,"owned")) abort();
        record_node_state(locals.items[query->slot],!strcmp(fact,"moved"));
        return 0;
    }
    if(strcmp(op,"collection_fact")) abort();
    if(!strcmp(fact,"actual")) return optional_mask_at(query->slot);
    if(!strcmp(fact,"target") || !strcmp(fact,"all_changed")) return query->target;
    if(!strcmp(fact,"nested")) return nesting>1;
    if(!strcmp(fact,"outside_block") && nesting>1) return query->slot<scope_base[nesting-1].ints;
    if(!strcmp(fact,"kind")) return declared_collection(locals.items[query->slot]);
    if(!strcmp(fact,"access")) return query->access;
    if(!strcmp(fact,"outside_move_scope")) return query->slot<collection_move_floor;
    Span binding=locals.items[query->slot];
    if(!strcmp(fact,"moved")) return node_moved(binding);
    if(!strcmp(fact,"selected")) return declaration_in(&selections,binding);
    if(!strcmp(fact,"borrowed")) return declaration_in(&borrowed_nodes,binding);
    if(!strcmp(fact,"writable")) return writable_slot(query->slot);
    abort();
}
#endif

static int readable_optional(Span n,int candidate) {
    size_t slot=local_index(n);
#ifdef VOILES_BORROWS
    CollectionAccess query={slot,READ_OPTIONAL,candidate};
    SeedMachine machine={.context=&query,.host=collection_fact};
    return voiles_collection_entry(&machine)==0;
#else
    return !node_moved(locals.items[slot]) && (!candidate || (optional_mask_at(slot)&candidate));
#endif
}

/* 診斷不依賴區域槽位。找不到名稱時也可查詢返回語句。 */
typedef struct { int failure, use, declaration; } CollectionError;
#ifdef VOILES_BORROWS
static int64_t collection_error_fact(void *context,const char *op,const char *fact) {
    const CollectionError *q=context;
    if(strcmp(op,"collection_fact")) abort();
    if(!strcmp(fact,"access")) return COLLECTION_DIAGNOSTIC;
    if(!strcmp(fact,"failure")) return q->failure;
    if(!strcmp(fact,"use")) return q->use;
    if(!strcmp(fact,"declaration")) return q->declaration;
    if(!strcmp(fact,"program")) return program_diagnostics;
    if(!strcmp(fact,"single")) return single_source_io;
    if(!strcmp(fact,"return")) return return_site!=NULL;
    if(!strcmp(fact,"same")) return return_site==last_emitted_site;
    abort();
}
#endif
static int collection_error_site(CollectionError q) {
#ifdef VOILES_BORROWS
    SeedMachine machine={.context=&q,.host=collection_error_fact};
    return (int)voiles_collection_entry(&machine);
#else
    if(!program_diagnostics || single_source_io) return 0;
    if(q.use==OPTIONAL_DIAGNOSTIC) return q.declaration ? 3 : 0;
    if(q.failure==1 || (q.failure==5 && q.use==COLLECTION_ARGUMENT))
        return return_site && last_emitted_site==return_site;
    if(q.use==WRITE_COLLECTION && (q.failure==2 || q.failure==3)) return 2;
    return q.declaration && (q.failure==2 || q.failure==4) ? 3 : 0;
#endif
}
static void collection_diagnostic(int result,int use,const char *receiver,const char *declaration) {
    switch(collection_error_site((CollectionError){result,use,declaration!=NULL})) {
        case 0: return;
        case 1: cursor=return_site; error("靜態錯誤: 回傳型別不符"); break;
        case 2:
            if(return_site && last_emitted_site==return_site) {
                cursor=return_site; error("靜態錯誤: 回傳型別不符");
            }
            cursor=receiver; error("靜態錯誤: 容器操作的權限或參數型別不符"); break;
        case 3: cursor=declaration; error("靜態錯誤: 容器需要具型別常值或有效的整筆移動來源"); break;
        default: abort();
    }
}
static void reject_collection_return(void) {
    collection_diagnostic(1,READ_COLLECTION,NULL,NULL);
}

static int collection_access_result(size_t id,int mode,int target) {
#ifdef VOILES_BORROWS
    CollectionAccess query={id,mode,target};
    SeedMachine machine={.context=&query,.host=collection_fact};
    return (int)voiles_collection_entry(&machine);
#else
    Span d=locals.items[id];
    int kind=declared_collection(d);
    if(!kind || node_moved(d)) return 1;
    if(mode==READ_COLLECTION) return 0;
    if(declaration_in(&selections,d) || declaration_in(&borrowed_nodes,d)) return 2;
    if(mode==WRITE_COLLECTION) return writable_slot(id) ? 0 : 3;
    if(id<collection_move_floor) return 4;
    if(kind!=target || (mode==COLLECTION_ARGUMENT && !at("."))) return 5;
    expect("."); expect("move"); expect("("); expect(")");
    record_node_state(d,1);
    return 0;
#endif
}
static size_t checked_collection_slot(Span n,int mode,int target,const char *declaration) {
    size_t id=local_index(n);
    int result=collection_access_result(id,mode,target);
    if(!result) return id;
    collection_diagnostic(result,mode,n.p,declaration);
    switch(result) {
        case 1: error("容器不存在或已移交"); break;
        case 2: error("容器仍有元素借用"); break;
        case 3: error("容器不可變"); break;
        case 4: error("容器移交後仍有可達路徑"); break;
        case 5: error(mode==COLLECTION_ARGUMENT ? "容器實參型別不符" : "容器元素型別不符"); break;
        default: abort();
    }
    return id;
}
static size_t collection_slot(Span n,int write) {
    return checked_collection_slot(n,write ? WRITE_COLLECTION : READ_COLLECTION,0,NULL);
}
static void node_move_at(Span n,int kind,const char *declaration) {
    size_t id=checked_collection_slot(n,MOVE_COLLECTION,kind,declaration);
    fprintf(out,"move_node(&local_%zu)",id);
}

static void node_move(Span n,int kind) { node_move_at(n,kind,NULL); }

/* 初值先求值，再建立或提交節點；none 使用獨立標籤。 */
static int at_optional_call(void);
static void optional_call(int mask);
enum OptionalUse { OPTIONAL_ITEM, OPTIONAL_DECLARATION, OPTIONAL_ARGUMENT, OPTIONAL_RETURN };
enum InitializerKind { INIT_INVALID, INIT_MISSING, INIT_CALL, INIT_LOCAL,
                       INIT_TEXT, INIT_DECIMAL, INIT_BOOL, INIT_INT };
#ifdef VOILES_INITIALIZERS
#include "seed_machine.h"
extern int64_t voiles_initializers_entry(SeedMachine *);
static int64_t initializer_host(void *context,const char *op,const char *key) {
    if(!strcmp(op,"optional_take")) return take(key);
    if(strcmp(op,"initializer_fact")) abort();
    if(!strcmp(key,"call")) return at_optional_call();
    if(!strcmp(key,"local")) return optional_int_name(peek_word());
    if(!strcmp(key,"mask")) return *(int *)context;
    if(!strcmp(key,"literal")) return at("\"");
    if(!strcmp(key,"decimal")) return decimal_operand();
    if(!strcmp(key,"boolean")) return at("true") || at("false") || bool_name(peek_word());
    abort();
}
static int initializer_kind(int mask) {
    SeedMachine machine={.context=&mask,.host=initializer_host};
    return (int)voiles_initializers_entry(&machine);
}
#else
static int initializer_kind(int mask) {
    if(take("none")) return INIT_MISSING;
    if(at_optional_call()) return INIT_CALL;
    if(optional_int_name(peek_word())) return INIT_LOCAL;
    if((mask&4) && at("\"")) return INIT_TEXT;
    if((mask&8) && decimal_operand()) return INIT_DECIMAL;
    if((mask&2) && (at("true") || at("false") || bool_name(peek_word()))) return INIT_BOOL;
    return (mask&1)?INIT_INT:INIT_INVALID;
}
#endif

static void candidate_diagnostic(int result,const char *declaration) {
    if(result) collection_diagnostic(result,OPTIONAL_DIAGNOSTIC,NULL,declaration);
    if(result==1) error("Optional 已移交");
    if(result==4) error("不可跨作用域移交 Optional");
    if(result) error("Optional 候選型別或所有權不符");
}
#ifdef VOILES_BORROWS
static void candidate_access(size_t slot,int access,int mask,const char *declaration) {
    CollectionAccess query={slot,access,mask};
    SeedMachine machine={.context=&query,.host=collection_fact};
    int result=(int)voiles_collection_entry(&machine);
    candidate_diagnostic(result,declaration);
}
#endif
#ifdef VOILES_OPTIONAL_OUTPUT
static void restore_optional(size_t slot);
#include "optional_output.h"
#else
static void optional_value_at(int mask,enum OptionalUse use,const char *declaration) {
    int kind=initializer_kind(mask);
    if(kind==INIT_MISSING) fputs("AUTO_NODE candidate=node(MISSING,0,SEED_SITE);\n",out);
    else if(kind==INIT_CALL) {
        fputs("AUTO_NODE candidate=",out); optional_call(mask); fputs(";\n",out);
    } else if(kind==INIT_LOCAL) {
        Span n=name();
        size_t slot=local_index(n);
        int moving=at(".");
        if(moving) { expect("."); expect("move"); expect("("); expect(")"); }
        if(moving && use==OPTIONAL_ITEM) error("此處不可移交 Optional");
#ifdef VOILES_BORROWS
        int access=COPY_OPTIONAL;
        if(moving) {
            switch(use) {
                case OPTIONAL_DECLARATION: access=MOVE_DECLARATION; break;
                case OPTIONAL_ARGUMENT: access=MOVE_ARGUMENT; break;
                case OPTIONAL_RETURN: access=MOVE_RETURN; break;
                case OPTIONAL_ITEM: abort();
            }
        }
        candidate_access(slot,access,mask,declaration);
#else
        int source=optional_mask_at(slot);
        int result=0;
        if(node_moved(locals.items[slot])) result=1;
        else if(!moving && ((source&~mask) || (source&4))) result=5;
        else if(moving && (source!=mask || declaration_in(&borrowed_nodes,locals.items[slot]))) result=5;
        else if(moving && ((use==OPTIONAL_DECLARATION && slot<collection_move_floor) ||
                (use==OPTIONAL_ARGUMENT && nesting>1 && slot<scope_base[nesting-1].ints))) result=4;
        candidate_diagnostic(result,declaration);
#endif
        if(moving) {
#ifndef VOILES_BORROWS
            record_node_state(locals.items[slot],1);
#endif
            fprintf(out,"AUTO_NODE candidate=move_node(&local_%zu);\n",slot);
            return;
        }
        fprintf(out,"AUTO_NODE candidate=keep(local_%zu);\n",slot);
    } else if(kind==INIT_TEXT) {
        fputs("AUTO_NODE candidate=text_node(",out); text_literal(0); fputs(",SEED_SITE);\n",out);
    } else if(kind==INIT_DECIMAL) {
        fputs("AUTO_NODE candidate=node(DECIMAL,",out); decimal_expression(); fputs(",SEED_SITE);\n",out);
    } else if(kind==INIT_BOOL) {
        fputs("int64_t value=",out); emit_bool_value(); fputs(";\n",out);
        fputs("AUTO_NODE candidate=node(BOOLEAN,value,SEED_SITE);\n",out);
    } else {
        if(kind!=INIT_INT) error("Optional 候選型別不符");
        native_sum(0);
        fputs("AUTO_NODE candidate=node(INTEGER,operand_0,SEED_SITE);\n",out);
    }
}

#endif
static void optional_value(int mask,enum OptionalUse use) { optional_value_at(mask,use,NULL); }
static void restore_optional(size_t slot) {
#ifdef VOILES_BORROWS
    CollectionAccess query={slot,RESTORE_OPTIONAL,0};
    SeedMachine machine={.context=&query,.host=collection_fact};
    if(voiles_collection_entry(&machine)!=0) error("Optional 無法重新初始化");
#else
    if(node_moved(locals.items[slot])) record_node_state(locals.items[slot],0);
#endif
}

#ifndef VOILES_OPTIONAL_OUTPUT
static void optional_node(int mask) { optional_value(mask,OPTIONAL_ITEM); }

#endif
static int at_optional_binding(void) {
    return !rust && !host_imported && declaration_probe()==DECL_OPTIONAL;
}

static void optional_binding(void) {
    space();
    const char *declaration=cursor;
#ifdef VOILES_LOCAL_HEADERS
    LocalHeader h={.kind=DECL_OPTIONAL};
    int mutable=local_header(&h)==2;
    Span n=h.n;
    int mask=h.mask;
#else
    int mutable=take("var");
    if(!mutable) expect("const");
    Span n=name();
    if(!local_allowed(DECLARE_UNIQUE,n)) error("重複 Optional 名稱");
    expect(":"); expect("Optional"); int mask=scan_optional_candidates();
    if(!mask) error("未支援 Optional 候選集合");
    expect("=");
#endif
#ifdef VOILES_OPTIONAL_OUTPUT
    run_candidate((CandidateFrame){.binding=1,.mutable=mutable,.target=locals.count,.name=n,
                                   .use=OPTIONAL_DECLARATION,.mask=mask,.declaration=declaration});
#else
    uses_nodes=uses_text=1;
    size_t id=locals.count;
    fprintf(out,"AUTO_NODE local_%zu=NULL; {\n",id);
    if(program_diagnostics && !single_source_io && !(mask&2) && (at("true") || at("false"))) {
        cursor=declaration;
        error("靜態錯誤: 容器需要具型別常值或有效的整筆移動來源");
    }
    optional_value_at(mask,OPTIONAL_DECLARATION,declaration);
    fprintf(out,"put_node(&local_%zu,move_node(&candidate)); }\n",id);
    append(&locals,n); register_optional(n,mask);
    if(mutable) append(&mutable_slots,n);
#endif
}

typedef struct { size_t id; int kind, literal, lookup, resume; } ItemFrame;

/* 兩代共用公開常值的診斷。查詢、方法引數及私有入口沿用原解析器。 */
static int public_literal(void) {
    return public_cli && program_diagnostics && !single_source_io && !host_imported;
}
static void literal_separator(const char *symbol) {
    if(public_literal() && !at(symbol)) {
        space();
        if(!strcmp(symbol,":")) error("語法錯誤: dict 鍵和值之間需要冒號");
        if(!strcmp(symbol,"[")) error("語法錯誤: list 常值需要左方括號");
        if(!strcmp(symbol,"]")) error("語法錯誤: list 元素之間需要逗號");
        if(!strcmp(symbol,"}")) error("語法錯誤: dict 項目之間需要逗號");
    }
    expect(symbol);
}
static void literal_integer(void) {
    if(!public_literal()) return;
    space();
    if(at("]")) error("語法錯誤: 逗號之後需要元素");
    if(at("true") || at("false") || at("\"")) error("靜態錯誤: 容器常值與宣告型別不符");
}

#ifdef VOILES_COLLECTION_ITEMS
#include "seed_machine.h"
extern int64_t voiles_collection_items_entry(SeedMachine *);
static int64_t item_host(void *context,const char *op,const char *key) {
    ItemFrame *f=context;
    if(!strcmp(op,"expect")) { if(f->literal) literal_separator(key); else expect(key); return 0; }
    if(!strcmp(op,"collection_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"item_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"item_step")) abort();
    if(!strcmp(key,"resume")) return f->resume;
    if(!strcmp(key,"public")) return program_diagnostics && !single_source_io;
    if(!strcmp(key,"digit")) return digit(*cursor);
    if(!strcmp(key,"decimal")) return decimal_operand();
    if(!strcmp(key,"lookup")) return f->lookup;
    if(!strcmp(key,"dict")) return dict_kind(f->kind);
    if(!strcmp(key,"literal")) return f->literal;
    if(!strcmp(key,"nested")) return nested_kind(f->kind);
    if(!strcmp(key,"optional")) return element_mask(f->kind);
    if(!strcmp(key,"bool_value")) return bool_value_kind(f->kind);
    if(!strcmp(key,"text_key")) return text_key_kind(f->kind);
    if(!strcmp(key,"bool_key")) return bool_key_kind(f->kind);
    if(!strcmp(key,"quoted")) return at("\"");
    if(!strcmp(key,"space")) space();
    else if(!strcmp(key,"slot")) fprintf(out,"%zu",f->id);
    else if(!strcmp(key,"literal_key")) text_literal(0);
    else if(!strcmp(key,"local_key")) fprintf(out,"%zu",text_id(name()));
    else if(!strcmp(key,"boolean")) boolean_expression();
    else if(!strcmp(key,"integer")) {
        if(f->literal) literal_integer();
        native_sum(0);
    }
    else if(!strcmp(key,"candidate"))
        optional_value_at(element_mask(f->kind),OPTIONAL_ITEM,f->literal ? last_emitted_site : NULL);
    else abort();
    return 0;
}
static void parse_item(ItemFrame *f) {
    SeedMachine machine={.context=f,.host=item_host};
    int64_t result=run_source_unit(voiles_collection_items_entry,machine,f->lookup ? NULL : &f->resume,1);
    if(result==-1) error("靜態錯誤: 容器常值與宣告型別不符");
    if(result) abort();
}
#else
static int item_step(ItemFrame *f,const char *key) {
    int kind=f->kind;
    size_t id=f->id;
    if(!strcmp(key,"literal_key") || !strcmp(key,"local_key")) {
        fputs("AUTO_TEXT key=",out);
        if(!strcmp(key,"literal_key")) text_literal(0);
        else fprintf(out,"retain(local_%zu)",text_id(name()));
        fputs(";\n",out);
    } else if(!strcmp(key,"boolean_key") || !strcmp(key,"integer_key")) {
        fputs("int64_t key; {\n",out);
        if(!strcmp(key,"boolean_key")) {
            boolean_expression();
            fputs("key=done || part; }\n",out);
        } else {
            native_sum(0);
            fputs("key=operand_0; }\n",out);
        }
    } else if(!strcmp(key,"child")) {
        fputs("AUTO_NODE child=node(LIST,0,SEED_SITE);\n",out);
    } else if(!strcmp(key,"number")) {
        fputs("{\n",out);
        if(f->literal) literal_integer();
        native_sum(0);
        fputs("add_item(child,NULL,node(INTEGER,operand_0,SEED_SITE),SEED_SITE); }\n",out);
    } else if(!strcmp(key,"save_child")) {
        if(dict_kind(kind)) fprintf(out,"set_key(local_%zu,0,take(&key),move_node(&child),SEED_SITE); }\n",id);
        else fprintf(out,"add_item(local_%zu,NULL,move_node(&child),SEED_SITE); }\n",id);
    } else if(!strcmp(key,"candidate")) {
        int literal=f->literal;
        int mask=element_mask(kind);
        if(literal && program_diagnostics && !single_source_io) {
            space();
            int bit=at("true") || at("false") ? 2 : at("\"") ? 4 :
                    digit(*cursor) ? (decimal_operand()?8:1) : 0;
            if(bit && !(mask&bit)) error("靜態錯誤: 容器常值與宣告型別不符");
        }
        optional_value_at(mask,OPTIONAL_ITEM,literal ? last_emitted_site : NULL);
        if(dict_kind(kind)) fprintf(out,"set_key(local_%zu,0,take(&key),move_node(&candidate),SEED_SITE); }\n",id);
        else fprintf(out,"add_item(local_%zu,NULL,move_node(&candidate),SEED_SITE); }\n",id);
    } else if(!strcmp(key,"integer") || !strcmp(key,"boolean")) {
        int boolean=!strcmp(key,"boolean");
        if(f->literal && !boolean) literal_integer();
        if(boolean) boolean_expression(); else native_sum(0);
        const char *tag=boolean?"BOOLEAN":"INTEGER", *value=boolean?"done || part":"operand_0";
        if(dict_kind(kind))
            fprintf(out,"set_key(local_%zu,%s,%s,node(%s,%s,SEED_SITE),SEED_SITE); }\n",id,
                    text_key_kind(kind)?"0":"key",text_key_kind(kind)?"take(&key)":"NULL",tag,value);
        else fprintf(out,"add_item(local_%zu,NULL,node(%s,%s,SEED_SITE),SEED_SITE); }\n",id,tag,value);
    } else abort();
    return 0;
}

static void parse_item(ItemFrame *f) {
    int k=f->kind;
    if(dict_kind(k)) {
        if(text_key_kind(k)) item_step(f,at("\"")?"literal_key":"local_key");
        else item_step(f,bool_key_kind(k)?"boolean_key":"integer_key");
        if(f->lookup) return;
        if(f->literal) literal_separator(":"); else expect(",");
    }
    if(nested_kind(k)) {
        if(f->literal) literal_separator("["); else expect("[");
        item_step(f,"child");
        if(!take("]")) {
            do { item_step(f,"number"); } while(take(","));
            if(f->literal) literal_separator("]"); else expect("]");
        }
        item_step(f,"save_child");
    } else item_step(f,element_mask(k)?"candidate":bool_value_kind(k)?"boolean":"integer");
}
#endif

static void collection_key(int kind) {
    ItemFrame f={.kind=kind,.lookup=1};
    parse_item(&f);
}

/* 只有常值建構需要偵測重複鍵。每份字典各自保存來源，跨段後沿用同一張表。
   名稱和計算式不是常值，留給原有的求值器。 */
typedef struct { Span spelling; uint64_t number; } LiteralKey;
typedef struct { LiteralKey *slots; size_t count, capacity; } LiteralKeys;

typedef struct {
    size_t next, limit, capacity, index;
    LiteralKey key, *slots, *old;
    uint64_t hash;
} KeyScan;
static size_t literal_key_slot(LiteralKey *,size_t,LiteralKey);

static void relocate_key(KeyScan *q) {
    LiteralKey old=q->old[q->next++];
    if(old.spelling.p) q->slots[literal_key_slot(q->slots,q->capacity,old)]=old;
}
static void hash_key_byte(KeyScan *q) {
    q->hash=(q->hash^(unsigned char)q->key.spelling.p[q->next++])*UINT64_C(1099511628211);
}
static int same_literal_key(KeyScan *q) {
    LiteralKey old=q->slots[q->index];
    return old.number==q->key.number && (*q->key.spelling.p!='"' || same(old.spelling,q->key.spelling));
}
static void advance_slot(KeyScan *q) {
    ++q->next;
    q->index=(q->index+1)&(q->capacity-1);
}
#ifdef VOILES_DIAGNOSTIC
#include "indexed_unit.h"
static int64_t key_host(void *context,const char *op,const char *key) {
    KeyScan *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 23;
    if(!strcmp(key,"resizing")) return q->old!=NULL;
    if(!strcmp(key,"hashing")) return q->slots==NULL;
    if(!strcmp(key,"key_more")) return q->next<q->limit;
    if(q->next>=q->limit) abort();
    if(!strcmp(key,"relocate_key") && q->old) relocate_key(q);
    else if(!strcmp(key,"hash_byte") && !q->slots) hash_key_byte(q);
    else if(!q->slots || q->old || q->index>=q->capacity) abort();
    else if(!strcmp(key,"empty_slot")) return !q->slots[q->index].spelling.p;
    else if(!strcmp(key,"same_key")) return same_literal_key(q);
    else if(!strcmp(key,"advance_slot")) advance_slot(q);
    else abort();
    return 0;
}
#endif
static int scan_keys(KeyScan *q,size_t end) {
#ifdef VOILES_DIAGNOSTIC
    SeedMachine machine={.context=q,.host=key_host};
    return (int)run_indexed_unit(voiles_diagnostic_entry,machine,&q->next,&q->limit,end,2048);
#else
    while(q->next<end) {
        if(q->old) relocate_key(q);
        else if(!q->slots) hash_key_byte(q);
        else if(!q->slots[q->index].spelling.p || same_literal_key(q)) return 1;
        else advance_slot(q);
    }
    return 0;
#endif
}
static size_t literal_key_slot(LiteralKey *slots,size_t capacity,LiteralKey key) {
    size_t start=(size_t)(key.number^(key.number>>32))&(capacity-1);
    KeyScan probe={.key=key,.slots=slots,.capacity=capacity,.index=start};
    if(!scan_keys(&probe,capacity)) abort();
    return probe.index;
}

static void remember_literal_key(LiteralKeys *keys,int kind) {
    if(!public_literal() || !dict_kind(kind)) return;
    space();
    const char *start=cursor;
    LiteralKey key={0};
    if(text_key_kind(kind)) {
        if(*cursor!='"') return;
        (void)scan_seed_symbol(NULL);
    } else if(bool_key_kind(kind)) {
        if(take("true")) key.number=1;
        else if(!take("false")) return;
    } else {
        if(!digit(*cursor)) return;
        key.number=unsigned_literal();
    }
    key.spelling=(Span){start,(size_t)(cursor-start)};
    int literal=at(":");
    cursor=start;
    if(!literal) return;
    /* 字串快取雜湊供擴容重用。命中後仍逐位元組核對來源拼字。 */
    if(*start=='"') {
        KeyScan bytes={.key=key};
        scan_keys(&bytes,key.spelling.n);
        key.number=bytes.hash;
    }
    if(keys->count>=keys->capacity/2) {
        if(keys->capacity>SIZE_MAX/2/sizeof(LiteralKey)) error("字典常值過大");
        size_t capacity=keys->capacity ? keys->capacity*2 : 16;
        LiteralKey *slots=calloc(capacity,sizeof *slots);
        if(!slots) error("記憶體不足");
        KeyScan resize={.old=keys->slots,.slots=slots,.capacity=capacity};
        scan_keys(&resize,keys->capacity);
        free(keys->slots);
        keys->slots=slots;
        keys->capacity=capacity;
    }
    size_t index=literal_key_slot(keys->slots,keys->capacity,key);
    if(keys->slots[index].spelling.p) error("靜態錯誤: 字典常值的鍵重複");
    keys->slots[index]=key;
    ++keys->count;
}

static void collection_insert(size_t id,int kind,int literal) {
    fputs("{\n",out);
    /* 空常值已由外層消耗。此處遇到結尾必是逗號之後，包含跨段續讀。 */
    if(literal && public_literal()) {
        space();
        if(dict_kind(kind)) {
            if(at("}")) error("語法錯誤: 逗號之後需要鍵值");
            if(text_key_kind(kind) && (digit(*cursor) || at("true") || at("false")))
                error("靜態錯誤: 容器常值與宣告型別不符");
        } else if(at("]")) error("語法錯誤: 逗號之後需要元素");
    }
    ItemFrame f={.id=id,.kind=kind,.literal=literal};
    parse_item(&f);
}

/* 更新式與語句共用鍵值解析及產碼。求值期間禁止移交或修改同一容器。
   鍵、值都成功寫入後才讀取長度，替換既有鍵時長度不增加。 */
static void collection_update_value(size_t id,int kind) {
    size_t base=selections.count;
    append(&selections,locals.items[id]);
    fputs("({\n",out);
    collection_insert(id,kind,0);
    fprintf(out,"(int64_t)local_%zu->size; })",id);
    selections.count=base;
}

static int at_collection_binding(void) {
    return declaration_probe()==DECL_CONTAINER;
}

static void append_record(size_t id,int kind);

#ifdef VOILES_COLLECTION_SYNTAX
#include "seed_machine.h"
extern int64_t voiles_collection_syntax_entry(SeedMachine *);
enum CollectionPhase { COLLECTION_INIT, COLLECTION_METHOD };
typedef struct {
    enum CollectionPhase phase;
    int kind, key, nested, optional, boolean, resume, mutable, in_literal;
    size_t id;
    Span binding;
    LiteralKeys keys;
    const char *declaration, *type_start;
} CollectionSyntax;

static int64_t collection_syntax_host(void *context,const char *op,const char *key) {
    CollectionSyntax *f=context;
    int k=f->kind;
    if(!strcmp(op,"collection_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) {
        if(f->in_literal)
            literal_separator(key);
        else expect(key);
        return 0;
    }
    if(!strcmp(op,"collection_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"collection_step")) abort();
    if(!strcmp(key,"resume")) return f->resume;
    if(!strcmp(key,"integer_list")) return k==1;
    if(!strcmp(key,"mutable")) { f->mutable=1; return 0; }
    if(!strcmp(key,"binding")) {
        f->binding=name();
        return local_allowed(DECLARE_COLLECTION,f->binding);
    }
    if(!strcmp(key,"probe")) {
        f->type_start=cursor;
        f->kind=scan_collection_type();
        return f->kind!=0;
    }
    if(!strcmp(key,"identifier")) { Span n=peek_word(); return n.n && !keyword(n); }
    if(!strcmp(key,"rewind_type")) { cursor=f->type_start; return 0; }
    if(!strcmp(key,"key_str")) return f->key=1;
    if(!strcmp(key,"key_int")) return f->key=2;
    if(!strcmp(key,"key_bool")) return f->key=3;
    if(!strcmp(key,"classify")) {
        f->kind=container_type(f->key,f->nested,f->optional,f->boolean);
        return f->kind!=0;
    }
    if(!strcmp(key,"nodes")) { uses_nodes=uses_text=1; return 0; }
    if(!strcmp(key,"begin")) { fprintf(out,"AUTO_NODE local_%zu=",f->id); return 0; }
    if(!strcmp(key,"register")) {
        if(locals.count!=f->id) abort();
        append(&locals,f->binding);
        register_collection(f->binding,k);
        return 0;
    }
    if(!strcmp(key,"is_mutable")) return f->mutable;
    if(!strcmp(key,"register_var")) { append(&mutable_slots,f->binding); return 0; }
    if(!strcmp(key,"method")) return f->phase==COLLECTION_METHOD;
    if(!strcmp(key,"candidates")) {
        f->optional=scan_optional_candidates();
        return f->optional;
    }
    if(!strcmp(key,"boolean")) { f->boolean=1; return 0; }
    if(!strcmp(key,"nested")) { f->nested=1; return 0; }
    if(!strcmp(key,"dictionary")) return dict_kind(k);
    if(!strcmp(key,"is_nested")) return nested_kind(k);
    if(!strcmp(key,"record")) return k>=RECORD_LIST_BASE;
    if(!strcmp(key,"bytes")) return standard_call_ahead()==STANDARD_BYTES;
    if(!strcmp(key,"call")) return at_collection_call();
    if(!strcmp(key,"public")) return program_diagnostics && !single_source_io;
    if(!strcmp(key,"bool_key")) return bool_key_kind(k);
    if(!strcmp(key,"bool_value")) return bool_value_kind(k);
    if(!strcmp(key,"mask")) return element_mask(k);
    if(!strcmp(key,"item")) {
        f->in_literal=1;
        remember_literal_key(&f->keys,k);
        collection_insert(f->id,k,1);
        return 0;
    }
    if(!strcmp(key,"insert")) { collection_insert(f->id,k,0); return 0; }
    if(!strcmp(key,"append_record")) {
        diagnostic.role=VALUE_APPEND;
        append_record(f->id,k);
        return 0;
    }
    if(!strcmp(key,"read")) emit_standard(name());
    else if(!strcmp(key,"invoke")) collection_call(k);
    else if(!strcmp(key,"move")) node_move_at(name(),k,f->declaration);
    else abort();
    fputs(";\n",out);
    return 0;
}
static int parse_collection_syntax(CollectionSyntax *f) {
    SeedMachine machine={.context=f,.host=collection_syntax_host};
    /* 同一個初始化框架跨段保留型別、名稱及槽位。 */
    if(f->phase==COLLECTION_INIT) return (int)run_source_unit(voiles_collection_syntax_entry,machine,&f->resume,1);
    return (int)voiles_collection_syntax_entry(&machine);
}
#endif

static void collection_binding(void) {
    space();
#ifdef VOILES_COLLECTION_SYNTAX
    CollectionSyntax init={.phase=COLLECTION_INIT,.id=locals.count,.declaration=cursor};
    int result=parse_collection_syntax(&init);
    free(init.keys.slots);
    if(result==-1) error("Optional 容器型別尚未移植");
    if(result==-2) error("未支援 Optional 容器候選集合");
    if(result==-3) error("巢狀容器型別尚未移植");
    if(result==-5) { space(); error("靜態錯誤: 容器常值與宣告型別不符"); }
    if(result==-7) error("重複容器名稱");
    if(result==-8) {
        cursor=init.declaration;
        error("靜態錯誤: 容器需要具型別常值或有效的整筆移動來源");
    }
    if(result) abort();
#else
    const char *declaration=cursor;
    int mutable=take("var");
    if(!mutable) expect("const");
    Span n=name();
    if(!local_allowed(DECLARE_COLLECTION,n))
        error("重複容器名稱");
    expect(":");
    const char *start=cursor;
    int record_kind=scan_collection_type();
    if(!record_kind && program_diagnostics && !single_source_io && take("list") && take("[") &&
       peek_word().n && !keyword(peek_word())) {
        cursor=declaration;
        error("靜態錯誤: 容器需要具型別常值或有效的整筆移動來源");
    }
    if(record_kind>=RECORD_LIST_BASE) {
        expect("="); fprintf(out,"AUTO_NODE local_%zu=",locals.count);
        if(take("[")) { expect("]"); fputs("node(LIST,0,SEED_SITE)",out); }
        else if(at_collection_call()) collection_call(record_kind);
        else node_move_at(name(),record_kind,declaration);
        fputs(";\n",out); append(&locals,n); register_collection(n,record_kind);
        if(mutable) append(&mutable_slots,n);
        return;
    }
    cursor=start;
    int dict=take("dict"), key_type=0;
    if(dict) {
        expect("{");
        if(take("str")) key_type=1;
        else if(take("int")) key_type=2;
        else { expect("bool"); key_type=3; }
        expect(",");
    } else { expect("list"); expect("["); }
    int nested=take("list");
    if(nested) expect("[");
    int optional=take("Optional"), boolean=0;
    if(optional) {
        if(nested || (dict && key_type!=1)) error("Optional 容器型別尚未移植");
        optional=scan_optional_candidates();
        if(!optional) error("未支援 Optional 容器候選集合");
    } else {
        boolean=take("bool");
        if(!boolean) expect("int");
    }
    int kind=container_type(key_type,nested,optional,boolean);
    if(!kind && optional) error("未支援 Optional 容器候選集合");
    if(!kind) error("巢狀容器型別尚未移植");
    if(nested) expect("]");
    expect(dict?"}":"]");
    expect("=");
    uses_nodes=uses_text=1;
    size_t id=locals.count;
    fprintf(out,"AUTO_NODE local_%zu=",id);
    space();
    if(take(dict?"{":"[")) {
        if(program_diagnostics && !single_source_io && kind==1 && (at("true") || at("false"))) {
            space();
            error("靜態錯誤: 容器常值與宣告型別不符");
        }
        fprintf(out,"node(%s,0,SEED_SITE);\n",dict?"DICT":"LIST");
        if(!take(dict?"}":"]")) {
            LiteralKeys keys={0};
            do {
                remember_literal_key(&keys,kind);
                collection_insert(id,kind,1);
            } while(take(","));
            free(keys.slots);
            literal_separator(dict?"}":"]");
        }
    } else {
        if(kind==1 && standard_call_ahead()==STANDARD_BYTES) emit_standard(name());
        else if(at_collection_call()) collection_call(kind);
        else node_move_at(name(),kind,declaration);
        fputs(";\n",out);
    }
    append(&locals,n);
    register_collection(n,kind);
    if(mutable) append(&mutable_slots,n);
#endif
}

static void collection_method(void) {
    Span n=name();
    size_t id=collection_slot(n,1);
    int kind=collection_kind(n);
#ifdef VOILES_COLLECTION_SYNTAX
    CollectionSyntax method={.phase=COLLECTION_METHOD,.kind=kind,.id=id};
    int result=parse_collection_syntax(&method);
    if(result==-3) error("巢狀容器只支援唯讀選取");
    if(result==-4) {
        cursor=n.p;
        error("靜態錯誤: 容器操作的權限或參數型別不符");
    }
#else
    if(nested_kind(kind)) error("巢狀容器只支援唯讀選取");
    expect("."); expect(dict_kind(kind)?"set":"append"); expect("(");
    if(program_diagnostics && !single_source_io && (at("true") || at("false")) &&
       ((dict_kind(kind) && !bool_key_kind(kind)) || (!dict_kind(kind) &&
         !bool_value_kind(kind) && !(element_mask(kind)&2)))) {
        cursor=n.p;
        error("靜態錯誤: 容器操作的權限或參數型別不符");
    }
    if(kind>=RECORD_LIST_BASE) { diagnostic.role=VALUE_APPEND; append_record(id,kind); }
    else collection_insert(id,kind,0);
    expect(")");
    int result=program_diagnostics && !single_source_io && (take("+") || take("-")) ? -6 : 0;
#endif
    if(result==-6) {
        const char *rhs=cursor;
        native_sum(0);
        cursor=trim_source(cursor,rhs,1,0);
        cursor=trim_source(cursor,NULL,0,1);
        error("語法錯誤: 此語句需要完整的容器方法呼叫");
    }
}

/* 內層語句會更新 diagnostic。離域時仍應指向引入該區塊的語句。 */
typedef struct {
    SourceSpan site;
    const char *message;
} TextRestore;

static void reject_unrestored(TextRestore reason) {
    if(public_cli && !host_imported && scope_base[nesting-1].pending_text)
        statement_error((DiagnosticSite){.origin=reason.site},reason.message);
    error("區塊離開前必須恢復外層持有狀態");
}

static int flow_block(TextRestore reason);
static int collection_scope_block(size_t floor,TextRestore reason) {
    size_t outer=collection_move_floor;
    collection_move_floor=floor;
    int terminal=flow_block(reason);
    collection_move_floor=outer;
    return terminal;
}

#include "ownership.h"

typedef struct {
    size_t id, base, bool_base, field;
    int kind;
    Span alias;
    SourceSpan site;
} SelectionFrame;

static int selection_binding(SelectionFrame *f,const char *key) {
    Span alias=f->alias;
    if(!strcmp(key,"select")) {
        append(&selections,locals.items[f->id]);
        f->bool_base=bool_consts.count;
        return ownership_rule((OwnershipQuery){.kind=f->kind});
    }
    if(!strcmp(key,"boolean")) {
        append(&bool_consts,alias);
    } else if(!strcmp(key,"borrow")) {
        append(&locals,alias);
        append(&borrowed_nodes,alias);
    } else if(!strcmp(key,"record")) {
        SeedRecord *r=&records[f->kind-RECORD_LIST_BASE];
        append(&record_bindings,alias); append(&binding_types,r->name);
        fprintf(out,"SeedRecord%u local_%zu={0};\n",(unsigned)(r-records),f->base);
    } else if(!strcmp(key,"more")) return f->field<records[f->kind-RECORD_LIST_BASE].fields.count;
    else if(!strcmp(key,"field")) {
        size_t i=f->field++;
        fprintf(out,"local_%zu.f%zu=selected->items[%zu].value->number;\n",f->base,i,i);
    } else if(!strcmp(key,"optional")) register_optional(alias,element_mask(f->kind));
    else if(!strcmp(key,"list")) register_collection(alias,1);
    else abort();
    return 0;
}

static int selection_action(SelectionFrame *f,const char *key) {
    if(!strcmp(key,"alias")) {
        expect("]"); expect("as");
        f->alias=name();
        return local_allowed(DECLARE_UNIQUE,f->alias);
    } else if(!strcmp(key,"body")) return collection_scope_block(f->base,
        (TextRestore){f->site,"靜態錯誤: with 區塊的字串移交後必須在離開前重新初始化"});
    else if(!strcmp(key,"leave")) {
        locals.count=f->base;
        bool_consts.count=f->bool_base;
        --selections.count;
        fputs("}\n",out);
    } else return selection_binding(f,key);
    return 0;
}

#ifdef VOILES_SELECTION
#include "seed_machine.h"
extern int64_t voiles_selection_entry(SeedMachine *);
static int64_t selection_host(void *context,const char *op,const char *key) {
    SelectionFrame *f=context;
    if(!strcmp(op,"emit")) { fputs(key,out); return 0; }
    if(strcmp(op,"selection_action")) abort();
    if(!strcmp(key,"dictionary")) return dict_kind(f->kind);
    if(!strcmp(key,"text_key")) return text_key_kind(f->kind);
    if(!strcmp(key,"key")) collection_key(f->kind);
    else if(!strcmp(key,"index")) native_sum(0);
    else if(!strcmp(key,"slot")) fprintf(out,"%zu",f->id);
    else if(!strcmp(key,"base")) fprintf(out,"%zu",f->base);
    else if(!strcmp(key,"name")) write_span(f->alias);
    else return selection_action(f,key);
    return 0;
}
static int parse_selection(SelectionFrame *f) {
    SeedMachine machine={.context=f,.host=selection_host};
    return (int)voiles_selection_entry(&machine);
}
#else
static int parse_selection(SelectionFrame *f) {
    if(dict_kind(f->kind)) {
        collection_key(f->kind);
        int text=text_key_kind(f->kind);
        fprintf(out,"AUTO_NODE selected=SEED_CHECK(select_key(local_%zu,%s,%s,SEED_SITE));\n",f->id,
                text?"0":"key",text?"key":"NULL");
    } else {
        native_sum(0);
        fprintf(out,"AUTO_NODE selected=SEED_CHECK(select_index(local_%zu,operand_0,SEED_SITE));\n",f->id);
    }
    if(!selection_action(f,"alias")) return -1;
    int selected=selection_binding(f,"select");
    if(selected==SELECT_BOOL) {
        selection_binding(f,"boolean");
        fputs("int64_t b_",out); write_span(f->alias);
        fputs("=scalar(selected,SEED_SITE);\n",out);
    } else {
        selection_binding(f,"borrow");
        if(selected==SELECT_RECORD) {
            selection_binding(f,"record");
            while(selection_binding(f,"more")) selection_binding(f,"field");
        } else if(selected==SELECT_OPTIONAL || selected==SELECT_LIST) {
            selection_binding(f,selected==SELECT_OPTIONAL?"optional":"list");
            fprintf(out,"Node *local_%zu=selected;\n",f->base);
        } else if(selected==SELECT_INT) {
            fprintf(out,"int64_t local_%zu=scalar(selected,SEED_SITE);\n",f->base);
        } else abort();
    }
    int terminal=selection_action(f,"body");
    selection_action(f,"leave");
    return terminal;
}
#endif

static int native_with(void) {
    statement_site();
    expect("with");
    Span n=name();
    SelectionFrame frame={.id=collection_slot(n,0),.base=locals.count,.site=diagnostic.origin};
    expect("[");
    fputs("{\n",out);
    frame.kind=collection_kind(n);
    int terminal=parse_selection(&frame);
    if(terminal==-2) abort();
    if(terminal<0) error("重複元素名稱");
    return terminal;
}
