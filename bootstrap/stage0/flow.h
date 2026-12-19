/* 每個區塊獨立保存 Optional 證明，僅交給首個緊鄰的 if。 */
static int flow_action(Span *proof,const char *key) {
    if(!strcmp(key,"site")) {
        statement_site();
#ifndef VOILES_FLOW
        if(!at("if")) *proof=(Span){0};
#endif
        return 0;
    }
    if(!strcmp(key,"match")) return native_match();
    if(!strcmp(key,"with")) return native_with();
    if(!strcmp(key,"try")) return native_try();
    if(!strcmp(key,"if")) {
        optional_present_proof=*proof;
        *proof=(Span){0};
        return flow_if();
    }
    if(!strcmp(key,"break")) { expect("break"); fputs("break;\n",out); return 1; }
    if(!strcmp(key,"continue")) {
        if(!loop_depth) abort();
        expect("continue");
        loop_continues[loop_depth-1]=1;
        fputs("continue;\n",out);
        return 1;
    }
    if(!strcmp(key,"simple")) { native_simple(); return 0; }
    if(!strcmp(key,"unsupported")) error("種子迴圈不支援此陳述");
    return_site=last_emitted_site;
    expect("return");
    if(!strcmp(key,"record")) { term("result"); end_return(); }
    else if(!strcmp(key,"none")) { fputs("return ",out); none_value(); fputs(";\n",out); }
    else if(!strcmp(key,"optional")) {
        fputs("{\n",out); optional_value(optional_result,OPTIONAL_RETURN);
        fputs("return move_node(&candidate); }\n",out);
    } else if(!strcmp(key,"collection")) {
        fputs("return ",out);
        if(at_collection_call()) collection_call(collection_result);
        else node_move(name(),collection_result);
        fputs(";\n",out);
    } else if(!strcmp(key,"integer")) {
        fputs("{\n",out);
        if(!compound_return()) native_sum(0);
        fputs("return operand_0; }\n",out);
    } else abort();
    return 1;
}

#ifdef VOILES_FLOW
#include "seed_runtime.h"
extern int64_t voiles_flow_entry(SeedMachine *);
static int64_t flow_host(void *context,const char *op,const char *key) {
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"flow_action")) {
        if(!strcmp(key,"clear")) { *(Span *)context=(Span){0}; return 0; }
        return flow_action(context,key);
    }
    if(strcmp(op,"flow_fact")) abort();
    if(!strcmp(key,"proof")) return ((Span *)context)->n!=0;
    if(!strcmp(key,"loop")) return loop_depth!=0;
    if(!strcmp(key,"record")) return returned_record!=NULL;
    if(!strcmp(key,"none")) return none_result;
    if(!strcmp(key,"optional")) return optional_result!=0;
    if(!strcmp(key,"collection")) return collection_result!=0;
    if(!strcmp(key,"bool")) return seed_returns_bool;
    if(!strcmp(key,"decimal")) return decimal_result;
    if(!strcmp(key,"text")) return text_result;
    if(!strcmp(key,"bool_binding")) return at_bool_binding();
    if(!strcmp(key,"statement")) return at_native_statement();
    abort();
}
static int flow_sequence(Span proof) {
    SeedMachine machine={.context=&proof,.host=flow_host};
    int resume=0;
    int64_t result=run_source_unit(voiles_flow_entry,machine,&resume,2);
    if(result!=0 && result!=1) abort();
    return (int)result;
}
#else
static int flow_sequence(Span proof) {
    while(!at("}")) {
        flow_action(&proof,"site");
        if(at("if")) {
            if(flow_action(&proof,"if") && at("}")) return 1;
            continue;
        }
        const char *key="unsupported";
        if(at("match")) key="match";
        else if(at("with")) key="with";
        else if(at("try")) key="try";
        else if(loop_depth && at("break")) key="break";
        else if(loop_depth && at("continue")) key="continue";
        else if(at("return")) {
            if(returned_record) key="record";
            else if(none_result) key="none";
            else if(optional_result) key="optional";
            else if(collection_result) key="collection";
            else if(!seed_returns_bool && !decimal_result && !text_result) key="integer";
        } else if(at("var") || at("const") || at_bool_binding() || at_native_statement()) key="simple";
        if(flow_action(&proof,key)) return 1;
    }
    return 0;
}
#endif
