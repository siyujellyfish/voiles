/* Bindings are identified by declaration, so a later block can reuse a name. */
static int writable_slot(size_t index) {
    for(size_t i=0;i<mutable_slots.count;i++)
        if(mutable_slots.items[i].p==locals.items[index].p) return 1;
    return 0;
}

/* Look ahead over balanced blocks without interpreting braces in strings. */
static void skip_block(void) {
    unsigned depth=0;
    do {
        space();
        if(!*cursor) error("缺少區塊結尾");
        if(tokens && *cursor!='{' && *cursor!='}') { cursor=source+current_token()->end; continue; }
        if(*cursor=='"') {
            ++cursor;
            while(*cursor && *cursor!='"') {
                if(*cursor=='\\' && cursor[1]) ++cursor;
                ++cursor;
            }
            if(!*cursor) error("字串未結束");
        } else if(*cursor=='{') ++depth;
        else if(*cursor=='}') {
            if(!depth) error("缺少區塊");
            --depth;
            ++cursor;
            if(!depth) return;
            continue;
        }
        ++cursor;
    } while(1);
}

/* 參考前端按整個函式選擇診斷。略過字串、註解和巢狀區塊，不發射程式碼。 */
static void inspect_flow_body(void) {
    const char *saved=cursor;
    size_t depth=0;
    for(;;) {
        space();
        if(!*cursor || (*cursor=='}' && !depth)) break;
        if(*cursor=='{') { ++depth; ++cursor; continue; }
        if(*cursor=='}') { --depth; ++cursor; continue; }
        if(depth && *cursor!='"') { ++cursor; continue; }
        if(at("if") || at("try") || at("with") || at("while") || at("for")) {
            diagnostic.control_flow=1;
            break;
        }
        if(take("var") || take("const")) {
            Span n=peek_word();
            if(n.n) cursor=n.p+n.n;
            if(take(":") && (at("bool") || at("list") || at("dict") || at("Optional"))) {
                diagnostic.typed_local=1;
                break;
            }
        } else if(*cursor=='"') {
            ++cursor;
            while(*cursor && *cursor!='"') {
                if(*cursor=='\\' && cursor[1]) ++cursor;
                ++cursor;
            }
            if(*cursor) ++cursor;
        } else if(first(*cursor)) {
            while(word(*cursor)) ++cursor;
        } else ++cursor;
    }
    cursor=saved;
}

static int has_continuation(void) {
    const char *saved=cursor;
    skip_block();
    while(take("else")) skip_block();
    if(take("except")) skip_block();
    int more=!at("}");
    cursor=saved;
    return more;
}

static int delayed_declaration(void) {
    const char *saved=cursor;
    int found=0;
    if(take("var")) {
        (void)name();
        found=take(":") && (take("int") || take("bool") || take("float")) && !at("=");
    }
    cursor=saved;
    return found;
}

static void declare_delayed(void) {
    expect("var"); Span n=name(); expect(":");
    if(!local_allowed(DECLARE_UNIQUE,n)) error("重複區域名稱");
    if(take("bool")) {
        append(&bool_vars,n);
        fputs("_Bool b_",out); write_span(n); fputs(";\n",out);
    } else {
        if(take("float")) { append(&decimal_locals,n); uses_decimal=1; } else expect("int");
        fprintf(out,"int64_t local_%zu;\n",locals.count);
        append(&locals,n); append(&mutable_slots,n);
    }
    append(&uninitialized,n);
    append(&delayed_names,n); append(&delayed_sites,(Span){last_emitted_site,0});
}

