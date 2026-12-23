#ifdef VOILES_SINGLE_EXPR
#include "seed_machine.h"
extern int64_t voiles_single_expr_entry(SeedMachine *);
/* 呼叫表擴容時可能換址。堆疊只保存從 1 起算的索引，保留名稱與外層分組的不同位置。 */
typedef struct { Span name; const char *site; int role; } SingleCall;
static SingleCall *single_calls;
static size_t single_call_count, single_call_capacity;
/* 型別檢查使用整個運算元起點，常值溢位仍指向原先的數字。 */
typedef struct { int64_t value; const char *site, *literal_site; int known, type; size_t call; } ConstantTerm;
/* 整檔預讀有獨立的名稱表，不得改寫產碼所用的區域槽位或函式表。 */
typedef struct { unsigned char type, immutable; } SingleBinding;
typedef struct { Names names; SingleBinding *bindings; size_t capacity; } SingleTable;
enum SinglePhase { SINGLE_START, SINGLE_SYNTAX, SINGLE_NAMES, SINGLE_TYPES, SINGLE_FLOW };
typedef struct {
    SingleTable values, functions;
    enum SinglePhase phase;
    int result, exited;
    Names pending;
    const char *global, *failure, *reason;
} SingleSymbols;

static void single_defer(SingleSymbols *s,const char *site,const char *reason) {
    if(s->failure || s->global) abort();
    s->failure=site;
    s->reason=reason;
}

typedef struct {
    const char *mode;
    ConstantTerm terms[192];
    size_t count;
    unsigned parens;
    int unsupported, expected;
    SingleSymbols *symbols;
} SingleExpression;
typedef struct {
    SingleExpression *expression;
    unsigned groups;
    int resume, type;
    Span name, declaration;
    const char *site;
} SingleFrame;

/* 名稱以拼字查找一次。保留宣告來源及純量型別，後續不靠拼字判斷初始化。 */
static int single_resolve(SingleFrame *frame,const SingleTable *table) {
    size_t i=binding_index(&table->names,frame->name,table->names.count,BY_NAME);
    if(i==SIZE_MAX) return 0;
    frame->declaration=table->names.items[i];
    frame->type=table->bindings[i].type;
    return 1;
}
static int single_chain(SingleExpression *e,unsigned groups);

/* 與 Source::eof_range 一致。非空檔案的 End 記號使用最後一個 UTF-8 字元或 CRLF。 */
static void single_syntax_site(void) {
    if(*cursor || cursor==source) return;
    --cursor;
    if(*cursor=='\n' && cursor>source && cursor[-1]=='\r') { --cursor; return; }
    if(cursor>source && ((unsigned char)*cursor&0xc0)==0x80) --cursor;
    if(cursor>source && ((unsigned char)*cursor&0xc0)==0x80) --cursor;
    if(cursor>source && ((unsigned char)*cursor&0xc0)==0x80) --cursor;
}

