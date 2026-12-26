static Names text_locals;
static int uses_text;
static Names shared_text, aliases, owners, invalid_aliases;
static size_t *last_alias_read;
static size_t parsed_calls;
typedef enum { OWNER_EDIT, DIRECT_AWAIT, MODULE_EDIT } InvalidationReason;
typedef struct { SourceSpan origin; InvalidationReason reason; } Invalidation;
static Invalidation *invalidations;
static void append_invalidation(Span alias,Invalidation cause) {
    size_t capacity=invalid_aliases.capacity;
    append(&invalid_aliases,alias);
    if(invalid_aliases.capacity!=capacity) {
        Invalidation *next=realloc(invalidations,invalid_aliases.capacity*sizeof *next);
        if(!next) error("記憶體不足");
        invalidations=next;
    }
    invalidations[invalid_aliases.count-1]=cause;
}
static void expire_text_alias(Span alias,InvalidationReason reason) {
    append_invalidation(alias,(Invalidation){diagnostic.origin,reason});
}

static void report_expired_alias(size_t index,const char *reason) {
    Invalidation invalid=invalidations[index];
    statement_error((DiagnosticSite){.origin=invalid.origin},
                    invalid.reason==MODULE_EDIT ? "靜態錯誤: 模組持有者仍有有效借用" :
                    invalid.reason==DIRECT_AWAIT ? "靜態錯誤: VB15-01-A：有效借用不得跨直接 await" :
                    "靜態錯誤: 區域字串仍有有效借用");
    error(reason);
}
static int writable_slot(size_t index);
/* 保護臂可能在回填之前故障。最內層 try 的入口涵蓋所有外層宣告。 */
static size_t protected_text_floor;
static int outer_text_slot(size_t id) {
    return nesting>1 && id<scope_base[nesting-1].ints;
}
static int text_moved_on_entry(size_t id) {
    return node_moved_at(locals.items[id],scope_base[nesting-1].node_moves);
}
static void finish_text_move(void) {
    if(!scope_base[nesting-1].pending_text) abort();
    --scope_base[nesting-1].pending_text;
}
static int loop_continues[192];
static Names multi_parameters, text_results, parameters, consuming, named_arguments;
static int text_result;
static inline void scalar_call(Span target,int boolean);
static inline void checked_call(Span target,int boolean,int awaited,int qualified);

static int returns_text(Span n) {
    size_t slot=first_name_index(&imported_aliases,n);
    if(slot!=SIZE_MAX) n=imported_function(slot);
    return contains(&text_results,n);
}

/* 預讀只識別實際呼叫，區域字串的 move 或借用不能當成函式名稱。
   限定呼叫必須查所指模組自己的匯出，不得只在全域表找到同名函式。 */
static int text_call_ahead(void) {
    const char *saved=cursor;
    Span n=peek_word();
    if(!n.n) return 0;
    cursor=n.p+n.n;
    int result=0;
    if(is_qualifier(n) && take(".")) {
        Span member=peek_word();
        if(member.n && member.p[0]!='_' && exported_index(n,&functions,member)!=SIZE_MAX) {
            cursor=member.p+member.n;
            result=at("(") && contains(&text_results,member);
        }
    } else if(at("(")) result=returns_text(n);
    cursor=saved;
    return result;
}
static unsigned result_depth;

#ifndef VOILES_BORROWS
static size_t resolve_owner(size_t id,size_t alias) {
    if(alias==SIZE_MAX) return id;
    size_t owner=declaration_index(&locals,owners.items[alias]);
    if(owner==SIZE_MAX) value_failure("借用來源已離開作用域");
    return owner;
}

static size_t owner_slot(size_t id) {
    return resolve_owner(id,declaration_index(&aliases,locals.items[id]));
}
#endif