/* A name stays pending if either reachable successor needs initialization. */
static void merge_pending(Names other,int other_exits,int current_exits) {
    /* 位元 1、2 分別代表保留目前與另一條可達路徑。 */
    int paths=local_rule((LocalQuery){.kind=JOIN_PATHS,.other_exits=other_exits,.current_exits=current_exits});
    if(!(paths&1)) uninitialized.count=0;
    if(paths&2) for(size_t i=0;i<other.count;i++)
        if(!contains(&uninitialized,other.items[i])) append(&uninitialized,other.items[i]);
    free(other.items);
}
static int at_native_statement(void) {
    if(rust) return 0;
    if(standard_call_ahead()==STANDARD_INT || delayed_declaration() || at_none_call()) return 1;
    if(at("match") || at("if") || at("try") || at("with")) return has_continuation();
    if(at_optional_binding() || at_collection_binding() || collection_kind(peek_word())) return 1;
    if(at("for") || at("while")) return 1;
    Span n=peek_word();
    if(imported_text_slot(n)!=SIZE_MAX) {
        const char *saved=cursor; cursor=n.p+n.n;
        int write=at("[") || (at("=") && !at("=="));
        cursor=saved;
        if(write) { space(); error("靜態錯誤: 匯入的 share 不可寫入"); }
    }
    if(!contains(&locals,n)) return 0;
    const char *saved=cursor;
    cursor=n.p+n.n;
    int found=at("[") || (at("=") && !at("=="));
    if(local_record_type(locals.items[local_index(n)]).n && take(".")) {
        (void)name();
        found=at("=") && !at("==");
    }
    cursor=saved;
    return found;
}

static void native_assignment(void) {
    Span n=name();
    size_t id=local_index(n);
    if(local_record_type(locals.items[id]).n) diagnostic.role=VALUE_MEMBER;
    if(text_name(n) && at("[")) diagnostic.role=VALUE_REPLACE;
    if(!writable_slot(id)) {
        if(single_source_io) { cursor=n.p; error("靜態錯誤: const 宣告不可再次賦值"); }
        if(public_cli && (optional_int_name(n) || declaration_in(&borrowed_nodes,locals.items[id]))) {
            cursor=n.p;
            error("靜態錯誤: 缺少可寫區域純量");
        }
        if(diagnostic.role==VALUE_MEMBER) value_failure("賦值需要可變名稱");
        if(diagnostic.role==VALUE_REPLACE) {
            if(owner_slot(id)!=id && !flow_diagnostic(diagnostic))
                statement_error(diagnostic,"靜態錯誤: 唯讀借用不可寫入");
            value_failure("賦值需要可變名稱");
        }
        statement_error(diagnostic,flow_diagnostic(diagnostic) ?
            "靜態錯誤: 缺少可寫區域純量" : "靜態錯誤: const 不可重賦值");
        error("賦值需要可變名稱");
    }
    SeedRecord *record=record_type(local_record_type(locals.items[id]));
    if(optional_int_name(n)) {
        expect("=");
        fputs("{\n",out);
        optional_node(optional_mask(n));
        restore_optional(id);
        fprintf(out,"put_node(&local_%zu,move_node(&candidate)); }\n",id);
    } else if(record) {
        record_write(id);
    } else if(text_name(n)) {
        if(at("[")) {
            size_t owner=text_id(n);
            if(owner==id) invalidate_borrows(id);
            id=owner;
            fprintf(out,"{ int64_t position=");
            text_index(); expect("=");
            fputs("; AUTO_TEXT rhs=",out);
            if(at("\"")) text_literal(0);
            else fprintf(out,"retain(local_%zu)",text_id(name()));
            fprintf(out,"; AUTO_TEXT replaced=replace_text(&local_%zu,position,rhs,SEED_SITE); (void)replaced; }\n",id);
        } else {
            expect("=");
            if(owner_slot(id)!=id) {
                statement_error(diagnostic,"靜態錯誤: 缺少可寫區域純量");
                error("不可重綁字串借用");
            }
            invalidate_borrows(id);
            fputs("{ AUTO_TEXT rhs=",out);
            text_expression();
            for(size_t i=0;i<moved_text.count;i++)
                if(moved_text.items[i].p==locals.items[id].p) moved_text.items[i]=(Span){0};
            fprintf(out,"; store(&local_%zu,take(&rhs)); }\n",id);
        }
    } else if(decimal_name(n)) {
        expect("=");
        fprintf(out,"local_%zu=",id);
        decimal_expression();
        fputs(";\n",out);
    } else {
        expect("="); single_expression("assign");
        fputs("{\n",out);
        native_sum(0);
        fprintf(out,"local_%zu=operand_0; }\n",id);
    }
    mark_initialized(n);
}

