/* Bindings are identified by declaration, so a later block can reuse a name. */
static int writable_slot(size_t index) {
    return declaration_in(&mutable_slots,locals.items[index]);
}

#ifdef VOILES_FLOW_SCAN
#include "flow_scan.h"
#else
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
        if(depth && tokens) { cursor=source+current_token()->end; continue; }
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
        } else if(tokens) {
            cursor=source+current_token()->end;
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

#endif

static int delayed_declaration(void) {
    return at("var") && (declaration_probe()&DECL_DELAYED);
}

#ifdef VOILES_ASSIGNMENTS
#include "assignments.h"
#else
static void declare_delayed(void) {
#ifdef VOILES_LOCAL_HEADERS
    LocalHeader h={.kind=DECL_DELAYED};
    int kind=local_header(&h);
    Span n=h.n;
    if(kind==DECL_BOOL) {
#else
    expect("var"); Span n=name(); expect(":");
    if(!local_allowed(DECLARE_UNIQUE,n)) error("重複區域名稱");
    if(take("bool")) {
#endif
        append(&bool_vars,n);
        fputs("_Bool b_",out); write_span(n); fputs(";\n",out);
    } else {
#ifdef VOILES_LOCAL_HEADERS
        if(kind==DECL_FLOAT) { append(&decimal_locals,n); uses_decimal=1; }
#else
        if(take("float")) { append(&decimal_locals,n); uses_decimal=1; } else expect("int");
#endif
        fprintf(out,"int64_t local_%zu;\n",locals.count);
        append(&locals,n); append(&mutable_slots,n);
    }
    append(&uninitialized,n);
    append(&delayed_names,n); append(&delayed_sites,(Span){last_emitted_site,0});
}

#endif

/* 把目前的表交給續行路徑；另一條路徑取回獨立的入口快照。 */
static Names switch_pending(Names *entry) {
    Names current=uninitialized;
    uninitialized=*entry;
    *entry=(Names){0};
    return current;
}

/* A name stays pending if either reachable successor needs initialization. */
static void merge_pending(Names other,int other_exits,int current_exits) {
    join_pending(&uninitialized,&other,other_exits,current_exits);
    free(other.items);
}
#ifndef VOILES_FLOW_SCAN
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

#endif

#ifndef VOILES_ASSIGNMENTS
static void native_assignment(void) {
    Span n=name();
    size_t id=local_index(n);
    if(local_record_type(locals.items[id]).n) diagnostic.role=VALUE_MEMBER;
    if(text_name(n) && at("[")) diagnostic.role=VALUE_REPLACE;
    if(!writable_slot(id)) {
        if(single_source_io) { cursor=n.p; error("靜態錯誤: const 宣告不可再次賦值"); }
        if(program_diagnostics && (optional_int_name(n) || declaration_in(&borrowed_nodes,locals.items[id]))) {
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
#ifdef VOILES_OPTIONAL_OUTPUT
        run_candidate((CandidateFrame){.assignment=1,.target=id,.mask=optional_mask(n),.use=OPTIONAL_ITEM});
#else
        expect("=");
        fputs("{\n",out);
        optional_node(optional_mask(n));
        restore_optional(id);
        fprintf(out,"put_node(&local_%zu,move_node(&candidate)); }\n",id);
#endif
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
            diagnostic.role=VALUE_TEXT_ASSIGN;
            invalidate_borrows(id);
            fputs("{ AUTO_TEXT rhs=",out);
            text_expression();
            restore_text(id);
            fprintf(out,"; store(&local_%zu,take(&rhs)); }\n",id);
        }
    } else if(decimal_name(n)) {
        expect("=");
        fprintf(out,"local_%zu=",id);
        decimal_expression();
        fputs(";\n",out);
    } else {
        expect("="); diagnostic.role=VALUE_ASSIGN; single_expression("assign");
        fputs("{\n",out);
        native_sum(0);
        fprintf(out,"local_%zu=operand_0; }\n",id);
    }
    mark_initialized(n);
}

#endif

static void native_simple(void);
#include "native_match.h"
static unsigned handler_count, active_handler;
static void set_handler(unsigned handler) {
    active_handler=handler;
    fputs("\n#undef PROPAGATE\n",out);
    if(handler) fprintf(out,"#define PROPAGATE goto handle_%u\n",handler);
    else if(returned_record) fprintf(out,"#define PROPAGATE return (SeedRecord%zu){0}\n",(size_t)(returned_record-records));
    else fputs("#define PROPAGATE return 0\n",out);
}

/* 每個 try 各自保存入口快照，解析 except 前先還原外層處理器。 */
typedef struct {
    unsigned handler, outer;
    Names entry, normal;
    Span kind;
    size_t base;
    SourceSpan site;
} HandlerFrame;

static int handler_action(HandlerFrame *frame,const char *key) {
    if(!strcmp(key,"enter")) {
        statement_site();
        frame->site=diagnostic.origin;
        expect("try");
        frame->outer=active_handler;
        frame->handler=++handler_count;
        fputs("{\n",out);
        set_handler(frame->handler);
        return 0;
    }
    if(!strcmp(key,"snapshot")) { frame->entry=copy_pending(); return 0; }
    if(!strcmp(key,"body")) {
        size_t saved=protected_text_floor;
        protected_text_floor=locals.count;
        int exits=collection_scope_block(locals.count,(TextRestore){0});
        protected_text_floor=saved;
        return exits;
    }
    if(!strcmp(key,"keep_normal")) { frame->normal=switch_pending(&frame->entry); return 0; }
    if(!strcmp(key,"discard_normal")) { restore_pending(frame->entry); return 0; }
    if(!strcmp(key,"outer")) { set_handler(frame->outer); return 0; }
    if(!strcmp(key,"except")) {
        diagnostic.role=VALUE_OTHER;
        if(public_cli && !single_source_io && !host_imported && !at("except")) {
            space();
            error("語法錯誤: try 區塊需要具型別的 except");
        }
        expect("except");
        frame->kind=name();
        frame->base=locals.count;
        return 0;
    }
    if(!strcmp(key,"evaluation") || !strcmp(key,"conversion")) {
        fprintf(out,"goto done_%u; handle_%u: { if(fault_kind!=%s) { PROPAGATE; }\n",
                frame->handler,frame->handler,!strcmp(key,"evaluation")?"EVALUATION":"CONVERSION");
        return 0;
    }
    if(!strcmp(key,"bind")) {
        expect("as");
        Span n=name();
        if(!local_allowed(DECLARE_UNIQUE,n)) return 0;
        uses_text=1;
        append(&locals,n); append(&text_locals,n);
        fprintf(out,"AUTO_TEXT local_%zu=text(fault_message(),strlen(fault_message()),SEED_SITE);\n",frame->base);
        return 1;
    }
    if(!strcmp(key,"catch")) {
        fputs("fault_site=NULL;\n",out);
        return collection_scope_block(frame->base,
            (TextRestore){frame->site,"靜態錯誤: except 處理臂的字串移交後必須在合流前重新初始化"});
    }
    if(!strcmp(key,"use_normal")) { restore_pending(frame->normal); return 0; }
    if(!strcmp(key,"merge")) { merge_pending(frame->normal,0,0); return 0; }
    if(strcmp(key,"leave")) abort();
    locals.count=frame->base;
    fprintf(out,"} done_%u: ; }\n",frame->handler);
    return 0;
}

#ifdef VOILES_HANDLERS
#include "seed_machine.h"
extern int64_t voiles_handlers_entry(SeedMachine *);
static int64_t handler_host(void *context,const char *op,const char *key) {
    HandlerFrame *frame=context;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"handler_type")) return is(frame->kind,key);
    if(!strcmp(op,"handler_action")) return handler_action(frame,key);
    abort();
}
static int parse_handler(HandlerFrame *frame) {
    SeedMachine machine={.context=frame,.host=handler_host};
    return (int)voiles_handlers_entry(&machine);
}
#else
static int parse_handler(HandlerFrame *frame) {
    handler_action(frame,"enter");
    handler_action(frame,"snapshot");
    int normal=handler_action(frame,"body");
    handler_action(frame,normal?"discard_normal":"keep_normal");
    handler_action(frame,"outer");
    handler_action(frame,"except");
    if(is(frame->kind,"EvaluationError")) handler_action(frame,"evaluation");
    else if(is(frame->kind,"TypeConversationError")) handler_action(frame,"conversion");
    else return -1;
    if(at("as") && !handler_action(frame,"bind")) return -2;
    int caught=handler_action(frame,"catch");
    if(caught) handler_action(frame,"use_normal");
    else if(!normal) handler_action(frame,"merge");
    handler_action(frame,"leave");
    return normal && caught;
}
#endif

