/* 公開模組在運算式失敗時，以外層語句的用途選擇診斷。
   保留來源與檔名，讓延後核對的函式呼叫仍能定位到原呼叫端。 */
typedef enum {
    VALUE_OTHER, VALUE_RETURN, VALUE_TEXT, VALUE_SCALAR, VALUE_TEXT_RESULT,
    VALUE_RECORD_RESULT, VALUE_RECORD, VALUE_MEMBER, VALUE_REPLACE,
    VALUE_LOWER, VALUE_UPPER, VALUE_EFFECT, VALUE_ASSIGN, VALUE_TEXT_ASSIGN, VALUE_APPEND
} ValueRole;
typedef struct {
    const char *path, *input;
    Span token;
} SourceSpan;
typedef struct {
    SourceSpan origin, pattern;
    ValueRole role;
    const char *field_error;
    int object_result, text_result, typed_signature, control_flow, typed_local;
} DiagnosticSite;
static DiagnosticSite diagnostic;

static const struct { const char *plain,*flow; } value_messages[]={
    [VALUE_RETURN]={"靜態錯誤: 需要已驗證的 int 返回值", "靜態錯誤: 回傳型別不符"},
    [VALUE_TEXT]={"靜態錯誤: 字串需要獨立初值，樣板需要 const", "靜態錯誤: 需要可獨立持有的字串"},
    [VALUE_SCALAR]={"靜態錯誤: 需要 int 初值或已驗證的同步函式呼叫", "靜態錯誤: 區域純量初值型別不符"},
    [VALUE_TEXT_RESULT]={"靜態錯誤: 返回需要獨立持有的字串"},
    [VALUE_RECORD_RESULT]={"靜態錯誤: 結構返回需要完整且同型的具名移動"},
    [VALUE_RECORD]={"靜態錯誤: 結構型別、具名欄位或建構值無效"},
    [VALUE_MEMBER]={"靜態錯誤: 需要可見、可寫且仍由此變數持有的欄位"},
    [VALUE_REPLACE]={"靜態錯誤: 區域字串覆寫需要可寫持有者、整數索引及單一字素", "靜態錯誤: 字素寫入的接收者或右值無效"},
    [VALUE_LOWER]={"靜態錯誤: 區間下界需要 int"},
    [VALUE_UPPER]={"靜態錯誤: 區間上界需要 int"},
    [VALUE_EFFECT]={"靜態錯誤: 此模組語句缺少共享存取證明"},
    [VALUE_ASSIGN]={"靜態錯誤: 純量賦值型別不符", "靜態錯誤: 賦值型別不符"},
    [VALUE_TEXT_ASSIGN]={"靜態錯誤: 需要獨立字串值", "靜態錯誤: 需要字串右值"},
    [VALUE_APPEND]={"靜態錯誤: 容器操作的權限或參數型別不符"},
};