static void native_simple(void);
static int flow_block(void);
#include "native_match.h"
static unsigned handler_count, active_handler;
static void set_handler(unsigned handler) {
    active_handler=handler;
    fputs("\n#undef PROPAGATE\n",out);
    if(handler) fprintf(out,"#define PROPAGATE goto handle_%u\n",handler);
    else if(returned_record) fprintf(out,"#define PROPAGATE return (SeedRecord%zu){0}\n",(size_t)(returned_record-records));
    else fputs("#define PROPAGATE return 0\n",out);
}

static int native_try(void) {
    statement_site();
    expect("try");
    unsigned outer=active_handler, handler=++handler_count;
    fputs("{\n",out);
    set_handler(handler);
    Names entry=copy_pending();
    int body_returns=collection_scope_block(locals.count);
    Names normal=copy_pending(); restore_pending(entry);
    set_handler(outer);
    diagnostic.role=VALUE_OTHER;
    expect("except");
    Span kind=name();
    if(!is(kind,"TypeConversationError") && !is(kind,"EvaluationError")) {
        if(public_cli && !single_source_io) { space(); error("語法錯誤: 未知的例外型別"); }
        error("未知例外類別");
    }
    fprintf(out,"goto done_%u; handle_%u: { if(fault_kind!=%s) { PROPAGATE; }\n",handler,handler,
            is(kind,"EvaluationError")?"EVALUATION":"CONVERSION");
    size_t base=locals.count;
    if(take("as")) {
        Span n=name();
        if(!local_allowed(DECLARE_UNIQUE,n)) error("重複例外綁定");
        uses_text=1;
        append(&locals,n); append(&text_locals,n);
        fprintf(out,"AUTO_TEXT local_%zu=text(fault_message(),strlen(fault_message()),SEED_SITE);\n",base);
    }
    fputs("fault_site=NULL;\n",out);
    int handler_returns=collection_scope_block(base);
    merge_pending(normal,body_returns,handler_returns);
    locals.count=base;
    fprintf(out,"} done_%u: ; }\n",handler);
    return body_returns && handler_returns;
}

/* 首版縮限僅授權直接缺失比較後、緊接分支的單一裸名稱 return。
   證明不流入任意運算、函式呼叫、重新賦值或下一個陳述。 */