static int native_try(void) {
    HandlerFrame frame={0};
    int result=parse_handler(&frame);
    if(result==-1) {
        if(program_diagnostics && !single_source_io) { space(); error("語法錯誤: 未知的例外型別"); }
        error("未知例外類別");
    }
    if(result==-2) error("重複例外綁定");
    return result;
}

/* 首版縮限僅授權直接缺失比較後、緊接分支的單一裸名稱 return。
   證明不流入任意運算、函式呼叫、重新賦值或下一個陳述。 */
static Span optional_return_proof, optional_present_proof;
static int optional_return_type;
static Span flag_name, flag_value;
static const char *flag_consumer;
static int flag_present;
#ifdef VOILES_FLAG_BINDING
#include "seed_machine.h"
extern int64_t voiles_flag_binding_entry(SeedMachine *);
typedef struct { Span flag, value; size_t slot; const char *end; } FlagBinding;
static int64_t flag_host(void *context,const char *op,const char *key) {
    FlagBinding *b=context;
    if(!strcmp(op,"decl_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"flag_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"flag_step")) abort();
    if(!strcmp(key,"name")) { b->flag=name(); return 1; }
    if(!strcmp(key,"source")) {
        if(!optional_int_name(peek_word())) return 0;
        b->value=name();
        return 1;
    }
    if(!strcmp(key,"readable")) {
        b->slot=local_index(b->value);
        return readable_optional(b->value,0);
    }
    if(!strcmp(key,"unique")) return local_allowed(DECLARE_UNIQUE,b->flag);
    if(!strcmp(key,"variable")) append(&bool_vars,b->flag);
    else if(!strcmp(key,"constant")) append(&bool_consts,b->flag);
    else if(!strcmp(key,"symbol")) write_span(b->flag);
    else if(!strcmp(key,"slot")) fprintf(out,"%zu",b->slot);
    else if(!strcmp(key,"end")) { b->end=cursor; flag_consumer=NULL; }
    else if(!strcmp(key,"present") || !strcmp(key,"missing")) {
        flag_consumer=cursor;
        flag_name=b->flag;
        flag_value=locals.items[b->slot];
        flag_present=!strcmp(key,"present");
    } else abort();
    return 0;
}
#endif
static int optional_flag_binding(void) {
    const char *saved=cursor;
#ifdef VOILES_FLAG_BINDING
    FlagBinding b={0};
    SeedMachine machine={.context=&b,.host=flag_host};
    int mode=(int)voiles_flag_binding_entry(&machine);
    if(!mode) goto skip;
    if(mode==-2) error("重複名稱");
    if(mode==1) {
        if(!b.end) abort();
        cursor=b.end;
        return 1;
    }
    if(mode==-1) goto moved;
    abort();
#else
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
    if(!readable_optional(value,0)) goto moved;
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
#endif
moved:
    if(program_diagnostics && !single_source_io) { cursor=saved; error("靜態錯誤: 區域純量初值型別不符"); }
    error("Optional 已移交");
skip:
    cursor=saved; return 0;
}
#ifdef VOILES_CONDITIONS
#include "seed_machine.h"
typedef struct { const char *saved; Span value; int decimal; } ConditionFrame;
extern int64_t voiles_conditions_entry(SeedMachine *);
static int64_t condition_host(void *context,const char *op,const char *key) {
    ConditionFrame *frame=context;
    if(!strcmp(op,"optional_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"condition_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"condition_fact")) abort();
    if(!strcmp(key,"decimal")) return frame->decimal;
    if(!strcmp(key,"mask")) return optional_mask(frame->value);
    if(!strcmp(key,"matches")) {
        if(!same(peek_word(),frame->value)) return 0;
        (void)name();
        return 1;
    }
    if(!strcmp(key,"digit")) { space(); return digit(*cursor); }
    if(!strcmp(key,"slot")) { fprintf(out,"%zu",local_index(frame->value)); return 0; }
    if(!strcmp(key,"literal")) { uses_decimal=1; decimal_literal(); return 0; }
    if(!strcmp(key,"flag")) {
        if(cursor!=flag_consumer) return 0;
        flag_consumer=NULL;
        return 1;
    }
    if(!strcmp(key,"alias")) {
        if(!same(peek_word(),flag_name)) return 0;
        (void)name();
        frame->value=flag_value;
        return 1;
    }
    if(!strcmp(key,"present")) return flag_present;
    if(!strcmp(key,"reset")) { cursor=frame->saved; return 1; }
    if(!strcmp(key,"optional")) {
        frame->value=peek_word();
        return optional_int_name(frame->value);
    }
    if(!strcmp(key,"readable")) {
        Span n=frame->value;
        if(!readable_optional(n,0)) return 0;
        cursor=n.p+n.n;
        frame->value=locals.items[local_index(n)];
        return 1;
    }
    if(!strcmp(key,"proof")) return same(frame->value,optional_present_proof);
    abort();
}
static Span optional_condition(int *present) {
    if(rust || host_imported) return (Span){0};
    ConditionFrame frame={.saved=cursor};
    SeedMachine machine={.context=&frame,.host=condition_host};
    int tag=(int)voiles_conditions_entry(&machine);
    if(tag==-2) { reject_condition_type(); error("Optional 已移交"); }
    if(tag==-3) { reject_condition_type(); error("is 需要直接非缺失證明"); }
    if(tag==-4) {
        reject_condition_type(); error("不在 Optional 候選集合");
    }
    if(tag==-1) { cursor=frame.saved; return (Span){0}; }
    if(tag<0 || tag>5) abort();
    *present=tag;
    return frame.value;
}
#else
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

