typedef struct { Span record, name, parameter, type; int boolean, writes; } Method;
static Method *methods;
static size_t method_count;
static const char *method_site;

/* 宣告與呼叫使用同一個查找鍵，回傳型別不參與多載。 */
#ifdef VOILES_METHOD_LOOKUP
#include "indexed_unit.h"
extern int64_t voiles_method_lookup_entry(SeedMachine *);
typedef struct { Method key; size_t next, limit; } MethodLookup;
static int64_t method_host(void *context,const char *op,const char *key) {
    MethodLookup *q=context;
    if(!strcmp(op,"next_method")) {
        if(q->next==q->limit) return 0;
        ++q->next;
        return 1;
    }
    if(strcmp(op,"method_fact") || !q->next) abort();
    Method *m=&methods[q->next-1];
    if(!strcmp(key,"receiver")) return m->record.p==q->key.record.p;
    if(!strcmp(key,"name")) return same(m->name,q->key.name);
    if(!strcmp(key,"empty")) return !q->key.type.n;
    if(!strcmp(key,"nullary")) return !m->type.n;
    if(!strcmp(key,"same_type")) return m->type.n && same(m->type,q->key.type);
    abort();
}
static size_t find_method(Method key) {
    MethodLookup q={.key=key};
    SeedMachine machine={.context=&q,.host=method_host};
    int64_t result=run_indexed_unit(voiles_method_lookup_entry,machine,&q.next,&q.limit,method_count,8192);
    if(result==1) return q.next-1;
    if(result) abort();
    return method_count;
}
#else
static size_t find_method(Method key) {
    for(size_t i=0;i<method_count;i++) {
        Method m=methods[i];
        if(key.record.p==m.record.p && same(key.name,m.name) &&
           (key.type.n ? m.type.n && same(key.type,m.type) : !m.type.n)) return i;
    }
    return method_count;
}
#endif

typedef struct {
    SeedRecord *record;
    Method *method;
    size_t target;
    int boolean;
} MethodBody;

#ifdef VOILES_METHOD_BODY
#include "scan_unit.h"
extern int64_t voiles_method_body_entry(SeedMachine *);
typedef struct {
    MethodBody *body;
    size_t slot,budget;
    int resume;
} BodyFrame;

static int64_t body_host(void *context,const char *op,const char *key) {
    BodyFrame *f=context;
    MethodBody *b=f->body;
    Method *m=b->method;
    SeedRecord *r=b->record;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"c_part")) { fputs(key,out); return 0; }
    if(strcmp(op,"body_action")) abort();
    if(!strcmp(key,"resume")) return f->resume;
    if(!strcmp(key,"next")) {
        if(!f->budget) return 0;
        --f->budget;
        return 1;
    }
    if(!strcmp(key,"site")) statement_site();
    else if(!strcmp(key,"space")) space();
    else if(!strcmp(key,"lookup")) f->slot=field_index(r,name());
    else if(!strcmp(key,"constant")) return contains(&r->constants,r->fields.items[f->slot]);
    else if(!strcmp(key,"bool") || !strcmp(key,"int")) return is(r->types.items[f->slot],key);
    else if(!strcmp(key,"target")) b->target=f->slot;
    else if(!strcmp(key,"slot")) fprintf(out,"%zu",f->slot);
    else if(!strcmp(key,"write_slot")) {
        m->writes=1;
        fprintf(out,"%zu",b->target);
    } else if(!strcmp(key,"result_bool")) return m->boolean;
    else if(!strcmp(key,"digit")) return digit(*cursor);
    else if(!strcmp(key,"literal_bool")) emit_bool_value();
    else if(!strcmp(key,"literal_int")) integer_literal();
    else if(!strcmp(key,"parameter")) return m->parameter.n!=0;
    else if(!strcmp(key,"matches")) return same(name(),m->parameter);
    else if(!strcmp(key,"arg_bool")) return is(m->type,"bool");
    else if(!strcmp(key,"arg_int")) return is(m->type,"int");
    else abort();
    return 0;
}