static Span optional_return_proof, optional_present_proof;
static int optional_return_type;
static Span flag_name, flag_value;
static const char *flag_consumer;
static int flag_present;
static int optional_flag_binding(void) {
    const char *saved=cursor;
    int mutable=take("var");
    if(!mutable && !take("const")) return 0;
    Span flag=name();
    if(!take(":") || !take("bool") || !take("=")) goto skip;
    Span value=peek_word();
    if(!optional_int_name(value)) goto skip;
    (void)name();
    int unequal=take("!=");
    if(!unequal && !take("==")) goto skip;
    if(!take("none")) goto skip;
    size_t slot=local_index(value);
    if(!readable_optional(value,0)) {
        if(public_cli && !single_source_io) { cursor=saved; error("靜態錯誤: 區域純量初值型別不符"); }
        error("Optional 已移交");
    }
    if(!local_allowed(DECLARE_UNIQUE,flag)) error("重複名稱");
    append(mutable ? &bool_vars : &bool_consts,flag);
    fputs("_Bool b_",out); write_span(flag);
    fprintf(out,"=local_%zu->tag%sMISSING;\n",slot,unequal?"!=":"==");
    flag_consumer=NULL;
    if(at("if")) {
        const char *end=cursor;
        expect("if"); expect("("); flag_consumer=cursor; cursor=end;
        flag_name=flag; flag_value=locals.items[slot]; flag_present=unequal;
    }
    return 1;
skip:
    cursor=saved; return 0;
}
static Span optional_condition(int *present) {
    if(rust || host_imported) return (Span){0};
    const char *saved=cursor;
    if(cursor==flag_consumer) {
        flag_consumer=NULL;
        int inverted=take("not");
        if(same(peek_word(),flag_name)) {
            (void)name();
            if(at(")")) { *present=flag_present!=inverted; return flag_value; }
        }
        cursor=saved;
    }
    int negate=take("not");
    if(negate && !take("(")) goto no_match;
    Span n=peek_word();
    if(!optional_int_name(n)) goto no_match;
    if(!readable_optional(n,0)) { reject_condition_type(); error("Optional 已移交"); }
    cursor=n.p+n.n;
    if(!negate && take("is")) {
        if(!same(n,optional_present_proof)) { reject_condition_type(); error("is 需要直接非缺失證明"); }
        int tag=take("int")?2:take("bool")?3:take("str")?4:take("float")?5:0;
        if(!tag || !readable_optional(n,1<<(tag-2))) {
            reject_condition_type(); error("不在 Optional 候選集合");
        }
        *present=tag;
        if(!at(")")) goto no_match;
        return locals.items[local_index(n)];
    }
    int unequal=take("!=");
    if(!unequal && !take("==")) goto no_match;
    if(!take("none")) goto no_match;
    if(negate && !take(")")) goto no_match;
    if(!at(")")) goto no_match;
    *present=unequal!=negate;
    return locals.items[local_index(n)];
no_match:
    cursor=saved;
    return (Span){0};
}

/* A direct decimal comparison consumes the non-missing proof before entering either arm. */
static int decimal_optional_comparison(Span proof) {
    if(!proof.n || optional_mask(proof)!=8 || !same(peek_word(),proof)) return 0;
    const char *saved=cursor;
    (void)name();
    if(!take("!=")) { cursor=saved; return 0; }
    space();
    if(!digit(*cursor)) { cursor=saved; return 0; }
    uses_decimal=1;
    fprintf(out,"int done=0,part=decimal_unequal(local_%zu->number,",local_index(proof));
    decimal_literal();
    fputs(");\n",out);
    return 1;
}

static int flow_branch(Names *changes);

/* 區塊已退回入口。僅保留外層宣告在出口與入口不同的狀態。 */
static void branch_changes(Names *changes,size_t end,int exits) {
    if(exits && !loop_depth) return;
    for(size_t i=node_changes.count;i<end;i++) {
        Span binding=node_changes.items[i].binding;
        size_t slot=0;
        while(slot<locals.count && locals.items[slot].p!=binding.p) ++slot;
        if(slot==locals.count) continue;
        int moved=node_moved_at(binding,end);
        if(moved==node_moved(binding)) continue;
        if(moved && (!changes || (loop_depth && slot<collection_move_floor))) error("容器移交後仍有可達路徑");
        if(changes && !exits && !declaration_in(changes,binding)) append(changes,binding);
    }
}

/* 至少一條續行路徑改變。移交取聯集，恢復持有取交集。 */
static void join_collection(Span binding,int all_changed) {
#ifdef VOILES_BORROWS
    size_t slot=0;
    while(slot<locals.count && locals.items[slot].p!=binding.p) ++slot;
    if(slot==locals.count) abort();
    CollectionAccess query={binding,slot,JOIN_COLLECTION,all_changed};
    SeedMachine machine={.context=&query,.host=collection_fact};
    if(voiles_collection_entry(&machine)!=0) error("容器分支狀態無法合流");
#else
    if(!node_moved(binding)) record_node_state(binding,1);
    else if(all_changed) record_node_state(binding,0);
#endif
}

