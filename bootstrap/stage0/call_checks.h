/* 參數、回傳及借用檢查可在函式宣告之前遇到呼叫。記錄來源語句，
   待所有簽章與消耗行為確定後，再驗證呼叫型態和跨函式等待。 */
typedef struct {
    Span caller, target;
    DiagnosticSite site;
    int awaited, reads_text, active_view;
    size_t alias_limit;
} CallCheck;
static struct { CallCheck *items; size_t count, capacity; } call_checks;

static size_t remember_call(Span target,int awaited) {
    if(call_checks.count==call_checks.capacity) {
        if(call_checks.capacity>SIZE_MAX/2/sizeof(CallCheck)) error("呼叫表過大");
        size_t cap=call_checks.capacity ? call_checks.capacity*2 : 32;
        CallCheck *next=realloc(call_checks.items,cap*sizeof *next);
        if(!next) error("記憶體不足");
        call_checks.items=next;
        call_checks.capacity=cap;
    }
    size_t index=call_checks.count++;
    call_checks.items[index]=(CallCheck){
        .caller=functions.count ? functions.items[functions.count-1] : (Span){0},
        .target=target,.site=diagnostic,.awaited=awaited,
        .active_view=selections.count!=0,.alias_limit=aliases.count
    };
    parsed_calls=call_checks.count;
    return index;
}

static void verify_calls(void) {
    Names waits={0};
    for(size_t i=0;i<call_checks.count;i++) {
        CallCheck c=call_checks.items[i];
        if(c.awaited!=contains(&async_functions,c.target))
            value_failure_at(c.site,c.awaited ? "等待需要 async 函式" : "async 呼叫需要直接等待");
        if(c.reads_text && contains(&consuming,c.target))
            value_failure_at(c.site,"需要明確移交字串");
        if(c.awaited && !contains(&waits,c.caller)) append(&waits,c.caller);
    }
    size_t previous;
    do {
        previous=waits.count;
        for(size_t i=0;i<call_checks.count;i++) {
            CallCheck c=call_checks.items[i];
            if(contains(&waits,c.target) && !contains(&waits,c.caller)) append(&waits,c.caller);
        }
    } while(previous!=waits.count);
    for(size_t i=0;i<call_checks.count;i++) {
        CallCheck c=call_checks.items[i];
        if(!c.awaited && !contains(&waits,c.target)) continue;
        int conflict=c.active_view;
        for(size_t j=0;j<c.alias_limit && !conflict;j++)
            if(last_alias_read[j]>i) conflict=1;
        if(conflict) {
            statement_error(c.site,"靜態錯誤: VB15-01-A：有效借用不得跨直接 await");
            error("有效借用不能跨越等待");
        }
    }
    free(waits.items);
    free(call_checks.items);
    free(async_functions.items);
}