static int64_t single_operation(void *context,const char *op,const char *arg) {
    SingleFrame *frame=context;
    SingleExpression *e=frame->expression;
    if(!strcmp(op,"single_mode")) {
        if(!strcmp(arg,"resume")) return frame->resume;
        if(!strcmp(arg,"file")) return e->symbols!=NULL;
        if(!strcmp(arg,"syntax")) return e->symbols && e->symbols->phase==SINGLE_SYNTAX;
        if(!strcmp(arg,"flow")) return e->symbols && e->symbols->phase==SINGLE_FLOW;
        if(!strcmp(arg,"scan")) return e->symbols && e->symbols->phase!=SINGLE_TYPES;
        if(!strcmp(arg,"group")) return frame->groups!=0;
        if(!strcmp(arg,"parens")) return e->parens!=0;
        return !strcmp(e->mode,arg);
    }
    if(!strcmp(op,"single_group")) {
        const char *open=cursor-1;
        /* 詞法器只在圓括號內略過換行，索引本身不改變分行規則。 */
        if(*open=='(') ++e->parens;
        int result=single_chain(e,frame->groups+1);
        if(*open=='(') --e->parens;
        if(result && !strcmp(e->mode,"return") && e->count) {
            ConstantTerm *top=&e->terms[e->count-1];
            top->site=open;
            if(top->call) single_calls[top->call-1].site=open;
        }
        return result;
    }
    if(!strcmp(op,"single_take")) {
        const char *saved=cursor;
        if(take(arg)) return 1;
        cursor=saved;
        return 0;
    }
    if(!strcmp(op,"single_read")) {
        if(!strcmp(arg,"space")) { space(); return 0; }
        if(!strcmp(arg,"boundary")) {
            int result=scan_source_trivia_mode(1);
            if(result<0) error("語法錯誤: 多行註解缺少結束標記");
            return result;
        }
        if(!strcmp(arg,"range")) return cursor[0]=='.' && cursor[1]=='.';
        if(!strcmp(arg,"newline")) return skip_source_trivia();
        if(!strcmp(arg,"end")) return !*cursor || *cursor=='}';
        if(!strcmp(arg,"start")) {
            space();
            if(e->count>=192) error("運算式巢狀過深");
            frame->site=cursor;
            return (unsigned char)*cursor;
        }
        if(!strcmp(arg,"symbol")) return scan_seed_symbol(NULL)!=0;
        if(!strcmp(arg,"byte")) return (unsigned char)*cursor;
        if(!strcmp(arg,"next")) return *cursor ? (unsigned char)cursor[1] : 0;
        if(!strcmp(arg,"step")) { if(!*cursor) abort(); ++cursor; return 0; }
        if(!strcmp(arg,"restore")) { if(!frame->site) abort(); cursor=frame->site; return 0; }
        if(!strncmp(arg,"span:",5)) { cursor+=strspn(cursor,arg+5); return 1; }
        if(!strcmp(arg,"name")) {
            space();
            if(!first(*cursor) || keyword(peek_word())) return 0;
            frame->name=name();
            frame->type=0;
            return 1;
        }
        if(!strcmp(arg,"bool")) return bool_name(frame->name);
        if(!strcmp(arg,"resolve_call")) return single_resolve(frame,&e->symbols->functions);
        if(!strcmp(arg,"resolve_value")) return single_resolve(frame,&e->symbols->values);
        if(!strcmp(arg,"exited")) return e->symbols->exited;
        if(!strcmp(arg,"self")) return e->symbols->global==frame->declaration.p;
        if(!strcmp(arg,"global")) return e->symbols->global!=NULL;
        if(!strcmp(arg,"failed")) return e->symbols->failure!=NULL;
        if(!strcmp(arg,"pending")) return declaration_in(&e->symbols->pending,frame->declaration);
        if(!strcmp(arg,"local")) return contains(&locals,frame->name);
        abort();
    }
    if(!strcmp(op,"single_push")) {
        if(!strcmp(arg,"unsupported")) { e->unsupported=1; return 3; }
        if(!frame->site || e->count>=192) abort();
        ConstantTerm term={.site=frame->site,.literal_site=frame->site};
        if(!strcmp(arg,"literal")) { term.value=(int64_t)unsigned_literal(); term.known=1; term.type=1; }
        else if(!strcmp(arg,"bool")) term.type=2;
        else if(!strcmp(arg,"int")) term.type=1;
        else if(!strcmp(arg,"reference") || !strcmp(arg,"call")) {
            if(e->symbols) {
                term.call=!strcmp(arg,"call") && strcmp(e->mode,"return");
                term.type=frame->type;
            } else if(!strcmp(e->mode,"return")) {
                single_calls=seed_reserve(single_calls,&single_call_capacity,single_call_count,sizeof *single_calls);
                single_calls[single_call_count]=(SingleCall){frame->name,frame->site,seed_returns_bool ? 2 : 1};
                term.call=++single_call_count;
            } else term.call=1;
        } else if(strcmp(arg,"unknown")) abort();
        /* 受限形式只查單一來源，後續運算元覆用同一格。 */
        if(strcmp(e->mode,"return")) e->count=0;
        e->terms[e->count++]=term;
        frame->site=NULL;
        return 1;
    }
    if(!strcmp(op,"single_reduce")) {
        if(e->count<2) abort();
        ConstantTerm rhs=e->terms[--e->count], *lhs=&e->terms[e->count-1];
        /* 加減結果是新的運算元，後續合併不能再次改寫內層呼叫的角色。 */
        if(lhs->call) single_calls[lhs->call-1].role=3;
        if(rhs.call) single_calls[rhs.call-1].role=4;
        lhs->call=0;
        lhs->type=1;
        if(!strcmp(arg,"unknown")) { lhs->known=0; return 1; }
        if(!lhs->known || !rhs.known) abort();
        if(!strcmp(arg,"+")) return !__builtin_add_overflow(lhs->value,rhs.value,&lhs->value);
        if(!strcmp(arg,"-")) return !__builtin_sub_overflow(lhs->value,rhs.value,&lhs->value);
        abort();
    }
    if(!strcmp(op,"single_type")) {
        if(!strcmp(arg,"unsupported")) return e->unsupported;
        if(!strcmp(arg,"binding")) return e->expected;
        if(!strcmp(arg,"call") && e->count) return e->terms[e->count-1].call!=0;
        if(!strcmp(arg,"result")) return e->symbols ? e->symbols->result : (seed_returns_bool ? 2 : 1);
        if(!strcmp(arg,"top")) return e->count ? e->terms[e->count-1].type : 0;
        if(!strcmp(arg,"known") && e->count>=2) return e->terms[e->count-2].known && e->terms[e->count-1].known;
        if(!strcmp(arg,"left") && e->count>=2) return e->terms[e->count-2].type;
        abort();
    }
    if(!strcmp(op,"single_error")) {
        if(e->symbols && e->symbols->phase==SINGLE_SYNTAX) single_syntax_site();
        if(!strcmp(arg,"missing_call") || !strcmp(arg,"missing_value")) {
            cursor=frame->name.p;
            error(!strcmp(arg,"missing_call") ? "靜態錯誤: 找不到合法的無參數函式宣告" :
                                                 "靜態錯誤: 找不到已宣告且可讀取的具名變數");
        }
        if(!strcmp(arg,"self")) {
            cursor=frame->name.p;
            error("靜態錯誤: 具名來源不存在可見宣告");
        }
        if(!strcmp(arg,"pending") || !strcmp(arg,"defer_pending")) {
            const char *reason="靜態錯誤: 變數在所有可達路徑完成初始化前不可讀取";
            if(!strcmp(arg,"pending")) { cursor=frame->name.p; error(reason); }
            single_defer(e->symbols,frame->name.p,reason);
            return 0;
        }
        if(!strcmp(arg,"separator")) error("語法錯誤: 語句之間必須以換行分隔");
        if(!strcmp(arg,"missing") || !strcmp(arg,"initial_type") || !strcmp(arg,"assign_type")) {
            if(!e->count) abort();
            cursor=e->terms[e->count-1].site;
            if(!strcmp(arg,"missing")) error("靜態錯誤: 找不到已宣告且可讀取的具名變數");
            if(!strcmp(arg,"initial_type")) error("靜態錯誤: 宣告初始化型別與明確型別不符");
            error("靜態錯誤: 賦值右值必須與宣告型別一致");
        }
        if(!strcmp(arg,"condition_form")) { space(); error("語法錯誤: 首版一般條件限 bool 常值或已綁定 bool 名稱"); }
        if(!strcmp(arg,"operand")) error("語法錯誤: 缺少合法運算元或首版未支援此運算式");
        if(!strcmp(arg,"group_close")) { space(); error("語法錯誤: 算術分組缺少右圓括號"); }
        if(!strcmp(arg,"index_close")) { error("語法錯誤: 索引缺少右中括號"); }
        if(!strcmp(arg,"method_name")) { scan_seed_symbol(NULL); space(); error("語法錯誤: 方法呼叫缺少方法名稱"); }
        if(!strcmp(arg,"method_open")) { error("語法錯誤: 方法呼叫缺少左圓括號"); }
        if(!strcmp(arg,"method_arguments")) { space(); error("語法錯誤: 目前內部語法辨識只處理無引數方法形式"); }
        if(!strcmp(arg,"arguments")) {
            space();
            error("語法錯誤: 首版零引數函式呼叫必須為空引數列表");
        }
        if(!strcmp(arg,"overflow")) {
            cursor=e->terms[e->count-1].literal_site;
            error("靜態錯誤: 已確定的整數運算超出有號 64 位元範圍");
        }
        if(!strcmp(arg,"left_type")) {
            cursor=e->terms[e->count-2].site;
            error("靜態錯誤: 整數加減左運算元必須為 int");
        }
        if(!strcmp(arg,"right_type")) {
            cursor=e->terms[e->count-1].site;
            error("靜態錯誤: 整數加減右運算元必須為 int");
        }
        if(!strcmp(arg,"condition_type") || !strcmp(arg,"return_type")) {
            cursor=e->terms[e->count-1].site;
            error(!strcmp(arg,"condition_type") ? "靜態錯誤: if 條件必須具有 bool 型別" :
                                                  "靜態錯誤: 回傳值型別與函式標註不一致");
        }
        if(!strcmp(arg,"return_form")) error("語法錯誤: 首版 return 不接受此運算式來源");
        if(!strcmp(arg,"statement")) error("語法錯誤: 首版不接受的語句或未核准語法");
        if(!strcmp(arg,"condition")) { space(); error("語法錯誤: if 與 else if 條件缺少右圓括號"); }
        if(!strcmp(arg,"assign")) error("語法錯誤: 首版 var 賦值只接受同型別常值或合法具名變數");
        if(!strcmp(arg,"initializer")) error("語法錯誤: 首版宣告初始化僅接受相符型別常值或合法具名變數");
    }
    abort();
}

/* 每對括號原本各進入 expression、atom 一層。獨立續讀時仍沿用原來的深度上限。 */
static int single_chain(SingleExpression *e,unsigned groups) {
    SingleFrame frame={.expression=e,.groups=groups};
    SeedMachine machine={.context=&frame,.host=single_operation};
    if(groups) seed_enter(&machine,2+2*groups);
    int64_t result=run_source_unit(voiles_single_expr_entry,machine,&frame.resume,2);
    if(result!=0 && result!=1) abort();
    return (int)result;
}
#endif

static inline void single_expression(const char *mode) {
#ifdef VOILES_SINGLE_EXPR
    if(single_source_io) {
        const char *saved=cursor;
        SingleExpression e={.mode=mode};
        if(!strcmp(mode,"return")) {
            /* 先核對完整語法，回到原始位置後才檢查型別及登記延後解析的呼叫。 */
            e.mode="return_form";
            (void)single_chain(&e,0);
            e.mode=mode;
            e.count=0;
            cursor=saved;
        }
        (void)single_chain(&e,0);
        cursor=saved;
    }
#else
    (void)mode;
#endif
}
