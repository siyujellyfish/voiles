#ifndef VOILES_INDEXED_UNIT_H
#define VOILES_INDEXED_UNIT_H

#include "seed_machine.h"

typedef int64_t (*IndexedUnit)(SeedMachine *);

/* 固定範圍的正向巡覽。每段重設機器步數，共用表與游標。非零結果由
   呼叫端判斷命中或錯誤，正常完成則必須剛好讀到該段邊界。 */
#include "segment_unit.h"
typedef struct { size_t *next,*limit,end,width; } IndexedSegment;
static int indexed_segment(SegmentRun *s) {
    IndexedSegment *q=s->frame;
    size_t start=*q->next, remaining=q->end-start;
    size_t stop=start+(remaining>q->width ? q->width : remaining);
    *q->limit=stop;
    int64_t result=segment_call(s);
    if(*q->limit!=stop || *q->next<start || *q->next>stop) abort();
    if(result) return 0;
    if(*q->next!=stop) abort();
    return stop<q->end;
}
static int64_t run_indexed_unit(IndexedUnit unit,SeedMachine initial,size_t *next,size_t *limit,size_t end,size_t width) {
    if(!width) abort();
    if(*next>=end) return 0;
    IndexedSegment q={next,limit,end,width};
    return run_segments((SegmentRun){.unit=unit,.initial=initial,.frame=&q,.step=indexed_segment});
}
#endif
