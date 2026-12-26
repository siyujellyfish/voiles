#ifndef VOILES_EVENT_UNIT_H
#define VOILES_EVENT_UNIT_H

#include "seed_machine.h"

/* 事件數隨輸入或佇列變化。只有確認還有下一筆時才申請額度，
   恰好讀完最後一筆的區段不必重入。 */
typedef struct { size_t remaining; int paused; } EventBudget;
typedef int64_t (*EventUnit)(SeedMachine *);

static int take_event(EventBudget *budget) {
    if(!budget->remaining) {
        budget->paused=1;
        return 0;
    }
    --budget->remaining;
    return 1;
}

/* -2 是這些單元共同的續讀值，必須與宿主觀察到的暫停相符。 */
#include "segment_unit.h"
static int event_segment(SegmentRun *s) {
    EventBudget *budget=s->frame;
    *budget=(EventBudget){.remaining=2048};
    int64_t result=segment_call(s);
    if((result==-2)!=budget->paused || (budget->paused && budget->remaining)) abort();
    return budget->paused;
}
static int64_t run_event_unit(EventUnit unit,SeedMachine initial,EventBudget *budget) {
    return run_segments((SegmentRun){.unit=unit,.initial=initial,.frame=budget,.step=event_segment});
}
#endif
