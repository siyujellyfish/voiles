#include "seed_runtime.h"
extern int64_t voiles_flow_scan_entry(SeedMachine *);
static int delayed_declaration(void);

typedef enum { SCAN_BLOCK, SCAN_DIAGNOSTIC, SCAN_STATEMENT } ScanMode;
typedef struct {
    ScanMode mode;
    Span n;
    int64_t depth;
    int budget, resume, final_block;
} ScanFrame;

static int64_t look_host(void *context,const char *op,const char *key) {
    ScanFrame *f=context;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"look_take")) return take(key);
    if(!strcmp(op,"look_step")) {
        if(!strcmp(key,"next")) {
            if(!f->budget) return 0;
            --f->budget;
            return 1;
        }
        if(!strcmp(key,"final")) { f->final_block=1; return 0; }
        if(!strcmp(key,"symbol"))
            return scan_seed_symbol(f->mode==SCAN_DIAGNOSTIC ? NULL : "字串未結束");
        if(!strcmp(key,"control")) diagnostic.control_flow=1;
        else if(!strcmp(key,"typed")) diagnostic.typed_local=1;
        else if(!strcmp(key,"word")) {
            Span n=peek_word();
            if(n.n) cursor=n.p+n.n;
        } else if(!strcmp(key,"advance")) cursor=f->n.p+f->n.n;
        else if(!strcmp(key,"field")) (void)name();
        else abort();
        return 0;
    }
    if(strcmp(op,"look_fact")) abort();
    if(!strcmp(key,"resume")) return f->resume;
    if(!strcmp(key,"depth")) return f->depth;
    if(!strcmp(key,"final")) return f->final_block;
    if(!strcmp(key,"block")) return f->mode==SCAN_BLOCK;
    if(!strcmp(key,"inspect")) return f->mode==SCAN_DIAGNOSTIC;
    if(!strcmp(key,"end")) { space(); return !*cursor; }
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"standard")) return standard_call_ahead()==STANDARD_INT;
    if(!strcmp(key,"delayed")) return delayed_declaration();
    if(!strcmp(key,"none")) return at_none_call();
    if(!strcmp(key,"optional")) return at_optional_binding();
    if(!strcmp(key,"binding")) return at_collection_binding();
    if(!strcmp(key,"collection")) return collection_kind(f->n);
    if(!strcmp(key,"imported")) return imported_text_slot(f->n)!=SIZE_MAX;
    if(!strcmp(key,"local")) return contains(&locals,f->n);
    if(!strcmp(key,"record")) return local_record_type(locals.items[local_index(f->n)]).n!=0;
    abort();
}

static int scan_flow(ScanMode mode) {
    const char *saved=cursor;
    ScanFrame frame={.mode=mode};
    if(mode==SCAN_STATEMENT) frame.n=peek_word();
    int64_t result;
    do {
        const char *start=cursor;
        frame.budget=2048;
        SeedMachine machine={.context=&frame,.host=look_host};
        result=voiles_flow_scan_entry(&machine);
        if(result<2) break;
        if(frame.budget || cursor<=start) abort();
        frame.depth=result-2;
        frame.resume=1;
    } while(1);
    /* Failed block scans report the offending symbol. Only a committed
       signature scan consumes input on success. */
    if(result==-1) error("缺少區塊結尾");
    if(result==-2) error("缺少區塊");
    if(mode!=SCAN_BLOCK) cursor=saved;
    if(result==-3) { space(); error("靜態錯誤: 匯入的 share 不可寫入"); }
    if(result!=0 && !(result==1 && mode==SCAN_STATEMENT)) abort();
    return (int)result;
}
static void skip_block(void) { (void)scan_flow(SCAN_BLOCK); }
static void inspect_flow_body(void) { (void)scan_flow(SCAN_DIAGNOSTIC); }
static int at_native_statement(void) { return scan_flow(SCAN_STATEMENT); }