static void invalidate_borrows(size_t id);
static size_t imported_text_slot(Span alias);
enum BorrowMode {
    INVALIDATE, SHARED_BORROW, MUTABLE_BORROW, AWAIT_BORROW, TRANSFER_TEXT,
    BORROW_SOURCE, READ_TEXT, RESTORE_TEXT, TEXT_OWNER, IMPORTED_TEXT
};
static size_t shared_text_slot(Span alias);
#ifdef VOILES_BORROWS
#include "indexed_unit.h"
extern int64_t voiles_borrow_entry(SeedMachine *);
typedef struct {
    size_t owner, next, limit, current;
    enum BorrowMode mode;
    int exclusive;
    Span name;
} BorrowVisit;

static int64_t binding_operation(BorrowVisit *visit,const char *op,const char *key) {
    size_t id=visit->owner;
    if(!strcmp(op,"borrow_write")) { fputs(key,out); return 0; }
    if(!strcmp(op,"borrow_step")) {
        if(!strcmp(key,"local")) visit->owner=local_index(visit->name);
        else if(!strcmp(key,"last_read")) last_alias_read[visit->current]=parsed_calls;
        else if(!strcmp(key,"consume")) append(&consuming,functions.items[functions.count-1]);
        else if(!strcmp(key,"invalidate")) invalidate_borrows(id);
        else if(!strcmp(key,"move")) record_node_state(locals.items[id],1);
        else if(!strcmp(key,"pending")) ++scope_base[nesting-1].pending_text;
        else if(!strcmp(key,"restored")) finish_text_move();
        else if(!strcmp(key,"slot")) fprintf(out,"%zu",id);
        else if(!strcmp(key,"restore")) record_node_state(locals.items[id],0);
        else abort();
        return 0;
    }
    if(strcmp(op,"borrow_fact")) abort();
    if(!strcmp(key,"entry")) return reading_imported_entry;
    if(!strcmp(key,"visible")) return visible_slot(visit->name)!=SIZE_MAX;
    if(!strcmp(key,"imported")) return (visit->owner=shared_text_slot(visit->name))!=SIZE_MAX;
    if(!strcmp(key,"text")) return declaration_in(&text_locals,locals.items[id]);
    if(!strcmp(key,"replace")) return diagnostic.role==VALUE_REPLACE;
    if(!strcmp(key,"moved")) return node_moved(locals.items[id]);
    if(!strcmp(key,"protected")) return id<protected_text_floor;
    if(!strcmp(key,"outer")) return outer_text_slot(id);
    if(!strcmp(key,"moved_on_entry")) return text_moved_on_entry(id);
    if(!strcmp(key,"expired")) {
        visit->current=declaration_index(&invalid_aliases,locals.items[id]);
        return visit->current!=SIZE_MAX;
    }
    if(!strcmp(key,"alias")) {
        visit->current=declaration_index(&aliases,locals.items[id]);
        return visit->current!=SIZE_MAX;
    }
    if(!strcmp(key,"live_owner")) {
        if(visit->current>=owners.count) abort();
        visit->owner=declaration_index(&locals,owners.items[visit->current]);
        return visit->owner!=SIZE_MAX;
    }
    if(!strcmp(key,"shared")) return id<shared_text.count;
    if(!strcmp(key,"parameter")) return declaration_in(&parameters,locals.items[id]);
    if(!strcmp(key,"multi_parameter")) return declaration_in(&multi_parameters,locals.items[id]);
    if(!strcmp(key,"exclusive")) return visit->exclusive;
    if(!strcmp(key,"writable")) return writable_slot(id);
    abort();
}

