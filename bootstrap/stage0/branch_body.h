#include "seed_runtime.h"
extern int64_t voiles_branch_body_entry(SeedMachine *);

typedef struct {
    int conditional, type;
    Span proof, present;
    const char *saved;
    size_t previous_moves, expired, moves;
    Names *changes, remaining;
    BranchFrame branch;
} BranchBody;

static int branch_body_fact(const BranchBody *f,const char *key) {
    if(!strcmp(key,"if")) return f->conditional;
    if(!strcmp(key,"proof")) return f->proof.n!=0;
    if(!strcmp(key,"type")) return f->type;
    if(!strcmp(key,"integer"))
        return !returned_record && !none_result && !seed_returns_bool && !decimal_result &&
               !text_result && !collection_result && !optional_result;
    if(!strcmp(key,"text_moved")) return moved_text.count!=f->previous_moves;
    if(!strcmp(key,"record_moved")) return moved_records.count!=scope_base[nesting-1].moves;
    abort();
}

static int64_t branch_body_host(void *context,const char *op,const char *key) {
    BranchBody *f=context;
    BranchFrame *b=&f->branch;
    if(!strcmp(op,"branch_body_fact")) return branch_body_fact(f,key);
    if(!strcmp(op,"branch_body_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"branch_body_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"branch_body_step")) abort();
    if(!strcmp(key,"if")) {
        statement_site();
        condition_site=last_emitted_site;
        if_condition_start();
    } else if(!strcmp(key,"test")) {
        b->optional=optional_condition(&b->present);
        return b->optional.n ? b->present : -1;
    } else if(!strcmp(key,"tested_slot")) fprintf(out,"local_%zu",local_index(b->optional));
    else if(!strcmp(key,"decimal")) return decimal_optional_comparison(optional_present_proof);
    else if(!strcmp(key,"boolean")) boolean_expression();
    else if(!strcmp(key,"close")) end_condition();
    else if(!strcmp(key,"clear")) optional_present_proof=(Span){0};
    else if(!strcmp(key,"present")) optional_present_proof=b->optional;
    else if(!strcmp(key,"prove")) prove_optional_return(b->optional,b->present,0);
    else if(!strcmp(key,"branches")) return parse_branches(b);
    else if(!strcmp(key,"enter")) {
        f->previous_moves=moved_text.count;
        f->proof=optional_return_proof;
        f->present=optional_present_proof;
        f->type=optional_return_type;
        optional_return_type=0;
        optional_return_proof=optional_present_proof=(Span){0};
        begin_body();
    } else if(!strcmp(key,"save")) { statement_site(); f->saved=cursor; }
    else if(!strcmp(key,"matches")) {
        Span n=peek_word();
        if(!same(n,f->proof)) return 0;
        cursor=n.p+n.n;
        return 1;
    } else if(!strcmp(key,"proof_slot")) fprintf(out,"local_%zu",local_index(f->proof));
    else if(!strcmp(key,"literal")) integer_literal();
    else if(!strcmp(key,"restore")) cursor=f->saved;
    else if(!strcmp(key,"sequence")) return flow_sequence(f->present);
    else if(!strcmp(key,"snapshot")) {
        f->expired=invalid_aliases.count;
        f->moves=node_changes.count;
        f->remaining=pending_after_scope(&entry_pending[nesting-1]);
    } else if(!strcmp(key,"leave")) {
        end_body();
        restore_pending(f->remaining);
    } else if(!strcmp(key,"exiting")) branch_changes(f->changes,f->moves,1);
    else if(!strcmp(key,"continuing")) branch_changes(f->changes,f->moves,0);
    else if(!strcmp(key,"aliases")) invalid_aliases.count=f->expired;
    else abort();
    return 0;
}

static int run_branch_body(BranchBody frame) {
    SeedMachine machine={.context=&frame,.host=branch_body_host};
    int64_t result=voiles_branch_body_entry(&machine);
    free(frame.branch.yes.items);
    free(frame.branch.no.items);
    if(result==-1) error("字串縮限返回需結束區塊");
    if(result==-2) error("迴圈不允許跨迭代移交");
    if(result!=0 && result!=1) abort();
    return (int)result;
}
static int flow_branch(Names *changes) { return run_branch_body((BranchBody){.changes=changes}); }
static int flow_if(void) { return run_branch_body((BranchBody){.conditional=1}); }