static int flow_if(void) {
    statement_site(); condition_site=last_emitted_site;
    if_condition_start();
    fputs("{\n",out);
    int present=0;
    Span optional=optional_condition(&present);
    if(optional.n) {
        if(present>=2) fprintf(out,"int done=0,part=local_%zu->tag==%s;\n",local_index(optional),present==2?"INTEGER":present==3?"BOOLEAN":present==4?"STRING":"DECIMAL");
        else fprintf(out,"int done=0,part=local_%zu->tag%sMISSING;\n",local_index(optional),present?"!=":"==");
    } else if(!decimal_optional_comparison(optional_present_proof)) boolean_expression();
    end_condition();
    fputs("if(done || part){\n",out);
    optional_present_proof=(Span){0};
    if(optional.n && present==1) optional_present_proof=optional;
    if(optional.n && (present==2 || present==4 || (present==1 && (optional_mask(optional)==1 || optional_mask(optional)==4 || optional_mask(optional)==8)))) {
        optional_return_proof=optional;
        optional_return_type=present==2?1:present==4?4:optional_mask(optional);
    }
    Names entry=copy_pending();
    Names yes={0},no={0};
    int then_exits=flow_branch(&yes), else_exits=0;
    Names then_pending=copy_pending(); restore_pending(entry);
    if(take("else")) {
        fputs("} else {\n",out);
        if(optional.n && !present) {
            optional_present_proof=optional;
            int mask=optional_mask(optional);
            if(mask==1 || mask==4 || mask==8) { optional_return_proof=optional; optional_return_type=mask; }
        }
        if(at("if")) {
            if(present>=2) optional_present_proof=optional;
            size_t entry_moves=node_changes.count;
            else_exits=flow_if();
            size_t end_moves=node_changes.count;
            node_changes.count=entry_moves;
            branch_changes(&no,end_moves,else_exits);
        } else else_exits=flow_branch(&no);
    }
    fputs("} }\n",out);
    merge_pending(then_pending,then_exits,else_exits);
    for(size_t i=0;i<yes.count;i++)
        join_collection(yes.items[i],else_exits || declaration_in(&no,yes.items[i]));
    for(size_t i=0;i<no.count;i++)
        if(!declaration_in(&yes,no.items[i])) join_collection(no.items[i],then_exits);
    free(yes.items);
    free(no.items);
    return then_exits && else_exits;
}

static int flow_block(void) {
    return flow_branch(NULL);
}

