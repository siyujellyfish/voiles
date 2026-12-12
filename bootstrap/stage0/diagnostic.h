/* 公開模組在運算式失敗時，以外層語句的用途選擇診斷。
   保留來源與檔名，讓延後核對的函式呼叫仍能定位到原呼叫端。 */
typedef enum {
    VALUE_OTHER, VALUE_RETURN, VALUE_TEXT, VALUE_DECIMAL, VALUE_TEXT_RESULT,
    VALUE_RECORD_RESULT, VALUE_RECORD, VALUE_MEMBER, VALUE_REPLACE,
    VALUE_LOWER, VALUE_UPPER, VALUE_EFFECT, VALUE_APPEND
} ValueRole;
typedef struct {
    const char *path, *input, *site;
    ValueRole role;
    const char *field_error;
    int object_result, text_result, typed_signature, control_flow, typed_local;
} DiagnosticSite;
static DiagnosticSite diagnostic;

#ifdef VOILES_DIAGNOSTIC
#include "seed_runtime.h"
extern int64_t voiles_diagnostic_entry(SeedMachine *);
static int64_t diagnostic_fact(void *context,const char *op,const char *fact) {
    const DiagnosticSite *d=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(fact,"object_result")) return d->object_result;
    if(!strcmp(fact,"text_result")) return d->text_result;
    if(!strcmp(fact,"typed_signature")) return d->typed_signature;
    if(!strcmp(fact,"control_flow")) return d->control_flow;
    if(!strcmp(fact,"typed_local")) return d->typed_local;
    abort();
}
static int flow_diagnostic(DiagnosticSite d) {
    SeedMachine machine={.context=&d,.host=diagnostic_fact};
    return voiles_diagnostic_entry(&machine)!=0;
}
#else
static int flow_diagnostic(DiagnosticSite d) {
    return !d.object_result && (d.text_result || d.typed_signature || d.control_flow || d.typed_local);
}
#endif

static void statement_error(DiagnosticSite d,const char *message) {
    if(!public_cli || single_source_io || !d.site || !message) return;
    file=d.path; source=d.input; cursor=d.site;
    error(message);
}

static void value_failure_at(DiagnosticSite d,const char *reason) {
    if(public_cli && !single_source_io && d.site) {
        if(d.field_error) statement_error(d,d.field_error);
        int flow=flow_diagnostic(d);
        const char *message=NULL;
        switch(d.role) {
            case VALUE_OTHER: break;
            case VALUE_RETURN: message=flow ? "靜態錯誤: 回傳型別不符" : "靜態錯誤: 需要已驗證的 int 返回值"; break;
            case VALUE_TEXT: message=flow ? "靜態錯誤: 需要可獨立持有的字串" : "靜態錯誤: 字串需要獨立初值，樣板需要 const"; break;
            case VALUE_DECIMAL: message=flow ? "靜態錯誤: 區域純量初值型別不符" : "靜態錯誤: 需要 int 初值或已驗證的同步函式呼叫"; break;
            case VALUE_TEXT_RESULT: message="靜態錯誤: 返回需要獨立持有的字串"; break;
            case VALUE_RECORD_RESULT: message="靜態錯誤: 結構返回需要完整且同型的具名移動"; break;
            case VALUE_RECORD: message="靜態錯誤: 結構型別、具名欄位或建構值無效"; break;
            case VALUE_MEMBER: message="靜態錯誤: 需要可見、可寫且仍由此變數持有的欄位"; break;
            case VALUE_REPLACE: message=flow ? "靜態錯誤: 字素寫入的接收者或右值無效" : "靜態錯誤: 區域字串覆寫需要可寫持有者、整數索引及單一字素"; break;
            case VALUE_LOWER: message="靜態錯誤: 區間下界需要 int"; break;
            case VALUE_UPPER: message="靜態錯誤: 區間上界需要 int"; break;
            case VALUE_EFFECT: message="靜態錯誤: 此模組語句缺少共享存取證明"; break;
            case VALUE_APPEND: message="靜態錯誤: 容器操作的權限或參數型別不符"; break;
        }
        statement_error(d,message);
    }
    error(reason);
}
static void value_failure(const char *reason) { value_failure_at(diagnostic,reason); }
