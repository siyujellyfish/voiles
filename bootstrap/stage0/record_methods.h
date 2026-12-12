typedef struct { Span record, name, parameter, type; int boolean, writes; } Method;
static Method *methods;
static size_t method_count;
static const char *method_site;

/* 宣告與呼叫使用同一個查找鍵，回傳型別不參與多載。 */
#ifdef VOILES_METHOD_LOOKUP
#include "seed_runtime.h"
extern int64_t voiles_method_lookup_entry(SeedMachine *);
typedef struct { Method key; size_t next; } MethodLookup;
static int64_t method_host(void *context,const char *op,const char *key) {
    MethodLookup *q=context;
    if(!strcmp(op,"next_method")) {
        if(q->next==method_count) return 0;
        ++q->next;
        return 1;
    }
    if(strcmp(op,"method_fact") || !q->next) abort();
    Method *m=&methods[q->next-1];
    if(!strcmp(key,"receiver")) return same(m->record,q->key.record);
    if(!strcmp(key,"name")) return same(m->name,q->key.name);
    if(!strcmp(key,"empty")) return !q->key.type.n;
    if(!strcmp(key,"nullary")) return !m->type.n;
    if(!strcmp(key,"same_type")) return m->type.n && same(m->type,q->key.type);
    abort();
}
static size_t find_method(Method key) {
    MethodLookup q={.key=key};
    SeedMachine machine={.context=&q,.host=method_host};
    return voiles_method_lookup_entry(&machine)?q.next-1:method_count;
}
#else
static size_t find_method(Method key) {
    for(size_t i=0;i<method_count;i++) {
        Method m=methods[i];
        if(same(key.record,m.record) && same(key.name,m.name) &&
           (key.type.n ? m.type.n && same(key.type,m.type) : !m.type.n)) return i;
    }
    return method_count;
}
#endif

static void method_operand(SeedRecord *r,Method m,int boolean) {
    if(take("self")) {
        expect(".");
        size_t slot=field_index(r,name());
        if(!is(r->types.items[slot],boolean?"bool":"int")) error("方法欄位型別不符");
        fprintf(out,"self->f%zu",slot);
    } else if(boolean && (at("true") || at("false"))) emit_bool_value();
    else if(!boolean && digit(*cursor)) integer_literal();
    else {
        if(!m.parameter.n || !same(name(),m.parameter) || !is(m.type,boolean?"bool":"int")) {
            if(public_cli && !single_source_io) {
                cursor=method_site;
                error("靜態錯誤: 方法簽章重複，或方法本體的型別與簽章不符");
            }
            error("方法引數型別不符");
        }
        fputs("arg",out);
    }
}

static void method_expression(SeedRecord *r,Method m,int boolean) {
    fputs("{ int64_t value=",out);
    method_operand(r,m,boolean);
    while(!boolean && (at("+") || at("-"))) {
        int sub=take("-");
        if(!sub) expect("+");
        fprintf(out,"; value=seed_%s(value,",sub?"sub":"add");
        method_operand(r,m,0);
        fputs(")",out);
    }
    fputs("; ",out);
}

static void record_method(SeedRecord *r) {
    space(); method_site=cursor;
    expect("fn");
    Method m={.record=r->name,.name=name()};
    expect("(");
    if(!take(")")) {
        m.parameter=name(); expect(":"); m.type=name();
        if(!is(m.type,"bool") && !is(m.type,"int")) error("方法參數需要 int 或 bool");
        expect(")");
    }
    if(find_method(m)!=method_count) error("重複方法簽章");
    expect("->"); m.boolean=take("bool");
    if(!m.boolean) expect("int");
    expect("{");
    fprintf(out,"static int64_t method_%zu(SeedRecord%zu *self%s){ (void)self;\n",
            method_count,(size_t)(r-records),m.type.n?",int64_t arg":"");
    while(at("self")) {
        statement_site(); expect("self");
        expect("."); Span field=name(); size_t slot=field_index(r,field);
        if(contains(&r->constants,field)) error("不可修改常數欄位");
        Span type=r->types.items[slot];
        if(!is(type,"int") && !is(type,"bool")) error("方法欄位型別不支援");
        m.writes=1;
        expect("=");
        method_expression(r,m,is(type,"bool"));
        fprintf(out,"self->f%zu=value; }\n",slot);
    }
    statement_site(); expect("return"); method_expression(r,m,m.boolean);
    fputs("return value; } }\n",out);
    expect("}");
    Method *next=realloc(methods,(method_count+1)*sizeof *next);
    if(!next) error("記憶體不足");
    methods=next; methods[method_count++]=m;
}

static size_t resolve_method(SeedRecord *r,Span n) {
    expect("(");
    int boolean=at("true") || at("false") || bool_name(peek_word());
    Method key={.record=r->name,.name=n};
    if(!at(")")) key.type=boolean?(Span){"bool",4}:(Span){"int",3};
    size_t found=find_method(key);
    if(found!=method_count) return found;
    value_failure("未知方法簽章"); return 0;
}

static void method_call(SeedRecord *r,size_t id,Span n,int boolean) {
    size_t i=resolve_method(r,n);
    Method m=methods[i];
    check_record((RecordQuery){.op=CALL_METHOD,.same_result=m.boolean==boolean,
                               .writes=m.writes,.mutable=writable_slot(id)});
    fprintf(out,"SEED_CHECK(method_%zu(&local_%zu",i,id);
    if(m.type.n) {
        fputs(",",out);
        if(is(m.type,"bool")) emit_bool_value();
        else { space(); if(digit(*cursor)) integer_literal(); else local_value(name()); }
    }
    if(!take(")")) value_failure(")");
    fputs("))",out);
}

static int record_operand(const char *type) {
    Span n=peek_word();
    if(!n.n || !contains(&locals,n)) return 0;
    SeedRecord *r=record_type(local_record_type(locals.items[local_index(n)]));
    if(!r) return 0;
    const char *saved=cursor;
    cursor=n.p+n.n;
    int result=0;
    if(take(".")) {
        Span f=name();
        if(at("(")) result=methods[resolve_method(r,f)].boolean && !strcmp(type,"bool");
        else result=is(r->types.items[field_index(r,f)],type);
    }
    cursor=saved;
    return result;
}

static void record_scalar(const char *type) {
    size_t id=local_index(name());
    Span owner=locals.items[id];
    require_live_record(owner); require_complete(owner);
    SeedRecord *r=record_type(local_record_type(owner));
    expect("."); Span field=name();
    if(at("(")) { method_call(r,id,field,1); return; }
    size_t slot=field_index(r,field);
    if(!is(r->types.items[slot],type)) error("欄位型別不符");
    fprintf(out,"local_%zu.f%zu",id,slot);
}
