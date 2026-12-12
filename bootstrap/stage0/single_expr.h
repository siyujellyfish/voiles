#ifdef VOILES_SINGLE_EXPR
#include "seed_runtime.h"
extern int64_t voiles_single_expr_entry(SeedMachine *);
typedef struct { int64_t value; const char *site; int known, type; } ConstantTerm;
typedef struct { const char *mode; ConstantTerm terms[192]; size_t count; } SingleExpression;

static int64_t single_operation(void *context,const char *op,const char *arg) {
    SingleExpression *e=context;
    if(!strcmp(op,"single_mode")) return !strcmp(e->mode,arg);
    if(!strcmp(op,"single_take")) {
        const char *saved=cursor;
        if(take(arg)) return 1;
        cursor=saved;
        return 0;
    }
    if(!strcmp(op,"single_atom")) {
        space();
        if(e->count>=192) error("運算式巢狀過深");
        ConstantTerm term={.site=cursor};
        if(digit(*cursor)) { term.value=(int64_t)unsigned_literal(); term.known=1; term.type=1; }
        else if(take("true") || take("false")) term.type=2;
        else if(first(*cursor) && !keyword(peek_word())) {
            Span n=name();
            if(starts("(")) {
                expect("("); space();
                if(!take(")")) error("語法錯誤: 首版零引數函式呼叫必須為空引數列表");
            } else term.type=bool_name(n) ? 2 : contains(&locals,n) ? 1 : 0;
        } else return 0;
        e->terms[e->count++]=term;
        return 1;
    }
    if(!strcmp(op,"single_reduce")) {
        if(e->count<2) abort();
        ConstantTerm rhs=e->terms[--e->count], *lhs=&e->terms[e->count-1];
        lhs->type=1;
        lhs->known=lhs->known && rhs.known;
        if(lhs->known && (*arg=='+' ? __builtin_add_overflow(lhs->value,rhs.value,&lhs->value)
                                    : __builtin_sub_overflow(lhs->value,rhs.value,&lhs->value))) {
            cursor=lhs->site;
            error("靜態錯誤: 已確定的整數運算超出有號 64 位元範圍");
        }
        return 1;
    }
    if(!strcmp(op,"single_type")) {
        if(!strcmp(arg,"result")) return seed_returns_bool ? 2 : 1;
        if(!strcmp(arg,"top")) return e->count ? e->terms[e->count-1].type : 0;
        if(!strcmp(arg,"left") && e->count>=2) return e->terms[e->count-2].type;
        abort();
    }
    if(!strcmp(op,"single_error")) {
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
        if(!strcmp(arg,"return")) { --cursor; error("語法錯誤: 語句之間必須以換行分隔"); }
        if(!strcmp(arg,"condition")) { space(); error("語法錯誤: if 與 else if 條件缺少右圓括號"); }
        error(!strcmp(e->mode,"assign") ? "語法錯誤: 首版 var 賦值只接受同型別常值或合法具名變數" :
                                         "語法錯誤: 首版宣告初始化僅接受相符型別常值或合法具名變數");
    }
    abort();
}
#endif

static inline void single_expression(const char *mode) {
#ifdef VOILES_SINGLE_EXPR
    if(single_source_io) {
        const char *saved=cursor;
        SingleExpression e={.mode=mode};
        SeedMachine machine={.context=&e,.host=single_operation};
        (void)voiles_single_expr_entry(&machine);
        cursor=saved;
    }
#else
    (void)mode;
#endif
}
