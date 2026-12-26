#ifndef VOILES_SEGMENT_UNIT_H
#define VOILES_SEGMENT_UNIT_H

#include "seed_machine.h"
#include <string.h>

/* 每個框架只執行一段並驗證進度。結果與續讀旗標分開，保留完整 int64_t。 */
typedef struct SegmentRun {
    int64_t (*unit)(SeedMachine *);
    SeedMachine initial;
    void *frame;
    int (*step)(struct SegmentRun *);
    int64_t result;
    int pending;
} SegmentRun;

static inline int64_t segment_call(SegmentRun *s) {
    SeedMachine machine=s->initial;
    return s->result=s->unit(&machine);
}

#ifdef VOILES_DIAGNOSTIC
extern int64_t voiles_diagnostic_entry(SeedMachine *);
typedef struct {
    SegmentRun *run;
    SeedMachine machine;
    size_t count;
} SegmentDriver;

static int64_t segment_host(void *context,const char *op,const char *key) {
    SegmentDriver *driver=context;
    SegmentRun *s=driver->run;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 24;
    if(!s->pending) abort();
    if(!strcmp(key,"segment_batch")) {
        /* 只有整批逐段通過進度檢查才續給驅動額度。原單元機器不受影響。 */
        if(driver->count!=2048) abort();
        driver->count=0;
        driver->machine.steps=0;
        return 0;
    }
    if(strcmp(key,"segment_next") || driver->count>=2048) abort();
    ++driver->count;
    return s->pending=s->step(s);
}
#endif

/* 單段直接完成，後代只進入驅動一次。初代引導仍獨立執行。 */
static inline int64_t run_segments(SegmentRun s) {
    s.pending=s.step(&s);
#ifdef VOILES_DIAGNOSTIC
    if(s.pending) {
        SegmentDriver driver={.run=&s};
        driver.machine=(SeedMachine){.context=&driver,.host=segment_host};
        if(voiles_diagnostic_entry(&driver.machine) || s.pending) abort();
    }
#else
    while(s.pending) s.pending=s.step(&s);
#endif
    return s.result;
}
#endif