static int64_t borrow_operation(void *context,const char *op,const char *fact) {
    BorrowVisit *visit=context;
    if(!strcmp(op,"next_alias")) {
        if(visit->next==visit->limit) return 0;
        visit->current=visit->next++;
        return 1;
    }
    if(!strcmp(op,"borrow_fact") && !strcmp(fact,"mode")) return visit->mode;
    if(visit->mode>=TRANSFER_TEXT) return binding_operation(visit,op,fact);
    Span alias=aliases.items[visit->current];
    if(!strcmp(op,"expire_alias")) {
        expire_text_alias(alias,visit->owner<shared_text.count ? MODULE_EDIT : OWNER_EDIT);
        return 0;
    }
    if(!strcmp(op,"borrow_step") && !strcmp(fact,"expire_await")) {
        expire_text_alias(alias,DIRECT_AWAIT);
        return 0;
    }
    if(strcmp(op,"borrow_fact")) abort();
    if(!strcmp(fact,"same_owner")) return owners.items[visit->current].p==locals.items[visit->owner].p;
    if(!strcmp(fact,"in_scope")) return declaration_in(&locals,alias);
    if(!strcmp(fact,"expired")) return declaration_in(&invalid_aliases,alias);
    if(!strcmp(fact,"mutable")) return declaration_in(&mutable_slots,alias);
    if(!strcmp(fact,"linear_read")) return nesting==1 && !loop_depth &&
        last_alias_read[visit->current]!=SIZE_MAX;
    abort();
}
#endif
static int visit_borrows(size_t owner,enum BorrowMode mode) {
#ifdef VOILES_BORROWS
    BorrowVisit visit={.owner=owner,.mode=mode};
    SeedMachine machine={.context=&visit,.host=borrow_operation};
    int64_t result=run_indexed_unit(voiles_borrow_entry,machine,&visit.next,&visit.limit,aliases.count,8192);
    if(result==-1) return 1;
    if(result) abort();
#else
    for(size_t i=0;i<aliases.count;i++) {
        Span alias=aliases.items[i];
        if((mode!=AWAIT_BORROW && owners.items[i].p!=locals.items[owner].p) || !declaration_in(&locals,alias) ||
           declaration_in(&invalid_aliases,alias)) continue;
        if(mode==INVALIDATE || mode==AWAIT_BORROW)
            expire_text_alias(alias,mode==AWAIT_BORROW ? DIRECT_AWAIT : owner<shared_text.count ? MODULE_EDIT : OWNER_EDIT);
        else if(mode==MUTABLE_BORROW || declaration_in(&mutable_slots,alias)) {
            if(nesting!=1 || loop_depth || last_alias_read[i]==SIZE_MAX) return 1;
            expire_text_alias(alias,owner<shared_text.count ? MODULE_EDIT : OWNER_EDIT);
        }
    }
#endif
    return 0;
}

static void invalidate_borrows(size_t id) { (void)visit_borrows(id,INVALIDATE); }

#ifdef VOILES_BORROWS
static int run_binding(BorrowVisit *visit) {
    SeedMachine machine={.context=visit,.host=borrow_operation};
    int result=(int)voiles_borrow_entry(&machine);
    if(result==-5) value_failure("借用來源已離開作用域");
    if(result==-6) value_failure("保護區塊不可移交外層字串");
    return result;
}

static size_t owner_slot(size_t id) {
    BorrowVisit visit={.owner=id,.mode=TEXT_OWNER};
    int result=run_binding(&visit);
    if(result!=0 && result!=1) abort();
    return visit.owner;
}
#endif

static int borrow_source(size_t id,int exclusive) {
#ifdef VOILES_BORROWS
    return run_binding(&(BorrowVisit){.owner=id,.mode=BORROW_SOURCE,.exclusive=exclusive});
#else
    if(owner_slot(id)!=id || (exclusive && !writable_slot(id))) return -1;
    return 0;
#endif
}

static void reject_borrow_source(int moved) {
    if(public_cli && !host_imported)
        statement_error(diagnostic,"靜態錯誤: 字串借用需要有效且具相應權限的持有者");
    if(moved) value_failure("字串已移交");
    error("借用來源不可變或已是借用");
}

static void restore_text(size_t id) {
#ifdef VOILES_BORROWS
    if(run_binding(&(BorrowVisit){.owner=id,.mode=RESTORE_TEXT})) abort();
#else
    if(node_moved(locals.items[id])) {
        if(outer_text_slot(id) && !text_moved_on_entry(id)) finish_text_move();
        record_node_state(locals.items[id],0);
    }
#endif
}