#endif

/* A direct decimal comparison consumes the non-missing proof before entering either arm. */
static int decimal_optional_comparison(Span proof) {
#ifdef VOILES_CONDITIONS
    if(!proof.n) return 0;
    ConditionFrame frame={.saved=cursor,.value=proof,.decimal=1};
    SeedMachine machine={.context=&frame,.host=condition_host};
    int64_t result=voiles_conditions_entry(&machine);
    if(result==0) cursor=frame.saved;
    else if(result!=1) abort();
    return (int)result;
#else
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
#endif
}

static int flow_branch(Names *changes,TextRestore reason);

/* 區塊已退回入口。僅保留外層宣告在出口與入口不同的狀態。 */
static void branch_changes(Names *changes,size_t end,int exits) {
#ifdef VOILES_OWNERSHIP
    scan_branch_changes(changes,end,exits);
#else
    for(size_t i=node_changes.count;i<end;i++) {
        Span binding=node_changes.items[i].binding;
        size_t slot=declaration_index(&locals,binding);
        int action=ownership_rule((OwnershipQuery){.slot=slot,.end=end,.exits=exits,.tracking=changes!=NULL});
        if(action==REJECT_CHANGE) error("容器移交後仍有可達路徑");
        if(action==KEEP_CHANGE && !declaration_in(changes,binding)) append(changes,binding);
    }
#endif
}