#ifdef VOILES_DIAGNOSTIC
#include "seed_machine.h"
extern int64_t voiles_diagnostic_entry(SeedMachine *);
enum DiagnosticMode { QUERY_VALUE, QUERY_FLOW, QUERY_STATEMENT, QUERY_KIND, QUERY_PENDING, QUERY_EXPECT, QUERY_NAME, QUERY_PATTERN, QUERY_REJECT, QUERY_CONDITION };
typedef struct {
    DiagnosticSite site;
    enum DiagnosticMode mode;
    Span name;
    const char *delayed;
} DiagnosticQuery;
static const char *delayed_origin(Span n);
static int64_t diagnostic_fact(void *context,const char *op,const char *fact) {
    DiagnosticQuery *query=context;
    const DiagnosticSite *d=&query->site;
    if(!strcmp(op,"diagnostic_word") && query->mode==QUERY_KIND) return is(d->origin.token,fact);
    if(!strcmp(op,"diagnostic_word") && query->mode==QUERY_EXPECT) return is(query->name,fact);
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(fact,"query_condition")) return query->mode==QUERY_CONDITION;
    if(!strcmp(fact,"has_condition")) return condition_site!=NULL;
    if(!strcmp(fact,"text_assignment")) return d->role==VALUE_TEXT_ASSIGN;
    if(!strcmp(fact,"delimiter_mode")) return 0;
    if(!strcmp(fact,"query_pattern")) return query->mode==QUERY_PATTERN;
    if(!strcmp(fact,"query_reject")) return query->mode==QUERY_REJECT;
    if(!strcmp(fact,"scalar")) return d->role==VALUE_SCALAR;
    if(!strcmp(fact,"has_pattern")) return d->pattern.token.p!=NULL;
    if(!strcmp(fact,"return_value")) return d->role==VALUE_RETURN;
    if(!strcmp(fact,"public_cli")) return public_cli;
    if(!strcmp(fact,"host_imported")) return host_imported;
    if(!strcmp(fact,"in_loop")) return loop_depth!=0;
    if(!strcmp(fact,"query_expect")) return query->mode==QUERY_EXPECT;
    if(!strcmp(fact,"query_name")) return query->mode==QUERY_NAME;
    if(!strcmp(fact,"text_value")) return d->role==VALUE_TEXT;
    if(!strcmp(fact,"text_return")) return d->role==VALUE_TEXT_RESULT;
    if(!strcmp(fact,"record_return")) return d->role==VALUE_RECORD_RESULT;
    if(!strcmp(fact,"upper")) return d->role==VALUE_UPPER;
    if(!strcmp(fact,"query_kind")) return query->mode==QUERY_KIND;
    if(!strcmp(fact,"query_pending")) return query->mode==QUERY_PENDING;
    if(!strcmp(fact,"delayed") && query->mode==QUERY_PENDING) {
        query->delayed=delayed_origin(query->name);
        return query->delayed!=NULL;
    }
    if(!strcmp(fact,"same_return")) return return_site && return_site==last_emitted_site;
    if(!strcmp(fact,"query_flow")) return query->mode==QUERY_FLOW;
    if(!strcmp(fact,"query_statement")) return query->mode==QUERY_STATEMENT;
    if(!strcmp(fact,"program")) return program_diagnostics;
    if(!strcmp(fact,"single_source")) return single_source_io;
    if(!strcmp(fact,"has_origin")) return d->origin.token.p!=NULL;
    if(!strcmp(fact,"field")) return d->field_error!=NULL;
    if(!strcmp(fact,"other")) return d->role==VALUE_OTHER;
    if(!strcmp(fact,"variant")) return value_messages[d->role].flow!=NULL;
    if(!strcmp(fact,"object_result")) return d->object_result;
    if(!strcmp(fact,"text_result")) return d->text_result;
    if(!strcmp(fact,"typed_signature")) return d->typed_signature;
    if(!strcmp(fact,"control_flow")) return d->control_flow;
    if(!strcmp(fact,"typed_local")) return d->typed_local;
    abort();
}
static int query_diagnostic(DiagnosticQuery *query) {
    SeedMachine machine={.context=query,.host=diagnostic_fact};
    return (int)voiles_diagnostic_entry(&machine);
}
static int diagnostic_choice(DiagnosticSite d,enum DiagnosticMode mode) {
    return query_diagnostic(&(DiagnosticQuery){.site=d,.mode=mode});
}
static int pattern_failure(DiagnosticSite d) { return diagnostic_choice(d,QUERY_PATTERN); }
static int rejection_kind(DiagnosticSite d) { return diagnostic_choice(d,QUERY_REJECT); }
static int expected_value(const char *symbol) {
    DiagnosticQuery q={.site=diagnostic,.mode=QUERY_EXPECT,.name={symbol,strlen(symbol)}};
    return query_diagnostic(&q);
}
static int condition_assignment(void) { return diagnostic_choice(diagnostic,QUERY_CONDITION); }
static int public_name_error(void) { return diagnostic_choice(diagnostic,QUERY_NAME); }
static int flow_diagnostic(DiagnosticSite d) { return diagnostic_choice(d,QUERY_FLOW); }
static int statement_ready(DiagnosticSite d) { return diagnostic_choice(d,QUERY_STATEMENT); }
static const char *value_message(DiagnosticSite d) {
    switch(diagnostic_choice(d,QUERY_VALUE)) {
        case 0: return NULL;
        case 1: return d.field_error;
        case 2: return value_messages[d.role].plain;
        case 3: return value_messages[d.role].flow;
        default: abort();
    }
}
#else
static int pattern_failure(DiagnosticSite d) { return d.role==VALUE_SCALAR && d.pattern.token.p; }
static int rejection_kind(DiagnosticSite d) {
    if(!public_cli || host_imported) return 0;
    return d.role==VALUE_RETURN ? 2 : 1;
}
static int condition_assignment(void) { return public_cli && !single_source_io && condition_site; }
static int expected_value(const char *s) {
    if(public_cli && !single_source_io && !host_imported) {
        if(diagnostic.role==VALUE_TEXT_ASSIGN && !strcmp(s,"[")) return 1;
        if(diagnostic.role==VALUE_RETURN &&
           (!strcmp(s,")") || !strcmp(s,",") || !strcmp(s,"to_int") || !strcmp(s,"["))) return 1;
    }
    return diagnostic.role==VALUE_TEXT || diagnostic.role==VALUE_TEXT_RESULT ||
           diagnostic.role==VALUE_RECORD_RESULT || diagnostic.role==VALUE_UPPER;
}
static int public_name_error(void) { return program_diagnostics && !single_source_io; }
static int flow_diagnostic(DiagnosticSite d) {
    return !d.object_result && (d.text_result || d.typed_signature || d.control_flow || d.typed_local);
}
static int statement_ready(DiagnosticSite d) {
    return program_diagnostics && !single_source_io && d.origin.token.p;
}
static const char *value_message(DiagnosticSite d) {
    if(!statement_ready(d)) return NULL;
    if(d.field_error) return d.field_error;
    if(d.role==VALUE_OTHER) return NULL;
    if(flow_diagnostic(d) && value_messages[d.role].flow) return value_messages[d.role].flow;
    return value_messages[d.role].plain;
}
#endif

static void report_statement(DiagnosticSite d,const char *message) {
    report_at(d.origin.path,d.origin.input,d.origin.token.p,message);
    exit(1);
}
static void statement_error(DiagnosticSite d,const char *message) {
    if(message && statement_ready(d)) report_statement(d,message);
}
static void value_failure_at(DiagnosticSite d,const char *reason) {
    /* 在 match 處理臂內，純量初值無法成立時由整個 match 回報存取證明。 */
    if(pattern_failure(d)) {
        d.origin=d.pattern;
        d.role=VALUE_EFFECT;
    }
    const char *message=value_message(d);
    if(message) report_statement(d,message);
    error(reason);
}
static void value_failure(const char *reason) { value_failure_at(diagnostic,reason); }
static void reject_return_call(const char *reason) {
    if(rejection_kind(diagnostic)==2) value_failure(reason);
    error(reason);
}
static void reject_local(const char *reason,const char *message) {
    if(rejection_kind(diagnostic)) statement_error(diagnostic,message);
    error(reason);
}
static void reject_duplicate_int(void) {
    reject_local("重複區域名稱","靜態錯誤: 重複區域宣告");
}
static void reject_bool_write(void) {
    reject_local("需要可變 bool","靜態錯誤: 缺少可寫區域純量");
}