static void transfer_text(size_t id) {
#ifdef VOILES_BORROWS
    if(run_binding(&(BorrowVisit){.owner=id,.mode=TRANSFER_TEXT})<0)
        value_failure("不可移交借用或共享字串");
#else
    if(id<protected_text_floor) value_failure("保護區塊不可移交外層字串");
    if(owner_slot(id)!=id || id<shared_text.count) value_failure("不可移交借用或共享字串");
    if(declaration_in(&parameters,locals.items[id]) || declaration_in(&multi_parameters,locals.items[id]))
        append(&consuming,functions.items[functions.count-1]);
    invalidate_borrows(id);
    if(outer_text_slot(id)) ++scope_base[nesting-1].pending_text;
    record_node_state(locals.items[id],1);
    fprintf(out,"take(&local_%zu)",id);
#endif
}

static int imported_text_filter(size_t index,void *context) {
    size_t *slot=context;
    if(!alias_exports(index,&shared_text)) return 0;
    *slot=first_name_prefix(&shared_text,imported_symbols.items[index],imported_text_count);
    return *slot!=SIZE_MAX;
}
static size_t shared_text_slot(Span alias) {
    size_t slot=SIZE_MAX;
    (void)first_name_filtered(&imported_aliases,alias,imported_aliases.count,imported_text_filter,&slot);
    return slot;
}
static size_t imported_text_slot(Span alias) {
#ifdef VOILES_BORROWS
    BorrowVisit visit={.mode=IMPORTED_TEXT,.name=alias,.owner=SIZE_MAX};
    int result=run_binding(&visit);
    if(result!=0 && result!=1) abort();
    return visit.owner;
#else
    if(!reading_imported_entry || contains(&locals,alias)) return SIZE_MAX;
    return shared_text_slot(alias);
#endif
}

static int text_name(Span n) {
    return imported_text_slot(n)!=SIZE_MAX || local_in(&text_locals,n);
}

static size_t text_source_id(Span n,int borrowing) {
#ifdef VOILES_BORROWS
    BorrowVisit visit={.mode=READ_TEXT,.name=n};
    switch(run_binding(&visit)) {
        case 0: return visit.owner;
        case -1: goto moved;
        case -2: report_expired_alias(visit.current,"借用已失效"); break;
        case -3: statement_error(diagnostic,"靜態錯誤: 替換值需要字串"); value_failure("需要字串"); break;
        case -4: value_failure("需要字串"); break;
    }
    abort();
#else
    size_t id=imported_text_slot(n);
    if(id!=SIZE_MAX) return id;
    id=local_index(n);
    if(!text_name(n)) {
        if(diagnostic.role==VALUE_REPLACE) statement_error(diagnostic,"靜態錯誤: 替換值需要字串");
        value_failure("需要字串");
    }
    if(node_moved(locals.items[id])) goto moved;
    size_t expired=declaration_index(&invalid_aliases,locals.items[id]);
    if(expired!=SIZE_MAX) report_expired_alias(expired,"借用已失效");
    size_t alias=declaration_index(&aliases,locals.items[id]);
    if(alias!=SIZE_MAX) last_alias_read[alias]=parsed_calls;
    return owner_slot(id);
#endif
moved:
    if(borrowing) reject_borrow_source(1);
    value_failure("字串已移交");
    abort();
}

static void text_conflict(void);

/* HC14-A 以宣告身分核對持有者。借用來源解析本身不讀取內容。
   同句先讀別名再讀原值必須立即拒絕。反過來或跨句使用舊別名，
   由既有失效紀錄回報第一次讀取持有者的語句。 */
static size_t text_id(Span n) {
    size_t id=text_source_id(n,0);
    if(!public_cli || single_source_io || !aliases.count || id<shared_text.count) return id;
    Span owner=locals.items[id];
    if(visible_slot(n)!=id) {
        if(!declaration_in(&borrowed_text_reads,owner)) append(&borrowed_text_reads,owner);
    } else {
        if(declaration_in(&borrowed_text_reads,owner)) text_conflict();
        invalidate_borrows(id);
    }
    return id;
}