/* 至少一條續行路徑改變。移交取聯集，恢復持有取交集。 */
static void join_collection(Span binding,int all_changed) {
#ifdef VOILES_BORROWS
    size_t slot=declaration_index(&locals,binding);
    if(slot==SIZE_MAX) abort();
    CollectionAccess query={slot,JOIN_COLLECTION,all_changed};
    SeedMachine machine={.context=&query,.host=collection_fact};
    if(voiles_collection_entry(&machine)!=0) error("容器分支狀態無法合流");
#else
    if(!node_moved(binding)) record_node_state(binding,1);
    else if(all_changed) record_node_state(binding,0);
#endif
}

static void prove_optional_return(Span n,int test,int alternative) {
    int candidate=return_candidate(test,alternative,optional_mask(n));
    if(candidate) {
        optional_return_proof=n;
        optional_return_type=candidate;
    }
}

typedef struct { Span alias; Invalidation cause; } AliasChange;
typedef struct {
    AliasChange *changes;
    size_t count, capacity, start;
    Span optional;
    int present, then_exits, else_exits;
    Names yes, no, entry_pending, then_pending;
    size_t entry_moves, next, limit;
    int pass;
    TextRestore reason;
} BranchFrame;

/* 兩臂從同一組借用出發。保留來源順序，合流時只取每個外層別名的第一個失效點。 */
static void save_alias(BranchFrame *b,size_t i) {
    if(b->count==b->capacity) {
        if(b->capacity>SIZE_MAX/2/sizeof(AliasChange)) error("借用狀態表過大");
        size_t capacity=b->capacity ? b->capacity*2 : 8;
        AliasChange *next=realloc(b->changes,capacity*sizeof *next);
        if(!next) error("記憶體不足");
        b->changes=next;
        b->capacity=capacity;
    }
    b->changes[b->count++]=(AliasChange){invalid_aliases.items[i],invalidations[i]};
}
static void apply_alias(BranchFrame *b,size_t i) {
    AliasChange change=b->changes[i];
    append_invalidation(change.alias,change.cause);
}
#ifndef VOILES_BRANCHES
static void collect_aliases(BranchFrame *b) {
    for(size_t i=b->start;i<invalid_aliases.count;i++)
        if(declaration_in(&locals,invalid_aliases.items[i])) save_alias(b,i);
}
static void merge_aliases(BranchFrame *b) {
    for(size_t i=0;i<b->count;i++)
        if(!declaration_in(&invalid_aliases,b->changes[i].alias)) apply_alias(b,i);
    free(b->changes);
}
#endif