static int flow_branch(Names *changes) {
    int exits=0;
    size_t previous_moves=moved_text.count;
    Span proof=optional_return_proof, present_proof=optional_present_proof;
    int proof_type=optional_return_type;
    optional_return_type=0;
    optional_return_proof=optional_present_proof=(Span){0};
    begin_body();
    if(proof.n && !returned_record && !none_result && !seed_returns_bool && !decimal_result && !text_result && !collection_result && !optional_result && at("return")) {
        statement_site();
        const char *saved=cursor;
        expect("return");
        Span n=peek_word();
        if(same(n,proof)) {
            cursor=n.p+n.n;
            if(proof_type==1 && at("}")) {
                fprintf(out,"return SEED_CHECK(scalar(local_%zu,SEED_SITE));\n",local_index(proof));
                exits=1;
            } else if(proof_type==4 && take("[")) {
                fprintf(out,"return SEED_CHECK(byte_at(local_%zu->text,",local_index(proof));
                integer_literal(); expect("]"); expect("[");
                fputs(",",out); integer_literal(); expect("]");
                if(!at("}")) error("字串縮限返回需結束區塊");
                fputs(",SEED_SITE));\n",out);
                exits=1;
            }
        }
        if(!exits) cursor=saved;
    }
    while(!at("}")) {
        statement_site();
        if(!at("if")) present_proof=(Span){0};
        if(at("match")) {
            if(native_match()) { exits=1; break; }
            continue;
        }
        if(at("with")) {
            if(native_with()) { exits=1; break; }
            continue;
        }
        if(at("try")) {
            if(native_try()) { exits=1; break; }
            continue;
        }
        if(at("if")) {
            optional_present_proof=present_proof;
            present_proof=(Span){0};
            if(flow_if() && at("}")) { exits=1; break; }
            continue;
        }
        if(loop_depth && (at("break") || at("continue"))) {
            if(take("break")) { exits=1; fputs("break;\n",out); }
            else { exits=1; loop_continues[loop_depth-1]=1; expect("continue"); fputs("continue;\n",out); }
            break;
        }
        if(at("return")) return_site=last_emitted_site;
        if(at("return") && returned_record) {
            expect("return"); term("result"); end_return(); exits=1; break;
        }
        if(at("return") && none_result) {
            expect("return"); fputs("return ",out); none_value(); fputs(";\n",out); exits=1; break;
        }
        if(at("return") && optional_result) {
            exits=1;
            expect("return"); fputs("{\n",out); optional_value(optional_result,OPTIONAL_RETURN);
            fputs("return move_node(&candidate); }\n",out);
            break;
        }
        if(at("return") && collection_result) {
            exits=1;
            expect("return"); fputs("return ",out);
            if(at_collection_call()) collection_call(collection_result);
            else node_move(name(),collection_result);
            fputs(";\n",out);
            break;
        }
        if(at("return") && !seed_returns_bool && !decimal_result && !text_result) {
            exits=1;
            expect("return");
            fputs("{\n",out);
            if(!compound_return()) native_sum(0);
            fputs("return operand_0; }\n",out);
            break;
        }
        if(at("var") || at("const") || at_bool_binding() || at_native_statement()) native_simple();
        else error("種子迴圈不支援此陳述");
    }
    if(moved_text.count!=previous_moves || moved_records.count!=scope_base[nesting-1].moves)
        error("迴圈不允許跨迭代移交");
    size_t expired=invalid_aliases.count;
    size_t moves=node_changes.count;
    Names remaining={0};
    Names entry=entry_pending[nesting-1];
    for(size_t i=0;i<entry.count;i++)
        if(contains(&uninitialized,entry.items[i])) append(&remaining,entry.items[i]);
    end_body(); restore_pending(remaining);
    branch_changes(changes,moves,exits);
    invalid_aliases.count=expired;
    return exits;
}

static void native_loop(void) {
    if(nesting>=191) error("迴圈巢狀過深");
    size_t base=locals.count;
    if(take("for")) {
        Span index=name();
        if(!local_allowed(DECLARE_UNIQUE,index)) error("重複索引名稱");
        expect("in");
        fputs("{ int64_t first,limit; {\n",out);
        diagnostic.role=VALUE_LOWER;
        native_sum(0); expect("..");
        diagnostic.role=VALUE_UPPER;
        fputs("first=operand_0; } {\n",out);
        native_sum(0);
        fprintf(out,"limit=operand_0; } for(int64_t local_%zu=first;local_%zu<limit;++local_%zu){\n",base,base,base);
        append(&locals,index);
    } else {
        expect("while"); expect("(");
        fputs("{ for(;;) {\n",out);
        /* 迴圈條件每輪重新求值，不把非缺失證明帶入本體。 */
        int present=0;
        Span optional=optional_condition(&present);
        if(optional.n) {
            if(present>=2) error("迴圈條件缺少 Optional 候選證明");
            fprintf(out,"int done=0,part=local_%zu->tag%sMISSING;\n",local_index(optional),present?"!=":"==");
        } else boolean_expression();
        expect(")");
        fputs("if(!(done || part)) break;\n",out);
    }
    fputs("seed_enter(s,depth);\n",out);
    size_t expired=invalid_aliases.count;
    loop_continues[loop_depth++]=0;
    Names initial=copy_pending();
    int exits=collection_scope_block(base);
    restore_pending(initial);
    --loop_depth;
    if(!exits || loop_continues[loop_depth]) {
        for(size_t i=expired;i<invalid_aliases.count;i++)
            if(declaration_in(&locals,invalid_aliases.items[i]))
                report_expired_alias(i,"迴圈下一次迭代會讀到失效的借用");
    }
    locals.count=base;
    fputs("} }\n",out);
}

static void integer_binding(void) {
    begin_local();
    native_sum(0);
    fputs("int64_t init=operand_0;\n",out);
    end_local();
}