#ifdef VOILES_TEXT_EXPRESSION
static void text_index(void);
static void text_byte_slot(size_t id);
#else
static void text_index(void) {
    expect("[");
    int negative=take("-");
    space();
    if(negative) {
        if(!digit(*cursor)) error("索引負號後需要整數常值");
        fputs("-",out);
    }
    if(digit(*cursor)) integer_literal();
    else {
        Span n=name();
        require_initialized(n);
        if(text_name(n) || decimal_name(n) || optional_int_name(n) || collection_kind(n) || local_record_type(locals.items[local_index(n)]).n)
            error("索引需要 int");
        fprintf(out,"local_%zu",local_index(n));
    }
    expect("]");
}

static void text_byte_slot(size_t id) {
    fprintf(out,"byte_at(local_%zu,",id);
    text_index();
    fputs(",",out);
    text_index();
    fputs(",SEED_SITE)",out);
}

#endif
static void text_byte(Span n) { text_byte_slot(text_id(n)); }

static int at_text_binding(void) {
    return !rust && declaration_probe()==DECL_TEXT;
}

static void native_sum(unsigned depth);

#ifdef VOILES_INTERPOLATION
#include "seed_machine.h"
extern int64_t voiles_interpolation_entry(SeedMachine *);
typedef struct { size_t slot; const char *digits; } FormatFrame;
static int64_t format_host(void *context,const char *op,const char *arg) {
    FormatFrame *f=context;
    if(!strcmp(op,"format_kind")) {
        if(!strcmp(arg,"text")) return text_name(peek_word());
        if(!strcmp(arg,"boolean")) return bool_name(peek_word());
        if(!strcmp(arg,"decimal")) return decimal_operand();
        abort();
    }
    if(!strcmp(op,"format_take")) return take(arg);
    if(!strcmp(op,"format_digit")) return digit(*cursor) ? *cursor++-'0' : -1;
    if(!strcmp(op,"expect")) { expect(arg); return 0; }
    if(!strcmp(op,"c_part")) { fputs(arg,out); return 0; }
    if(strcmp(op,"format_value")) abort();
    if(!strcmp(arg,"text")) f->slot=text_id(name());
    else if(!strcmp(arg,"slot")) fprintf(out,"%zu",f->slot);
    else if(!strcmp(arg,"boolean")) emit_bool_value();
    else if(!strcmp(arg,"decimal")) decimal_expression();
    else if(!strcmp(arg,"integer")) native_sum(0);
    else if(!strcmp(arg,"zeros")) skip_precision_zeros();
    else if(!strcmp(arg,"mark")) f->digits=cursor-1;
    else if(!strcmp(arg,"digits")) {
        if(!f->digits || cursor<=f->digits || cursor-f->digits>2) abort();
        write_span((Span){f->digits,(size_t)(cursor-f->digits)});
    } else abort();
    return 0;
}

static void interpolation(void) {
    FormatFrame frame={0};
    SeedMachine machine={.context=&frame,.host=format_host};
    switch(voiles_interpolation_entry(&machine)) {
        case 0: expect("}"); return;
        case -2: error("缺少小數位數"); break;
        case -3: error("小數位數超出範圍"); break;
        default: abort();
    }
}
#else
enum FormatKind { FORMAT_TEXT, FORMAT_BOOLEAN, FORMAT_DECIMAL, FORMAT_INTEGER };

static void format_value(enum FormatKind kind) {
    if(kind==FORMAT_TEXT) {
        size_t id=text_id(name());
        fprintf(out,"append(&buf,local_%zu->data,local_%zu->size,SEED_SITE);\n",id,id);
    } else if(kind==FORMAT_BOOLEAN) {
        fputs("if(",out); emit_bool_value();
        fputs(") append(&buf,\"true\",4,SEED_SITE); else append(&buf,\"false\",5,SEED_SITE);\n",out);
    } else if(kind==FORMAT_DECIMAL) {
        fputs("format_decimal(&buf,",out);
        decimal_expression();
    } else {
        fputs("{\n",out);
        native_sum(0);
    }
}

