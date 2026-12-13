#include "seed_runtime.h"
extern int64_t voiles_optional_output_entry(SeedMachine *);
typedef struct {
    int mask, binding, assignment, mutable;
    enum OptionalUse use;
    const char *declaration;
    Span name, source;
    size_t target, slot;
} CandidateFrame;

static int candidate_fact(CandidateFrame *f,const char *key) {
    if(!strcmp(key,"binding")) return f->binding;
    if(!strcmp(key,"assignment")) return f->assignment;
    if(!strcmp(key,"kind")) return initializer_kind(f->mask);
    if(!strcmp(key,"public")) return program_diagnostics && !single_source_io;
    if(!strcmp(key,"allows_bool")) return (f->mask&2)!=0;
    if(!strcmp(key,"mutable")) return f->mutable;
    if(!strcmp(key,"item")) return f->use==OPTIONAL_ITEM;
    if(!strcmp(key,"declaration")) return f->use==OPTIONAL_DECLARATION;
    if(!strcmp(key,"argument")) return f->use==OPTIONAL_ARGUMENT;
    abort();
}

static int64_t candidate_host(void *context,const char *op,const char *key) {
    CandidateFrame *f=context;
    if(!strcmp(op,"candidate_fact")) return candidate_fact(f,key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"candidate_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"candidate_step")) abort();
    if(!strcmp(key,"source")) { f->source=name(); f->slot=local_index(f->source); }
    else if(!strcmp(key,"copy")) candidate_access(f->source,f->slot,COPY_OPTIONAL,f->mask,f->declaration);
    else if(!strcmp(key,"move_declaration")) candidate_access(f->source,f->slot,MOVE_DECLARATION,f->mask,f->declaration);
    else if(!strcmp(key,"move_argument")) candidate_access(f->source,f->slot,MOVE_ARGUMENT,f->mask,f->declaration);
    else if(!strcmp(key,"move_return")) candidate_access(f->source,f->slot,MOVE_RETURN,f->mask,f->declaration);
    else if(!strcmp(key,"move")) fprintf(out,"AUTO_NODE candidate=move_node(&local_%zu);\n",f->slot);
    else if(!strcmp(key,"keep")) fprintf(out,"AUTO_NODE candidate=keep(local_%zu);\n",f->slot);
    else if(!strcmp(key,"call")) optional_call(f->mask);
    else if(!strcmp(key,"text")) text_literal(0);
    else if(!strcmp(key,"decimal")) decimal_expression();
    else if(!strcmp(key,"boolean")) emit_bool_value();
    else if(!strcmp(key,"integer")) native_sum(0);
    else if(!strcmp(key,"declare")) {
        uses_nodes=uses_text=1;
        fprintf(out,"AUTO_NODE local_%zu=NULL; {\n",f->target);
    } else if(!strcmp(key,"restore")) restore_optional(f->target);
    else if(!strcmp(key,"commit")) fprintf(out,"put_node(&local_%zu,move_node(&candidate)); }\n",f->target);
    else if(!strcmp(key,"bind")) { append(&locals,f->name); register_optional(f->name,f->mask); }
    else if(!strcmp(key,"writable")) append(&mutable_slots,f->name);
    else abort();
    return 0;
}

static void run_candidate(CandidateFrame frame) {
    SeedMachine machine={.context=&frame,.host=candidate_host};
    switch(voiles_optional_output_entry(&machine)) {
        case 0: return;
        case -1: error("此處不可移交 Optional"); break;
        case -2: error("Optional 候選型別不符"); break;
        case -3:
            cursor=frame.declaration;
            error("靜態錯誤: 容器需要具型別常值或有效的整筆移動來源");
            break;
        default: abort();
    }
}

static void optional_value_at(int mask,enum OptionalUse use,const char *declaration) {
    run_candidate((CandidateFrame){.mask=mask,.use=use,.declaration=declaration});
}
