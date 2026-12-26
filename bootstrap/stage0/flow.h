/* 公開模組沿用 scalar_flow::branch_block 的退出規則。只在整條語句
   完成後檢查，else if 中的一段返回不代表外層各臂都已退出。 */
static int checked_flow_exit(int closed) {
    if(closed && public_cli && !single_source_io && !host_imported) {
        space();
        if(*cursor && !at("}")) {
            finish_declaration();
            error("靜態錯誤: 控制轉移後不可再有語句");
        }
    }
    return closed;
}

/* 每個區塊獨立保存 Optional 證明，僅交給首個緊鄰的 if。 */
static int flow_action(Span *proof,const char *key) {
    if(!strcmp(key,"site")) {
        statement_site();
#ifndef VOILES_FLOW
        if(!at("if")) *proof=(Span){0};
#endif
        return 0;
    }
    if(!strcmp(key,"match")) return checked_flow_exit(native_match());
    if(!strcmp(key,"with")) return checked_flow_exit(native_with());
    if(!strcmp(key,"try")) return checked_flow_exit(native_try());
    if(!strcmp(key,"if")) {
        optional_present_proof=*proof;
        *proof=(Span){0};
        return checked_flow_exit(flow_if());
    }
    if(!strcmp(key,"break")) { expect("break"); fputs("break;\n",out); return checked_flow_exit(1); }
    if(!strcmp(key,"continue")) {
        if(!loop_depth) abort();
        expect("continue");
        loop_continues[loop_depth-1]=1;
        fputs("continue;\n",out);
        return checked_flow_exit(1);
    }
    if(!strcmp(key,"simple")) { native_simple(); return 0; }
    if(!strcmp(key,"typed_return") && public_cli && !single_source_io && !host_imported) {
        return_site=last_emitted_site;
        expect("return");
        fputs("{\n",out);
        if(seed_returns_bool) boolean_result();
        else {
            /* 只結清返回運算式本身移交的外層字串，先前未回填的義務仍在。 */
            size_t pending=scope_base[nesting-1].pending_text;
            term("result");
            if(scope_base[nesting-1].pending_text>pending) finish_text_move();
        }
        end_return();
        fputs("}\n",out);
        return 1;
    }
    if(!strcmp(key,"unsupported") || !strcmp(key,"typed_return")) error("種子迴圈不支援此陳述");
#ifdef VOILES_FLOW
    if(!strcmp(key,"return")) { return_site=last_emitted_site; expect("return"); }
    else if(!strcmp(key,"record")) { term("result"); end_return(); }
    else if(!strcmp(key,"none_call")) emit_none_call();
    else if(!strcmp(key,"require_none")) value_failure("需要 none 返回值");
    else if(!strcmp(key,"end_none")) error("none 返回後需要結束區塊");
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
#include "seed_machine.h"
extern int64_t voiles_flow_entry(SeedMachine *);
typedef struct { Span proof; const char *slot; size_t record; } FlowFrame;
static int64_t flow_host(void *context,const char *op,const char *key) {
    FlowFrame *f=context;
    if(!strcmp(op,"emit")) { fputs(key,out); return 0; }
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"scan_take")) return take(key);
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
    if(!strcmp(key,"condition")) return condition_site!=NULL;
    if(!strcmp(key,"left") || !strcmp(key,"right")) return !strcmp(f->slot,key);
    if(!strcmp(key,"none_call")) return at_none_call();
    if(!strcmp(key,"element")) return element!=0;
    if(!strcmp(key,"program")) return program_diagnostics;
    if(!strcmp(key,"single")) return single_source_io;
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"collection_call")) return at_collection_call();
    if(!strcmp(key,"proof")) return f->proof.n!=0;
    if(!strcmp(key,"loop")) return loop_depth!=0;
    if(!strcmp(key,"bool_binding")) return at_bool_binding();
    if(!strcmp(key,"statement")) return at_native_statement();
    return result_fact(key);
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
            else if(seed_returns_bool || text_result) key="typed_return";
            else if(!decimal_result) key="integer";
        } else if(at("var") || at("const") || at_bool_binding() || at_native_statement()) key="simple";
        if(flow_action(&proof,key)) return 1;
    }
    return 0;
}
#endif