static int flow_if(void);
#ifdef VOILES_BRANCHES
enum { SAVE_ALIASES=1, APPLY_ALIASES, JOIN_LEFT, JOIN_RIGHT };
static void branch_pass(BranchFrame *b,int mode,size_t start,size_t end);
#endif

static int branch_action(BranchFrame *b,const char *key) {
    if(!strcmp(key,"snapshot")) {
        b->reason=(TextRestore){diagnostic.origin,"靜態錯誤: if 各分支的字串移交後必須在合流前重新初始化"};
        b->entry_pending=copy_pending();
        b->start=invalid_aliases.count;
        return 0;
    }
    if(!strcmp(key,"then")) return b->then_exits=flow_branch(&b->yes,b->reason);
    if(!strcmp(key,"switch_arm")) {
        b->then_pending=switch_pending(&b->entry_pending);
        return 0;
    }
    if(!strcmp(key,"else")) {
        if(!take("else")) return 0;
        fputs("} else {\n",out);
        return 1;
    }
    if(!strcmp(key,"tag")) return b->optional.n ? b->present : -1;
    if(!strcmp(key,"present")) { optional_present_proof=b->optional; return 0; }
    if(!strcmp(key,"prove")) { prove_optional_return(b->optional,b->present,1); return 0; }
    if(!strcmp(key,"mark_moves")) { b->entry_moves=node_changes.count; return 0; }
    if(!strcmp(key,"chain")) return b->else_exits=flow_if();
    if(!strcmp(key,"collect_moves")) {
        size_t end=node_changes.count;
        node_changes.count=b->entry_moves;
        branch_changes(&b->no,end,b->else_exits);
        return 0;
    }
    if(!strcmp(key,"block")) {
        b->else_exits=flow_branch(&b->no,b->reason);
        return b->else_exits;
    }
    if(!strcmp(key,"loop")) return loop_depth!=0;
#ifdef VOILES_BRANCHES
    if(!strcmp(key,"pass")) return b->pass;
    if(!strcmp(key,"keep_aliases")) { branch_pass(b,SAVE_ALIASES,b->start,invalid_aliases.count); return 0; }
    if(!strcmp(key,"merge_aliases")) {
        branch_pass(b,APPLY_ALIASES,0,b->count);
        free(b->changes); b->changes=NULL;
        return 0;
    }
    if(!strcmp(key,"join_left")) { branch_pass(b,JOIN_LEFT,0,b->yes.count); return 0; }
    if(!strcmp(key,"join_right")) { branch_pass(b,JOIN_RIGHT,0,b->no.count); return 0; }
    if(!strcmp(key,"left_exits")) return b->then_exits;
    if(!strcmp(key,"right_exits")) return b->else_exits;
    if(!strcmp(key,"next")) {
        if(b->next==b->limit) return 0;
        ++b->next;
        return 1;
    }
    if(!strcmp(key,"outer_alias")) return declaration_in(&locals,invalid_aliases.items[b->next-1]);
    if(!strcmp(key,"save_alias")) { save_alias(b,b->next-1); return 0; }
    if(!strcmp(key,"expired_alias")) return declaration_in(&invalid_aliases,b->changes[b->next-1].alias);
    if(!strcmp(key,"apply_alias")) { apply_alias(b,b->next-1); return 0; }
    if(b->pass==JOIN_LEFT || b->pass==JOIN_RIGHT) {
        int left=b->pass==JOIN_LEFT;
        Span binding=(left ? b->yes : b->no).items[b->next-1];
        if(!strcmp(key,"in_other")) return declaration_in(left ? &b->no : &b->yes,binding);
        if(!strcmp(key,"all")) join_collection(binding,1);
        else if(!strcmp(key,"some")) join_collection(binding,0);
        else abort();
        return 0;
    }
#endif
    if(!strcmp(key,"reset_aliases")) { invalid_aliases.count=b->start; return 0; }
    if(!strcmp(key,"merge_pending")) {
        fputs("} }\n",out);
        merge_pending(b->then_pending,b->then_exits,b->else_exits);
        return 0;
    }
    abort();
}

