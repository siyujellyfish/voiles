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
    size_t count;
    int pending;
} SegmentRun;

static inline int64_t segment_call(SegmentRun *s) {
    SeedMachine machine=s->initial;
    return s->result=s->unit(&machine);
}

#ifdef VOILES_DIAGNOSTIC
extern int64_t voiles_diagnostic_entry(SeedMachine *);
static int64_t segment_host(void *context,const char *op,const char *key) {
    SegmentRun *s=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 24;
    if(strcmp(key,"segment_next") || !s->pending || s->count>=2048) abort();
    ++s->count;
    return s->pending=s->step(s);
}
#endif

/* 單段直接完成。後代每批最多續讀 2048 段，批次與原單元的步數各自獨立。 */
static inline int64_t run_segments(SegmentRun s) {
    s.pending=s.step(&s);
    while(s.pending) {
#ifdef VOILES_DIAGNOSTIC
        s.count=0;
        SeedMachine driver={.context=&s,.host=segment_host};
        int64_t more=voiles_diagnostic_entry(&driver);
        if(more!=s.pending || (more && s.count!=2048)) abort();
#else
        s.pending=s.step(&s);
#endif
    }
    return s.result;
}
#endif