/* 正值是下一段的起點加一。方法單元只在讀完一個完整運算元後讓出。 */
static int64_t method_segment(SeedMachine *machine) {
    BodyFrame *frame=machine->context;
    int64_t result=voiles_method_body_entry(machine);
    if(result<=0) return result;
    if(result>3) abort();
    frame->resume=(int)result-1;
    return 1;
}
static void parse_method_body(MethodBody *b) {
    BodyFrame frame={.body=b};
    SeedMachine machine={.context=&frame,.host=body_host};
    switch(run_scan_unit(method_segment,machine,&frame.budget,&cursor,1,0)) {
        case 0: return;
        case -1: error("不可修改常數欄位"); break;
        case -2: error("方法欄位型別不支援"); break;
        case -3: error("方法欄位型別不符"); break;
        case -4:
            if(program_diagnostics && !single_source_io) {
                cursor=method_site;
                error("靜態錯誤: 方法簽章重複，或方法本體的型別與簽章不符");
            }
            error("方法引數型別不符");
            break;
        default: abort();
    }
}
#else
static int body_action(MethodBody *b,const char *key) {
    SeedRecord *r=b->record;
    Method *m=b->method;
    if(!strcmp(key,"target")) {
        statement_site(); expect("self"); expect(".");
        Span field=name();
        b->target=field_index(r,field);
        if(contains(&r->constants,field)) error("不可修改常數欄位");
        Span type=r->types.items[b->target];
        if(!is(type,"int") && !is(type,"bool")) error("方法欄位型別不支援");
        m->writes=1;
        expect("=");
        b->boolean=is(type,"bool");
        return b->boolean;
    }
    if(!strcmp(key,"return")) {
        statement_site(); expect("return");
        b->boolean=m->boolean;
        return b->boolean;
    }
    if(!strcmp(key,"digit")) return digit(*cursor);
    if(!strcmp(key,"begin")) { fputs("{ int64_t value=",out); space(); }
    else if(!strcmp(key,"field")) {
        expect("self"); expect(".");
        size_t slot=field_index(r,name());
        if(!is(r->types.items[slot],b->boolean?"bool":"int")) error("方法欄位型別不符");
        fprintf(out,"self->f%zu",slot);
    } else if(!strcmp(key,"literal_bool")) emit_bool_value();
    else if(!strcmp(key,"literal_int")) integer_literal();
    else if(!strcmp(key,"argument")) {
        if(!m->parameter.n || !same(name(),m->parameter) || !is(m->type,b->boolean?"bool":"int")) {
            if(program_diagnostics && !single_source_io) {
                cursor=method_site;
                error("靜態錯誤: 方法簽章重複，或方法本體的型別與簽章不符");
            }
            error("方法引數型別不符");
        }
        fputs("arg",out);
    } else if(!strcmp(key,"subtract") || !strcmp(key,"add")) {
        int sub=!strcmp(key,"subtract");
        expect(sub?"-":"+");
        space();
        fprintf(out,"; value=seed_%s(value,",sub?"sub":"add");
    } else if(!strcmp(key,"close")) fputs(")",out);
    else if(!strcmp(key,"end")) fputs("; ",out);
    else if(!strcmp(key,"store")) fprintf(out,"self->f%zu=value; }\n",b->target);
    else abort();
    return 0;
}

static void method_operand(MethodBody *b) {
    if(at("self")) body_action(b,"field");
    else if(b->boolean && (at("true") || at("false"))) body_action(b,"literal_bool");
    else if(!b->boolean && digit(*cursor)) body_action(b,"literal_int");
    else body_action(b,"argument");
}
static void method_expression(MethodBody *b) {
    body_action(b,"begin");
    method_operand(b);
    while(!b->boolean && (at("+") || at("-"))) {
        body_action(b,at("-")?"subtract":"add");
        method_operand(b);
        body_action(b,"close");
    }
    body_action(b,"end");
}
static void parse_method_body(MethodBody *b) {
    while(at("self")) {
        body_action(b,"target");
        method_expression(b);
        body_action(b,"store");
    }
    body_action(b,"return");
    method_expression(b);
}
#endif

static void register_method(Method m) {
    Method *next=realloc(methods,(method_count+1)*sizeof *next);
    if(!next) error("記憶體不足");
    methods=next; methods[method_count++]=m;
}

#ifdef VOILES_METHOD_DISPATCH
#include "method_dispatch.h"
#else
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
    MethodBody body={.record=r,.method=&m};
    parse_method_body(&body);
    fputs("return value; } }\n",out);
    expect("}");
    register_method(m);
}

static size_t resolve_method(SeedRecord *r,Span n) {
    expect("(");
    if(r->source!=source && n.p[0]=='_') error("私有結構方法");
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
#endif