static void interpolation(void) {
    enum FormatKind kind=FORMAT_INTEGER;
    Span n=peek_word();
    if(text_name(n)) kind=FORMAT_TEXT;
    else if(bool_name(n)) kind=FORMAT_BOOLEAN;
    else if(decimal_operand()) kind=FORMAT_DECIMAL;
    format_value(kind);
    int spec=0;
    if(kind==FORMAT_TEXT && take(":")) expect("s");
    if(kind==FORMAT_DECIMAL) {
        spec=-1;
        if(take(":")) {
            expect(".");
            if(!digit(*cursor)) error("缺少小數位數");
            spec=0;
            while(digit(*cursor)) {
                spec=spec*10+(*cursor++-'0');
                if(spec>16) error("小數位數超出範圍");
            }
            expect("f");
        }
    }
    if(kind==FORMAT_INTEGER && take(":")) {
        spec=take("x");
        if(!spec) expect("d");
    }
    if(kind==FORMAT_DECIMAL) fprintf(out,",%d,SEED_SITE);\n",spec);
    if(kind==FORMAT_INTEGER) fprintf(out,"format_int(&buf,operand_0,%d,SEED_SITE); }\n",spec);
    expect("}");
}

#endif

#ifndef VOILES_TEXT_EXPRESSION
static int at_borrow(void) {
    const char *saved=cursor;
    Span n=peek_word();
    if(!n.n) return 0;
    cursor=n.p+n.n;
    int found=take(".") && at("borrow");
    cursor=saved;
    return found;
}

static unsigned char read_escape(void) {
    const char *escapes="nrt0\\\"";
    const char *match=*cursor ? strchr(escapes,*cursor) : NULL;
    if(!match) error("不支援的字串跳脫");
    unsigned char c=(unsigned char)"\n\r\t\0\\\""[match-escapes];
    ++cursor;
    return c;
}

#endif

static void text_conflict(void) {
    if(statement_ready((DiagnosticSite){.origin.token.p=last_emitted_site})) {
        cursor=last_emitted_site;
        error("靜態錯誤: 區域字串仍有有效借用");
    }
    error("字串借用衝突");
}

static void register_text_alias(Span n,size_t id) {
    size_t old_capacity=aliases.capacity;
    append(&aliases,n);
    if(old_capacity!=aliases.capacity) {
        size_t *next=realloc(last_alias_read,aliases.capacity*sizeof *next);
        if(!next) error("記憶體不足");
        last_alias_read=next;
    }
    /* 零次呼叫前也能讀取別名。未讀須與讀在第一個呼叫之前分開。 */
    last_alias_read[aliases.count-1]=SIZE_MAX;
    append(&owners,locals.items[id]);
}

#ifdef VOILES_TEXT_EXPRESSION
#include "text_expression.h"
#endif
/* 精簡記號保存整段字串。插值與掃描器輸出格式共用邊界檢查。 */
typedef struct { SeedToken *outer; const char *end; } StringToken;
static StringToken begin_string_token(void) {
    StringToken frame={.outer=tokens};
    if(tokens && current_token()->kind==4) {
        space();
        frame.end=source+current_token()->end;
        tokens=NULL;
    }
    return frame;
}
static void end_string_token(StringToken frame) {
    if(frame.end && cursor!=frame.end) error("字串記號跨度不符");
    tokens=frame.outer;
}

