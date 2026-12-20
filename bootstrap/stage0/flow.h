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
#ifdef VOILES_FLOW
    if(!strcmp(key,"return")) { return_site=last_emitted_site; expect("return"); }
    else if(!strcmp(key,"record")) { term("result"); end_return(); }
    else if(!strcmp(key,"none")) none_value();
    else if(!strcmp(key,"optional")) optional_value(optional_result,OPTIONAL_RETURN);
    else if(!strcmp(key,"call")) collection_call(collection_result);
    else if(!strcmp(key,"move")) node_move(name(),collection_result);
    else if(!strcmp(key,"compound")) return compound_return();
    else if(!strcmp(key,"sum")) native_sum(0);
    else abort();
    return 0;
#else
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
#endif
}

#ifdef VOILES_FLOW
#include "seed_runtime.h"
extern int64_t voiles_flow_entry(SeedMachine *);
typedef struct { Span proof; const char *slot; size_t record; } FlowFrame;
static int64_t flow_host(void *context,const char *op,const char *key) {
    FlowFrame *f=context;
    if(!strcmp(op,"emit")) { fputs(key,out); return 0; }
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"flow_action")) {
        if(!strcmp(key,"clear")) f->proof=(Span){0};
        else if(!strcmp(key,"slot")) fputs(f->slot,out);
        else if(!strcmp(key,"atom")) atom();
        else if(!strcmp(key,"product")) native_product(0);
        else if(!strcmp(key,"reject")) reject_condition_type();
        else if(!strcmp(key,"record_slot")) {
            diagnostic.role=VALUE_RECORD_RESULT;
            f->record=local_index(name());
        } else if(!strcmp(key,"record_move")) {
            fprintf(out,"SeedRecord%zu result=",(size_t)(returned_record-records));
            emit_record_move(f->record,returned_record);
        } else if(!strcmp(key,"text_role")) diagnostic.role=VALUE_TEXT_RESULT;
        else if(!strcmp(key,"text")) text_expression();
        else if(!strcmp(key,"decimal")) decimal_expression();
        else if(!strcmp(key,"element")) list_result();
        else return flow_action(&f->proof,key);
        return 0;
    }
    if(strcmp(op,"flow_fact")) abort();
    if(!strcmp(key,"term")) return f->slot!=NULL;
    if(!strcmp(key,"result")) return !strcmp(f->slot,"result");
    if(!strcmp(key,"condition")) return condition_site && (!strcmp(f->slot,"left") || !strcmp(f->slot,"right"));
    if(!strcmp(key,"element")) return element!=0;
    if(!strcmp(key,"program")) return program_diagnostics;
    if(!strcmp(key,"single")) return single_source_io;
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"collection_call")) return at_collection_call();
    if(!strcmp(key,"proof")) return f->proof.n!=0;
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
static inline void term(const char *local) {
    check_slot(local);
    FlowFrame frame={.slot=local};
    SeedMachine machine={.context=&frame,.host=flow_host};
    switch(voiles_flow_entry(&machine)) {
        case 0: return;
        case -1: error("結構返回後需要結束區塊"); break;
        case -2: error("Optional 返回後需要結束區塊"); break;
        case -3: error("容器返回後需要結束區塊"); break;
        case -4: error("字串返回值後需要結束區塊"); break;
        case -5: space(); error("靜態錯誤: 回傳值型別與函式標註不一致"); break;
        case -6: cursor=return_site; error("靜態錯誤: 需要已驗證的 int 返回值"); break;
        default: abort();
    }
}
static int flow_sequence(Span proof) {
    FlowFrame frame={.proof=proof};
    SeedMachine machine={.context=&frame,.host=flow_host};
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
