#ifdef VOILES_SINGLE_EXPR
#include "seed_runtime.h"
extern int64_t voiles_single_expr_entry(SeedMachine *);
typedef struct { int64_t value; const char *site; int known, type; } ConstantTerm;
typedef struct { const char *mode; ConstantTerm terms[192]; size_t count; } SingleExpression;
typedef struct { SingleExpression *expression; unsigned groups; int resume; Span name; const char *site; } SingleFrame;
static int single_chain(SingleExpression *e,unsigned groups);

static int64_t single_operation(void *context,const char *op,const char *arg) {
    SingleFrame *frame=context;
    SingleExpression *e=frame->expression;
    if(!strcmp(op,"single_mode")) {
        if(!strcmp(arg,"resume")) return frame->resume;
        if(!strcmp(arg,"group")) return frame->groups!=0;
        return !strcmp(e->mode,arg);
    }
    if(!strcmp(op,"single_group")) return single_chain(e,frame->groups+1);
    if(!strcmp(op,"single_take")) {
        const char *saved=cursor;
        if(take(arg)) return 1;
        cursor=saved;
        return 0;
    }
    if(!strcmp(op,"single_read")) {
        if(!strcmp(arg,"start")) {
            space();
            if(e->count>=192) error("運算式巢狀過深");
            frame->site=cursor;
            return (unsigned char)*cursor;
        }
        if(!strcmp(arg,"name")) {
            if(!first(*cursor) || keyword(peek_word())) return 0;
            frame->name=name();
            return 1;
        }
        if(!strcmp(arg,"bool")) return bool_name(frame->name);
        if(!strcmp(arg,"local")) return contains(&locals,frame->name);
        abort();
    }
    if(!strcmp(op,"single_push")) {
        if(!frame->site || e->count>=192) abort();
        ConstantTerm term={.site=frame->site};
        if(!strcmp(arg,"literal")) { term.value=(int64_t)unsigned_literal(); term.known=1; term.type=1; }
        else if(!strcmp(arg,"bool")) term.type=2;
        else if(!strcmp(arg,"int")) term.type=1;
        else if(strcmp(arg,"unknown")) abort();
        e->terms[e->count++]=term;
        frame->site=NULL;
        return 1;
    }
    if(!strcmp(op,"single_reduce")) {
        if(e->count<2) abort();
        ConstantTerm rhs=e->terms[--e->count], *lhs=&e->terms[e->count-1];
        lhs->type=1;
        if(!strcmp(arg,"unknown")) { lhs->known=0; return 1; }
        if(!lhs->known || !rhs.known) abort();
        if(!strcmp(arg,"+")) return !__builtin_add_overflow(lhs->value,rhs.value,&lhs->value);
        if(!strcmp(arg,"-")) return !__builtin_sub_overflow(lhs->value,rhs.value,&lhs->value);
        abort();
    }
    if(!strcmp(op,"single_type")) {
        if(!strcmp(arg,"result")) return seed_returns_bool ? 2 : 1;
        if(!strcmp(arg,"top")) return e->count ? e->terms[e->count-1].type : 0;
        if(!strcmp(arg,"known") && e->count>=2) return e->terms[e->count-2].known && e->terms[e->count-1].known;
        if(!strcmp(arg,"left") && e->count>=2) return e->terms[e->count-2].type;
        abort();
    }
    if(!strcmp(op,"single_error")) {
        if(!strcmp(arg,"arguments")) {
            space();
            error("語法錯誤: 首版零引數函式呼叫必須為空引數列表");
        }
        if(!strcmp(arg,"overflow")) {
            cursor=e->terms[e->count-1].site;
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
        if(!strcmp(arg,"return")) { --cursor; error("語法錯誤: 語句之間必須以換行分隔"); }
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
        (void)single_chain(&e,0);
        cursor=saved;
    }
#else
    (void)mode;
#endif
}
