#include "seed_machine.h"
extern int64_t voiles_method_dispatch_entry(SeedMachine *);
typedef enum { METHOD_DECLARE, METHOD_PROBE, METHOD_READ } DispatchMode;
typedef struct {
    DispatchMode mode;
    SeedRecord *record;
    Method key;
    size_t id, slot, index;
    const char *expected;
} MethodDispatch;

static int dispatch_fact(MethodDispatch *d,const char *key) {
    if(!strcmp(key,"declare")) return d->mode==METHOD_DECLARE;
    if(!strcmp(key,"probe")) return d->mode==METHOD_PROBE;
    if(!strcmp(key,"bool") || !strcmp(key,"int")) return is(d->key.type,key);
    if(!strcmp(key,"argument")) return d->key.type.n!=0;
    if(!strcmp(key,"found")) {
        if(d->mode!=METHOD_DECLARE && d->record->source!=source && d->key.name.p[0]=='_')
            error("私有結構方法");
        d->index=find_method(d->key);
        return d->index!=method_count;
    }
    if(!strcmp(key,"bool_local")) return bool_name(peek_word());
    if(!strcmp(key,"digit")) { space(); return digit(*cursor); }
    if(!strcmp(key,"returns_bool")) return methods[d->index].boolean;
    if(!strcmp(key,"want_bool")) return !strcmp(d->expected,"bool");
    if(!strcmp(key,"want_int")) return !strcmp(d->expected,"int");
    if(!strcmp(key,"string")) return is(d->record->types.items[d->slot],"str");
    if(!strcmp(key,"matches")) return is(d->record->types.items[d->slot],d->expected);
    abort();
}

static int64_t dispatch_host(void *context,const char *op,const char *key) {
    MethodDispatch *d=context;
    if(!strcmp(op,"dispatch_fact")) return dispatch_fact(d,key);
    if(!strcmp(op,"dispatch_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"dispatch_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"dispatch_step")) abort();
    if(!strcmp(key,"site")) { space(); method_site=cursor; }
    else if(!strcmp(key,"name")) d->key.name=name();
    else if(!strcmp(key,"parameter")) d->key.parameter=name();
    else if(!strcmp(key,"type")) d->key.type=name();
    else if(!strcmp(key,"boolean_result")) d->key.boolean=1;
    else if(!strcmp(key,"method_id")) fprintf(out,"%zu",d->mode==METHOD_DECLARE ? method_count : d->index);
    else if(!strcmp(key,"record_id")) fprintf(out,"%zu",(size_t)(d->record-records));
    else if(!strcmp(key,"local_id")) fprintf(out,"%zu",d->id);
    else if(!strcmp(key,"field_id")) fprintf(out,"%zu",d->slot);
    else if(!strcmp(key,"body")) {
        MethodBody body={.record=d->record,.method=&d->key};
        parse_method_body(&body);
    } else if(!strcmp(key,"register")) register_method(d->key);
    else if(!strcmp(key,"bool")) d->key.type=(Span){"bool",4};
    else if(!strcmp(key,"int")) d->key.type=(Span){"int",3};
    else if(!strcmp(key,"validate")) {
        Method m=methods[d->index];
        check_record((RecordQuery){.op=CALL_METHOD,.same_result=m.boolean==!strcmp(d->expected,"bool"),
                                   .writes=m.writes,.mutable=writable_slot(d->id)});
    }
    else if(!strcmp(key,"boolean")) emit_bool_value();
    else if(!strcmp(key,"literal")) integer_literal();
    else if(!strcmp(key,"local")) local_value(name());
    else if(!strcmp(key,"live")) require_live_record(locals.items[d->id]);
    else if(!strcmp(key,"complete")) require_complete(locals.items[d->id]);
    else if(!strcmp(key,"slot")) d->slot=field_index(d->record,d->key.name);
    else if(!strcmp(key,"index")) text_index();
    else abort();
    return 0;
}

static int dispatch_member(DispatchMode mode,SeedRecord *r,size_t id,const char *expected) {
    MethodDispatch frame={.mode=mode,.record=r,.key={.record=r->name},.id=id,.expected=expected};
    SeedMachine machine={.context=&frame,.host=dispatch_host};
    switch(voiles_method_dispatch_entry(&machine)) {
        case 0: return 0;
        case 1: if(mode==METHOD_PROBE) return 1; abort();
        case -1: error("方法參數需要 int 或 bool"); break;
        case -2: error("重複方法簽章"); break;
        case -3: value_failure("未知方法簽章"); break;
        case -4: value_failure(")"); break;
        case -5: error("欄位需要整數"); break;
        case -6: error("欄位型別不符"); break;
        default: abort();
    }
    return 0;
}

static void record_method(SeedRecord *r) {
    dispatch_member(METHOD_DECLARE,r,0,NULL);
}
static int record_operand(const char *type) {
    Span n=peek_word();
    if(!n.n || !contains(&locals,n)) return 0;
    size_t id=local_index(n);
    SeedRecord *r=record_type(local_record_type(locals.items[id]));
    if(!r) return 0;
    const char *saved=cursor;
    cursor=n.p+n.n;
    int result=dispatch_member(METHOD_PROBE,r,id,type);
    cursor=saved;
    return result;
}
static void read_record_scalar(SeedRecord *r,size_t id,const char *type) {
    dispatch_member(METHOD_READ,r,id,type);
}
static void record_scalar(const char *type) {
    size_t id=local_index(name());
    read_record_scalar(record_type(local_record_type(locals.items[id])),id,type);
}