#ifdef VOILES_BRANCHES
#include "indexed_unit.h"
extern int64_t voiles_branches_entry(SeedMachine *);
static int64_t branch_host(void *context,const char *op,const char *key) {
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"branch_action")) return branch_action(context,key);
    abort();
}
/* 分段只限制巡覽游標，保留完整的兩臂與各自的退出狀態。 */
static void branch_pass(BranchFrame *b,int mode,size_t start,size_t end) {
    b->next=start;
    b->pass=mode;
    SeedMachine machine={.context=b,.host=branch_host};
    if(run_indexed_unit(voiles_branches_entry,machine,&b->next,&b->limit,end,8192)) abort();
    b->pass=0;
}
static int parse_branches(BranchFrame *b) {
    SeedMachine machine={.context=b,.host=branch_host};
    return voiles_branches_entry(&machine)!=0;
}
#else
static int parse_branches(BranchFrame *b) {
    branch_action(b,"snapshot");
    branch_action(b,"then");
    branch_action(b,"switch_arm");
    if(!b->then_exits || loop_depth) collect_aliases(b);
    invalid_aliases.count=b->start;
    if(branch_action(b,"else")) {
        if(b->optional.n && !b->present) {
            optional_present_proof=b->optional;
            prove_optional_return(b->optional,b->present,1);
        }
        int chain=at("if");
        if(chain && b->present>=2) optional_present_proof=b->optional;
        if(chain) {
            branch_action(b,"mark_moves");
            branch_action(b,"chain");
            branch_action(b,"collect_moves");
        } else branch_action(b,"block");
        if(!b->else_exits || loop_depth) collect_aliases(b);
        invalid_aliases.count=b->start;
    }
    merge_aliases(b);
    branch_action(b,"merge_pending");
    for(size_t i=0;i<b->yes.count;i++)
        join_collection(b->yes.items[i],b->else_exits || declaration_in(&b->no,b->yes.items[i]));
    for(size_t i=0;i<b->no.count;i++)
        if(!declaration_in(&b->yes,b->no.items[i])) join_collection(b->no.items[i],b->then_exits);
    return b->then_exits && b->else_exits;
}
#endif

#ifndef VOILES_BRANCH_BODY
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
    if(optional.n) prove_optional_return(optional,present,0);
    BranchFrame frame={.optional=optional,.present=present};
    int exits=parse_branches(&frame);
    free(frame.yes.items);
    free(frame.no.items);
    return exits;
}

#endif

/* 最終 if 不經 at_native_statement。只有緊鄰的 Optional 旗標才改由
   flow_if 處理，沿用它對正反兩臂及 not 的縮限檢查。 */
static inline int final_flag_if(void) {
    if(!public_cli || single_source_io || host_imported || rust || !flag_consumer || !at("if")) return 0;
    const char *start=cursor;
    expect("if"); expect("(");
    int adjacent=cursor==flag_consumer;
    cursor=start;
    if(!adjacent) return 0;
    if(!flow_if()) error("條件分支缺少返回值");
    return 1;
}

static int flow_block(TextRestore reason) {
    return flow_branch(NULL,reason);
}

#include "flow.h"