#ifdef VOILES_STATEMENTS
#include "seed_runtime.h"
extern int64_t voiles_statements_entry(SeedMachine *);

static int64_t statement_host(void *context,const char *op,const char *key) {
    (void)context;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"statement_fact")) {
        if(!strcmp(key,"standard")) return standard_call_ahead()==STANDARD_INT;
        if(!strcmp(key,"bool")) return at_bool_binding();
        if(!strcmp(key,"collection")) return at_collection_binding();
        if(!strcmp(key,"optional")) return at_optional_binding();
        if(!strcmp(key,"none")) return at_none_call();
        if(!strcmp(key,"delayed")) return delayed_declaration();
        if(!strcmp(key,"method")) return collection_kind(peek_word())!=0;
        if(!strcmp(key,"text")) return at_text_binding();
        if(!strcmp(key,"decimal")) return at_decimal_binding();
        if(!strcmp(key,"record")) return at_record_binding();
        abort();
    }
    if(strcmp(op,"statement_action")) abort();
    if(!strcmp(key,"typed")) diagnostic.typed_local=1;
    else if(!strcmp(key,"try_flag")) return optional_flag_binding();
    else if(!strcmp(key,"standard")) { emit_standard(name()); fputs(";\n",out); }
    else if(!strcmp(key,"match")) native_match();
    else if(!strcmp(key,"none")) { diagnostic.role=VALUE_EFFECT; emit_none_call(); fputs(";\n",out); }
    else if(!strcmp(key,"delayed")) declare_delayed();
    else if(!strcmp(key,"with")) native_with();
    else if(!strcmp(key,"optional")) optional_binding();
    else if(!strcmp(key,"collection")) collection_binding();
    else if(!strcmp(key,"method")) collection_method();
    else if(!strcmp(key,"try")) native_try();
    else if(!strcmp(key,"if")) flow_if();
    else if(!strcmp(key,"loop")) native_loop();
    else if(!strcmp(key,"text")) text_binding();
    else if(!strcmp(key,"decimal")) decimal_binding();
    else if(!strcmp(key,"record")) record_binding();
    else if(!strcmp(key,"bool")) bool_binding();
    else if(!strcmp(key,"integer")) integer_binding();
    else if(!strcmp(key,"assign")) native_assignment();
    else abort();
    return 0;
}

static void native_simple_body(void) {
    SeedMachine machine={.host=statement_host};
    if(voiles_statements_entry(&machine)) error("語句解析失敗");
}
#else
static void native_simple_body(void) {
    if(standard_call_ahead()==STANDARD_INT) {
        emit_standard(name()); fputs(";\n",out); return;
    }
    if(at_bool_binding() || at_collection_binding() || at_optional_binding()) diagnostic.typed_local=1;
    if(optional_flag_binding()) return;
    if(at("match")) native_match();
    else if(at_none_call()) { diagnostic.role=VALUE_EFFECT; emit_none_call(); fputs(";\n",out); }
    else if(delayed_declaration()) declare_delayed();
    else if(at("with")) native_with();
    else if(at_optional_binding()) optional_binding();
    else if(at_collection_binding()) collection_binding();
    else if(collection_kind(peek_word())) collection_method();
    else if(at("try")) native_try();
    else if(at("if")) flow_if();
    else if(at("while") || at("for")) native_loop();
    else if(at_text_binding()) text_binding();
    else if(at_decimal_binding()) decimal_binding();
    else if(at_record_binding()) record_binding();
    else if(at_bool_binding()) bool_binding();
    else if(at("var") || at("const")) integer_binding();
    else native_assignment();
}
#endif

static void native_simple(void) {
    statement_site();
    int declaration=public_cli && (at("var") || at("const"));
    if(single_source_io) {
        single_decl_type();
        if(at("for") || at("while") || at("try") || at("with") || at("match")) {
            space(); error("語法錯誤: 首版不接受的語句或未核准語法");
        }
    }
    native_simple_body();
    if(declaration) finish_declaration();
}
