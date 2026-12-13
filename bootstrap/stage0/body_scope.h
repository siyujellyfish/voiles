#include "seed_runtime.h"
extern int64_t voiles_body_scope_entry(SeedMachine *);

typedef enum {
    SCOPE_ENTER, SCOPE_LEAVE, SCOPE_RETURN, SCOPE_FINISH,
    SCOPE_CONDITION, SCOPE_BRANCH, SCOPE_ELSE
} ScopeMode;

static int scope_fact(ScopeMode mode,const char *key) {
    if(!strcmp(key,"enter")) return mode==SCOPE_ENTER;
    if(!strcmp(key,"leave")) return mode==SCOPE_LEAVE;
    if(!strcmp(key,"return")) return mode==SCOPE_RETURN;
    if(!strcmp(key,"finish")) return mode==SCOPE_FINISH;
    if(!strcmp(key,"condition")) return mode==SCOPE_CONDITION;
    if(!strcmp(key,"branch")) return mode==SCOPE_BRANCH;
    if(!strcmp(key,"bool")) return seed_returns_bool;
    if(!strcmp(key,"decimal")) return decimal_result;
    if(!strcmp(key,"none")) return none_result;
    if(!strcmp(key,"optional")) return optional_result;
    if(!strcmp(key,"collection")) return collection_result;
    if(!strcmp(key,"flags")) return bool_consts.count || bool_vars.count;
    if(!strcmp(key,"limit")) return nesting>=sizeof scope_base/sizeof scope_base[0];
    if(!strcmp(key,"depth")) return (int)nesting;
    if(!strcmp(key,"single")) return single_source_io;
    if(!strcmp(key,"public")) return program_diagnostics;
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"continuation")) return continuation;
    if(!strcmp(key,"element")) return element!=NULL;
    if(!strcmp(key,"loop")) return loop_depth!=0;
    if(!strcmp(key,"implicit")) return implicit_body[nesting];
    if(!strcmp(key,"returned")) return single_outer_return;
    abort();
}

static int64_t scope_host(void *context,const char *op,const char *key) {
    if(!strcmp(op,"scope_fact")) return scope_fact(*(ScopeMode *)context,key);
    if(!strcmp(op,"scope_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(!strcmp(op,"scope_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"scope_step")) abort();
    if(!strcmp(key,"results")) {
        diagnostic.object_result=returned_record!=NULL;
        diagnostic.text_result=text_result;
    } else if(!strcmp(key,"typed")) diagnostic.typed_signature=1;
    else if(!strcmp(key,"plain")) diagnostic.typed_signature=0;
    else if(!strcmp(key,"clear")) condition_site=NULL;
    else if(!strcmp(key,"push")) push_body_scope();
    else if(!strcmp(key,"reset")) continuation=0;
    else if(!strcmp(key,"inspect")) inspect_flow_body();
    else if(!strcmp(key,"list")) { scope_base[nesting-1].constants=0; list_statements(0); }
    else if(!strcmp(key,"pop")) pop_body_scope();
    else if(!strcmp(key,"aliases")) invalid_aliases.count=scope_base[nesting].expired;
    else if(!strcmp(key,"returned")) single_outer_return=1;
    else if(!strcmp(key,"site")) statement_site();
    else if(!strcmp(key,"return_site")) { space(); return_site=cursor; }
    else if(!strcmp(key,"return_value")) single_expression("return");
    else if(!strcmp(key,"space")) space();
    else if(!strcmp(key,"condition")) single_expression("condition");
    else if(!strcmp(key,"if_site")) condition_site=last_emitted_site;
    else if(!strcmp(key,"continue")) continuation=1;
    else abort();
    return 0;
}

static void body_scope(ScopeMode mode) {
    SeedMachine machine={.context=&mode,.host=scope_host};
    switch(voiles_body_scope_entry(&machine)) {
        case 0: return;
        case -1: error("種子解析巢狀過深"); break;
        case -2: error("種子區塊邊界錯誤"); break;
        case -3: error("條件延續缺少區塊結尾"); break;
        case -4:
            cursor+=strspn(cursor," \t");
            if(!*cursor && cursor>source) --cursor;
            error("語法錯誤: 函式最外層最後一條語句必須為明確 return"); break;
        case -5: error("語法錯誤: if 與 else if 條件須有完整圓括號"); break;
        case -6: error("語法錯誤: 語句區塊至少必須有一條語句"); break;
        case -7:
            if(cursor[1]) ++cursor;
            error("語法錯誤: 函式最外層最後一條語句必須為明確 return"); break;
        case -8: error("條件分支缺少返回值"); break;
        default: abort();
    }
}
static inline void begin_body(void) { body_scope(SCOPE_ENTER); }
static inline void end_body(void) { body_scope(SCOPE_LEAVE); }
static inline void begin_return(void) { body_scope(SCOPE_RETURN); }
static inline void end_return(void) { body_scope(SCOPE_FINISH); }
static inline void if_condition_start(void) { body_scope(SCOPE_CONDITION); }
static inline void begin_if(void) { body_scope(SCOPE_BRANCH); }
static inline void alternative(void) { body_scope(SCOPE_ELSE); }