#ifdef VOILES_BRANCH_BODY
#include "branch_body.h"
#else
static int flow_branch(Names *changes,TextRestore reason) {
    int exits=0;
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
    if(!exits) exits=flow_sequence(present_proof);
    if(restricted_moves!=scope_base[nesting-1].moves || scope_base[nesting-1].pending_text!=0)
        reject_unrestored(reason);
    size_t expired=invalid_aliases.count;
    size_t moves=node_changes.count;
    Names remaining=pending_after_scope(&entry_pending[nesting-1]);
    end_body(); restore_pending(remaining);
    branch_changes(changes,moves,exits);
    invalid_aliases.count=expired;
    return exits;
}

#endif

typedef struct {
    size_t base, expired, limit;
    Span index, optional;
    Names entry;
    int present, scan;
    TextRestore reason;
} LoopFrame;

static int loop_action(LoopFrame *frame,const char *key) {
    size_t base=frame->base;
    if(!strcmp(key,"depth")) return (int)nesting;
    if(!strcmp(key,"index")) {
        expect("for");
        frame->index=name();
        return local_allowed(DECLARE_UNIQUE,frame->index);
    }
    if(!strcmp(key,"lower")) {
        expect("in");
        fputs("{ int64_t first,limit; {\n",out);
        diagnostic.role=VALUE_LOWER;
        native_sum(0); expect("..");
    } else if(!strcmp(key,"upper")) {
        diagnostic.role=VALUE_UPPER;
        fputs("first=operand_0; } {\n",out);
        native_sum(0);
        fprintf(out,"limit=operand_0; } for(int64_t local_%zu=first;local_%zu<limit;++local_%zu){\n",base,base,base);
        append(&locals,frame->index);
    } else if(!strcmp(key,"condition")) {
        frame->reason=(TextRestore){diagnostic.origin,"靜態錯誤: while 每輪的字串移交後必須在離開本體前重新初始化"};
        expect("while"); expect("(");
        fputs("{ for(;;) {\n",out);
        frame->optional=optional_condition(&frame->present);
        return frame->optional.n ? frame->present : -1;
    } else if(!strcmp(key,"optional") || !strcmp(key,"boolean")) {
        if(!strcmp(key,"optional"))
            fprintf(out,"int done=0,part=local_%zu->tag%sMISSING;\n",local_index(frame->optional),frame->present?"!=":"==");
        else boolean_expression();
        expect(")");
        fputs("if(!(done || part)) break;\n",out);
    } else if(!strcmp(key,"enter")) {
        fputs("seed_enter(s,depth);\n",out);
        frame->expired=invalid_aliases.count;
        loop_continues[loop_depth++]=0;
        frame->entry=copy_pending();
    } else if(!strcmp(key,"body")) return collection_scope_block(base,frame->reason);
    else if(!strcmp(key,"leave")) {
        restore_pending(frame->entry);
        --loop_depth;
    } else if(!strcmp(key,"continues")) return loop_continues[loop_depth];
    else if(!strcmp(key,"scan")) return frame->scan;
    else if(!strcmp(key,"next")) {
        if(frame->expired>=frame->limit) return 0;
        ++frame->expired;
        return 1;
    } else if(!strcmp(key,"visible"))
        return declaration_in(&locals,invalid_aliases.items[frame->expired-1]);
    else abort();
    return 0;
}

#ifdef VOILES_LOOPS
#include "indexed_unit.h"
extern int64_t voiles_loops_entry(SeedMachine *);
static int64_t loop_host(void *context,const char *op,const char *key) {
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"loop_action")) return loop_action(context,key);
    abort();
}
static int parse_loop(LoopFrame *frame) {
    SeedMachine machine={.context=frame,.host=loop_host};
    int64_t result=voiles_loops_entry(&machine);
    if(result!=1) return (int)result;
    frame->scan=1;
    return (int)run_indexed_unit(voiles_loops_entry,machine,&frame->expired,&frame->limit,invalid_aliases.count,8192);
}
#else
static int parse_loop(LoopFrame *frame) {
    if(nesting>=191) return -1;
    if(at("for")) {
        if(!loop_action(frame,"index")) return -2;
        loop_action(frame,"lower");
        loop_action(frame,"upper");
    } else {
        int test=loop_action(frame,"condition");
        if(test>1) return -3;
        loop_action(frame,test>=0?"optional":"boolean");
    }
    loop_action(frame,"enter");
    int exits=loop_action(frame,"body");
    loop_action(frame,"leave");
    if(!exits || loop_continues[loop_depth]) {
        frame->limit=invalid_aliases.count;
        while(loop_action(frame,"next"))
            if(loop_action(frame,"visible")) return -4;
    }
    return 0;
}
#endif

