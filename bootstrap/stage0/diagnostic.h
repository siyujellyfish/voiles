/* 公開模組在運算式失敗時，以外層語句的用途選擇診斷。
   保留來源與檔名，讓延後核對的函式呼叫仍能定位到原呼叫端。 */
typedef enum {
    VALUE_OTHER, VALUE_RETURN, VALUE_TEXT, VALUE_DECIMAL, VALUE_TEXT_RESULT,
    VALUE_RECORD_RESULT, VALUE_RECORD, VALUE_MEMBER, VALUE_REPLACE,
    VALUE_LOWER, VALUE_UPPER, VALUE_EFFECT, VALUE_APPEND
} ValueRole;
typedef struct {
    const char *path, *input;
    Span token;
} SourceSpan;
typedef struct {
    SourceSpan origin;
    ValueRole role;
    const char *field_error;
    int object_result, text_result, typed_signature, control_flow, typed_local;
} DiagnosticSite;
static DiagnosticSite diagnostic;

#ifdef VOILES_DIAGNOSTIC
#include "seed_runtime.h"
extern int64_t voiles_diagnostic_entry(SeedMachine *);
typedef struct { DiagnosticSite site; int query_flow; } DiagnosticQuery;
static int64_t diagnostic_fact(void *context,const char *op,const char *fact) {
    const DiagnosticQuery *query=context;
    const DiagnosticSite *d=&query->site;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(fact,"delimiter_mode")) return 0;
    if(!strcmp(fact,"query_flow")) return query->query_flow;
    if(!strcmp(fact,"field")) return d->field_error!=NULL;
    if(!strcmp(fact,"other")) return d->role==VALUE_OTHER;
    if(!strcmp(fact,"variant")) return d->role==VALUE_RETURN || d->role==VALUE_TEXT ||
        d->role==VALUE_DECIMAL || d->role==VALUE_REPLACE;
    if(!strcmp(fact,"object_result")) return d->object_result;
    if(!strcmp(fact,"text_result")) return d->text_result;
    if(!strcmp(fact,"typed_signature")) return d->typed_signature;
    if(!strcmp(fact,"control_flow")) return d->control_flow;
    if(!strcmp(fact,"typed_local")) return d->typed_local;
    abort();
}
static int diagnostic_choice(DiagnosticSite d,int query_flow) {
    DiagnosticQuery query={d,query_flow};
    SeedMachine machine={.context=&query,.host=diagnostic_fact};
    return (int)voiles_diagnostic_entry(&machine);
}
static int flow_diagnostic(DiagnosticSite d) { return diagnostic_choice(d,1); }
#else
static int flow_diagnostic(DiagnosticSite d) {
    return !d.object_result && (d.text_result || d.typed_signature || d.control_flow || d.typed_local);
}
#endif

static void statement_error(DiagnosticSite d,const char *message) {
    if(!program_diagnostics || single_source_io || !d.origin.token.p || !message) return;
    report_at(d.origin.path,d.origin.input,d.origin.token.p,message);
    exit(1);
}

static void value_failure_at(DiagnosticSite d,const char *reason) {
    if(program_diagnostics && !single_source_io && d.origin.token.p) {
#ifdef VOILES_DIAGNOSTIC
        int choice=diagnostic_choice(d,0);
#else
        int choice=d.field_error?1:d.role==VALUE_OTHER?0:flow_diagnostic(d)?3:2;
#endif
        if(choice==1) statement_error(d,d.field_error);
        if(choice==0) error(reason);
        static const struct { const char *plain,*flow; } messages[]={
            [VALUE_RETURN]={"靜態錯誤: 需要已驗證的 int 返回值", "靜態錯誤: 回傳型別不符"},
            [VALUE_TEXT]={"靜態錯誤: 字串需要獨立初值，樣板需要 const", "靜態錯誤: 需要可獨立持有的字串"},
            [VALUE_DECIMAL]={"靜態錯誤: 需要 int 初值或已驗證的同步函式呼叫", "靜態錯誤: 區域純量初值型別不符"},
            [VALUE_TEXT_RESULT]={"靜態錯誤: 返回需要獨立持有的字串"},
            [VALUE_RECORD_RESULT]={"靜態錯誤: 結構返回需要完整且同型的具名移動"},
            [VALUE_RECORD]={"靜態錯誤: 結構型別、具名欄位或建構值無效"},
            [VALUE_MEMBER]={"靜態錯誤: 需要可見、可寫且仍由此變數持有的欄位"},
            [VALUE_REPLACE]={"靜態錯誤: 區域字串覆寫需要可寫持有者、整數索引及單一字素", "靜態錯誤: 字素寫入的接收者或右值無效"},
            [VALUE_LOWER]={"靜態錯誤: 區間下界需要 int"},
            [VALUE_UPPER]={"靜態錯誤: 區間上界需要 int"},
            [VALUE_EFFECT]={"靜態錯誤: 此模組語句缺少共享存取證明"},
            [VALUE_APPEND]={"靜態錯誤: 容器操作的權限或參數型別不符"},
        };
        const char *message=choice==3 && messages[d.role].flow ? messages[d.role].flow : messages[d.role].plain;
        statement_error(d,message);
    }
    error(reason);
}
static void value_failure(const char *reason) { value_failure_at(diagnostic,reason); }
