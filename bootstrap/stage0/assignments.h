#include "seed_runtime.h"
extern int64_t voiles_assignments_entry(SeedMachine *);

typedef enum { WRITE_DELAYED, WRITE_ASSIGN, WRITE_COMPOUND } WriteMode;
typedef struct {
    WriteMode mode;
    int kind;
    Span n;
    size_t slot, owner;
    const char *saved, *operation;
} WriteFrame;

static int assign_fact(WriteFrame *f,const char *key) {
    Span n=f->n;
    if(!strcmp(key,"delayed")) return f->mode==WRITE_DELAYED;
    if(!strcmp(key,"compound")) return f->mode==WRITE_COMPOUND;
    if(!strcmp(key,"bool")) return f->kind==DECL_BOOL;
    if(!strcmp(key,"float")) return f->kind==DECL_FLOAT;
    if(!strcmp(key,"host")) return host_imported;
    if(!strcmp(key,"target")) { f->n=peek_word(); return f->n.n!=0; }
    if(!strcmp(key,"imported")) return reading_imported_entry;
    if(!strcmp(key,"shared")) return contains(&shared_ints,n);
    if(!strcmp(key,"local")) return contains(&locals,n);
    if(!strcmp(key,"bool_name")) return bool_name(n);
    if(!strcmp(key,"writable")) return writable_slot(f->slot);
    if(!strcmp(key,"text")) return text_name(n);
    if(!strcmp(key,"decimal")) return decimal_name(n);
    if(!strcmp(key,"optional")) return optional_int_name(n);
    if(!strcmp(key,"collection")) return collection_kind(n);
    if(!strcmp(key,"record")) return local_record_type(locals.items[f->slot]).n!=0;
    if(!strcmp(key,"instance")) return record_type(local_record_type(locals.items[f->slot]))!=NULL;
    if(!strcmp(key,"single")) return single_source_io;
    if(!strcmp(key,"public")) return program_diagnostics;
    if(!strcmp(key,"borrowed")) return declaration_in(&borrowed_nodes,locals.items[f->slot]);
    if(!strcmp(key,"member")) return diagnostic.role==VALUE_MEMBER;
    if(!strcmp(key,"replace")) return diagnostic.role==VALUE_REPLACE;
    if(!strcmp(key,"owner")) return owner_slot(f->slot)==f->slot;
    if(!strcmp(key,"flow")) return flow_diagnostic(diagnostic);
    if(!strcmp(key,"direct")) return f->owner==f->slot;
    abort();
}

static int64_t assign_host(void *context,const char *op,const char *key) {
    WriteFrame *f=context;
    Span n=f->n;
    size_t id=f->slot;
    if(!strcmp(op,"assign_fact")) return assign_fact(f,key);
    if(!strcmp(op,"assign_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"assign_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"assign_step")) abort();
    if(!strcmp(key,"header")) {
        LocalHeader h={.kind=DECL_DELAYED};
        f->kind=local_header(&h);
        f->n=h.n;
    } else if(!strcmp(key,"bind_bool")) append(&bool_vars,n);
    else if(!strcmp(key,"bind_float")) { append(&decimal_locals,n); uses_decimal=1; }
    else if(!strcmp(key,"name")) write_span(n);
    else if(!strcmp(key,"count")) fprintf(out,"%zu",locals.count);
    else if(!strcmp(key,"bind")) { append(&locals,n); append(&mutable_slots,n); }
    else if(!strcmp(key,"pending")) {
        append(&uninitialized,n);
        append(&delayed_names,n);
        append(&delayed_sites,(Span){last_emitted_site,0});
    } else if(!strcmp(key,"advance")) {
        f->saved=cursor;
        cursor=n.p+n.n;
        space();
        f->operation=cursor;
    } else if(!strcmp(key,"restore")) cursor=f->saved;
    else if(!strcmp(key,"effect")) diagnostic.role=VALUE_EFFECT;
    else if(!strcmp(key,"initialized")) require_initialized(n);
    else if(!strcmp(key,"sum")) native_sum(0);
    else if(!strcmp(key,"site")) emit_arithmetic_site(f->operation);
    else if(!strcmp(key,"resolve")) f->slot=local_index(n);
    else if(!strcmp(key,"local")) fprintf(out,"local_%zu",id);
    else if(!strcmp(key,"member")) diagnostic.role=VALUE_MEMBER;
    else if(!strcmp(key,"replace")) diagnostic.role=VALUE_REPLACE;
    else if(!strcmp(key,"text_id")) f->owner=text_id(n);
    else if(!strcmp(key,"invalidate")) invalidate_borrows(id);
    else if(!strcmp(key,"index")) text_index();
    else if(!strcmp(key,"literal")) text_literal(0);
    else if(!strcmp(key,"retain")) fprintf(out,"retain(local_%zu)",text_id(name()));
    else if(!strcmp(key,"store_index"))
        fprintf(out,"; AUTO_TEXT replaced=replace_text(&local_%zu,position,rhs,SEED_SITE); (void)replaced; }\n",f->owner);
    else if(!strcmp(key,"expression")) text_expression();
    else if(!strcmp(key,"revive")) {
        for(size_t i=0;i<moved_text.count;i++)
            if(moved_text.items[i].p==locals.items[id].p) moved_text.items[i]=(Span){0};
    } else if(!strcmp(key,"store")) fprintf(out,"; store(&local_%zu,take(&rhs)); }\n",id);
    else if(!strcmp(key,"optional"))
        run_candidate((CandidateFrame){.assignment=1,.target=id,.mask=optional_mask(n),.use=OPTIONAL_ITEM});
    else if(!strcmp(key,"field")) record_write(id);
    else if(!strcmp(key,"decimal")) decimal_expression();
    else if(!strcmp(key,"single")) single_expression("assign");
    else if(!strcmp(key,"target")) f->n=name();
    else if(!strcmp(key,"commit")) mark_initialized(n);
    else abort();
    return 0;
}

static int run_assignment(WriteMode mode) {
    WriteFrame frame={.mode=mode};
    SeedMachine machine={.context=&frame,.host=assign_host};
    switch(voiles_assignments_entry(&machine)) {
        case 0: return 0;
        case 1: if(mode==WRITE_COMPOUND) return 1; abort();
        case -1: value_failure("加法賦值需要可變 int"); break;
        case -2: cursor=frame.n.p; error("靜態錯誤: const 宣告不可再次賦值"); break;
        case -3: cursor=frame.n.p; error("靜態錯誤: 缺少可寫區域純量"); break;
        case -4: value_failure("賦值需要可變名稱"); break;
        case -5: statement_error(diagnostic,"靜態錯誤: 唯讀借用不可寫入"); value_failure("賦值需要可變名稱"); break;
        case -6: statement_error(diagnostic,"靜態錯誤: 缺少可寫區域純量"); error("賦值需要可變名稱"); break;
        case -7: statement_error(diagnostic,"靜態錯誤: const 不可重賦值"); error("賦值需要可變名稱"); break;
        case -8: statement_error(diagnostic,"靜態錯誤: 缺少可寫區域純量"); error("不可重綁字串借用"); break;
        default: abort();
    }
    return 0;
}
static int compound_return(void) { return run_assignment(WRITE_COMPOUND); }
static void declare_delayed(void) { (void)run_assignment(WRITE_DELAYED); }
static void native_assignment(void) { (void)run_assignment(WRITE_ASSIGN); }