static void native_loop(void) {
    LoopFrame frame={.base=locals.count};
    int status=parse_loop(&frame);
    if(status==-1) error("迴圈巢狀過深");
    if(status==-2) error("重複索引名稱");
    if(status==-3) error("迴圈條件缺少 Optional 候選證明");
    if(status==-4) report_expired_alias(frame.expired-1,"迴圈下一次迭代會讀到失效的借用");
    locals.count=frame.base;
    fputs("} }\n",out);
}

static void integer_binding(void) {
    begin_local();
    diagnostic.role=VALUE_SCALAR;
    native_sum(0);
    fputs("int64_t init=operand_0;\n",out);
    end_local();
}

#ifdef VOILES_STATEMENTS
#include "seed_machine.h"
extern int64_t voiles_statements_entry(SeedMachine *);

static int64_t statement_host(void *context,const char *op,const char *key) {
    int *probe=context;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"statement_fact")) {
        if(!strcmp(key,"standard")) return standard_call_ahead()==STANDARD_INT;
        /* 同一語句的探測結果僅在分派期間有效，巢狀語句使用自己的機器。 */
        if(*probe<0) *probe=declaration_probe();
        int kind=*probe&DECL_TYPE_MASK;
        if(!strcmp(key,"bool")) return kind==DECL_BOOL;
        if(!strcmp(key,"collection")) return kind==DECL_CONTAINER;
        if(!strcmp(key,"optional")) return !rust && !host_imported && kind==DECL_OPTIONAL;
        if(!strcmp(key,"none")) return at_none_call();
        if(!strcmp(key,"delayed")) return (*probe&DECL_DELAYED)!=0;
        if(!strcmp(key,"method")) return collection_kind(peek_word())!=0;
        if(!strcmp(key,"text")) return !rust && kind==DECL_TEXT;
        if(!strcmp(key,"decimal")) return !rust && kind==DECL_FLOAT;
        if(!strcmp(key,"record")) return at_record_binding();
        abort();
    }
    if(strcmp(op,"statement_action")) abort();
    if(!strcmp(key,"typed")) diagnostic.typed_local=1;
    else if(!strcmp(key,"try_flag")) return optional_flag_binding();
    else if(!strcmp(key,"standard")) { emit_standard(name()); fputs(";\n",out); }
    else if(!strcmp(key,"match")) checked_flow_exit(native_match());
    else if(!strcmp(key,"none")) { diagnostic.role=VALUE_EFFECT; emit_none_call(); fputs(";\n",out); }
    else if(!strcmp(key,"delayed")) declare_delayed();
    else if(!strcmp(key,"with")) checked_flow_exit(native_with());
    else if(!strcmp(key,"optional")) optional_binding();
    else if(!strcmp(key,"collection")) collection_binding();
    else if(!strcmp(key,"method")) collection_method();
    else if(!strcmp(key,"try")) checked_flow_exit(native_try());
    else if(!strcmp(key,"if")) checked_flow_exit(flow_if());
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
    int probe=-1;
    SeedMachine machine={.host=statement_host,.context=&probe};
    if(voiles_statements_entry(&machine)) error("語句解析失敗");
}
#else
static void native_simple_body(void) {
    if(standard_call_ahead()==STANDARD_INT) {
        emit_standard(name()); fputs(";\n",out); return;
    }
    if(at_bool_binding() || at_collection_binding() || at_optional_binding()) diagnostic.typed_local=1;
    if(optional_flag_binding()) return;
    if(at("match")) checked_flow_exit(native_match());
    else if(at_none_call()) { diagnostic.role=VALUE_EFFECT; emit_none_call(); fputs(";\n",out); }
    else if(delayed_declaration()) declare_delayed();
    else if(at("with")) checked_flow_exit(native_with());
    else if(at_optional_binding()) optional_binding();
    else if(at_collection_binding()) collection_binding();
    else if(collection_kind(peek_word())) collection_method();
    else if(at("try")) checked_flow_exit(native_try());
    else if(at("if")) checked_flow_exit(flow_if());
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