static void text_literal(int formatted) {
    StringToken frame=begin_string_token();
#ifdef VOILES_TEXT_EXPRESSION
    run_string((StringFrame){.mode=STRING_LITERAL,.formatted=formatted});
#else
    expect("\"");
    fputs("({ Builder buf __attribute__((cleanup(drop_builder)))={0};\n",out);
    unsigned count=0;
    while(*cursor && *cursor!='"') {
        unsigned char c=(unsigned char)*cursor++;
        if(c=='\n' || c=='\r') error("字串不可跨行");
        if(formatted && (c=='{' || c=='}')) {
            if(*cursor==c) ++cursor;
            else if(c=='{') {
                if(count) fprintf(out,"\",%u,SEED_SITE);\n",count);
                count=0;
                interpolation();
                continue;
            }
            else value_failure("未配對的右大括號");
        } else if(c=='\\') {
            c=read_escape();
        }
        if(!count) fputs("append(&buf,\"",out);
        fprintf(out,"\\%03o",(unsigned)c);
        if(++count==512) {
            fprintf(out,"\",%u,SEED_SITE);\n",count);
            count=0;
        }
    }
    if(count) fprintf(out,"\",%u,SEED_SITE);\n",count);
    expect("\"");
#endif
    end_string_token(frame);
#ifndef VOILES_TEXT_EXPRESSION
    fputs("finish(&buf,SEED_SITE); })",out);
#endif
}

#ifndef VOILES_TEXT_EXPRESSION
static void text_expression(void) {
    if(++result_depth>128) error("字串運算過深");
    if(standard_call_ahead()==STANDARD_TEXT) emit_standard(name());
    else if(at("\"")) text_literal(0);
    else if(at("f") && peek_word().p[1]=='"') { expect("f"); text_literal(1); }
    else {
        Span origin=name();
        if(is_qualifier(origin) && take(".")) {
            Span member=name();
            if(member.p[0]=='_' || exported_index(origin,&functions,member)==SIZE_MAX ||
               !at("(") || !contains(&text_results,member)) value_failure("需要已宣告的字串函式");
            checked_call(member,0,0,1);
        } else if(at("(")) {
            if(!returns_text(origin)) value_failure("需要已宣告的字串函式");
            scalar_call(origin,0);
        } else {
            size_t id=text_id(origin);
            if(take(".")) {
                expect("move"); expect("("); expect(")");
                transfer_text(local_index(origin));
            } else {
                fputs("({ int64_t pos=",out);
                text_index();
                if(take("=")) {
                    if(!writable_slot(local_index(origin))) error("需要可變字串");
                    if(id==local_index(origin)) invalidate_borrows(id);
                    fputs("; AUTO_TEXT replacement=",out);
                    text_expression();
                    fprintf(out,"; replace_text(&local_%zu,pos,replacement,SEED_SITE); })",id);
                } else fprintf(out,"; grapheme(local_%zu,pos,SEED_SITE); })",id);
            }
        }
    }
    --result_depth;
}

static void text_binding(void) {
    diagnostic.role=VALUE_TEXT;
    int mutable=take("var");
    if(!mutable) expect("const");
    Span n=name();
    if(!local_allowed(DECLARE_UNIQUE,n)) error("重複區域名稱");
    expect(":"); expect("str"); expect("=");
    if(mutable) append(&mutable_slots,n);
    uses_text=1;
    fprintf(out,"AUTO_TEXT local_%zu=",locals.count);
    if(standard_call_ahead()==STANDARD_TEXT) emit_standard(name());
    else if(!public_cli && take("arg")) {
        expect("("); fputs("argument(",out); integer_literal(); expect(")");
        fputs(",SEED_SITE)",out);
    } else if(!public_cli && take("read_utf8")) {
        expect("("); size_t id=text_id(name()); expect(")");
        fprintf(out,"read_text(local_%zu,SEED_SITE)",id);
    } else if(at("\"") || ((at("f") || at("t")) && peek_word().p[1]=='"')) {
        int formatted=take("f");
        if(!formatted && take("t")) {
            if(mutable) value_failure("模板結果需要 const");
            formatted=1;
        }
        text_literal(formatted);
    } else if(at_borrow()) {
        Span origin=name();
        size_t id=text_source_id(origin,1);
        expect("."); expect("borrow"); expect("("); expect(")");
        if(borrow_source(local_index(origin),mutable)<0)
            reject_borrow_source(0);
        if(visit_borrows(id,mutable ? MUTABLE_BORROW : SHARED_BORROW)) {
            text_conflict();
        }
        register_text_alias(n,id);
        fputs("NULL",out);
    } else text_expression();
    fputs(";\n",out);
    append(&locals,n); append(&text_locals,n);
}
#endif
