#include "seed_runtime.h"
extern int64_t voiles_scalar_calls_entry(SeedMachine *);

/* A nested expression can grow the call tables. Keep indices, never pointers
   into those tables, until the outer argument has finished evaluating. */
typedef struct {
    Span target, arg, type;
    int boolean, awaited, qualified, reads_text;
    size_t index, slot;
    const char *saved;
    SeedSignature *signature;
} ScalarCall;

static int invoke_fact(ScalarCall *f,const char *key) {
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"host")) return host_imported;
    if(!strcmp(key,"boolean")) return f->boolean;
    if(!strcmp(key,"qualified")) return f->qualified;
    if(!strcmp(key,"imports")) return imported_count!=0;
    if(!strcmp(key,"alias")) {
        for(size_t i=0;i<imported_aliases.count;++i)
            if(same(f->target,imported_aliases.items[i])) {
                f->target=imported_symbols.items[i];
                return 1;
            }
        return 0;
    }
    if(!strcmp(key,"hidden")) {
        for(size_t i=0;i<imported_count;++i) if(same(functions.items[i],f->target)) return 1;
        return 0;
    }
    if(!strcmp(key,"signature")) {
        f->signature=signature_of(f->target);
        return f->signature!=NULL;
    }
    if(!strcmp(key,"none")) return is(f->signature->result,"none");
    if(!strcmp(key,"node")) return node_signature_type(f->signature->result);
    if(!strcmp(key,"digit")) return digit(*cursor);
    if(!strcmp(key,"text_result")) return contains(&text_results,peek_word());
    if(!strcmp(key,"collection")) return collection_kind(f->arg);
    if(!strcmp(key,"text")) return text_name(f->arg);
    if(!strcmp(key,"record")) return f->type.n!=0;
    abort();
}

static int64_t invoke_host(void *context,const char *op,const char *key) {
    ScalarCall *f=context;
    if(!strcmp(op,"invoke_fact")) return invoke_fact(f,key);
    if(!strcmp(op,"invoke_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"invoke_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"invoke_step")) abort();
    if(!strcmp(key,"register")) append(f->boolean ? &seed_bool_calls : &calls,f->target);
    else if(!strcmp(key,"multi")) multi_call(f->signature);
    else if(!strcmp(key,"remember")) {
        size_t index=remember_call(f->target,f->awaited);
        call_checks.items[index].reads_text=f->reads_text;
    } else if(!strcmp(key,"target")) write_span(f->target);
    else if(!strcmp(key,"nullary")) append(&nullary_calls,f->target);
    else if(!strcmp(key,"unary")) {
        f->index=unary_calls.count;
        append(&unary_calls,f->target);
        append(&argument_types,(Span){0});
        append(&named_arguments,(Span){0});
    } else if(!strcmp(key,"label")) named_arguments.items[f->index]=argument_label();
    else if(!strcmp(key,"type")) argument_types.items[f->index]=f->type;
    else if(!strcmp(key,"space")) space();
    else if(!strcmp(key,"integer")) integer_literal();
    else if(!strcmp(key,"text_type")) f->type=(Span){"str",3};
    else if(!strcmp(key,"expression")) { uses_text=1; text_expression(); }
    else if(!strcmp(key,"source")) {
        f->arg=name();
        f->slot=local_index(f->arg);
        f->type=local_record_type(locals.items[f->slot]);
    } else if(!strcmp(key,"move_node")) {
        node_move(f->arg,1);
        f->type=(Span){"list[int]",9};
    } else if(!strcmp(key,"move_text")) {
        text_id(f->arg);
        transfer_text(f->slot);
    } else if(!strcmp(key,"retain")) {
        f->reads_text=1;
        fprintf(out,"retain(local_%zu)",text_id(f->arg));
    } else if(!strcmp(key,"save")) f->saved=cursor;
    else if(!strcmp(key,"restore")) cursor=f->saved;
    else if(!strcmp(key,"live")) require_live_record(locals.items[f->slot]);
    else if(!strcmp(key,"move_record")) emit_record_move(f->slot,record_type(f->type));
    else if(!strcmp(key,"scalar_type")) f->type=(Span){0};
    else if(!strcmp(key,"local")) local_value(f->arg);
    else abort();
    return 0;
}

static inline void checked_call(Span target,int boolean,int awaited,int qualified) {
    ScalarCall frame={.target=target,.boolean=boolean,.awaited=awaited,.qualified=qualified};
    SeedMachine machine={.context=&frame,.host=invoke_host};
    switch(voiles_scalar_calls_entry(&machine)) {
        case 0: return;
        case -1: error("不可直接呼叫未匯入的模組函式"); break;
        case -2: reject_condition_type(); value_failure("none 不可當作純量"); break;
        case -3: error("容器或 Optional 結果不可當作純量"); break;
        default: abort();
    }
}
