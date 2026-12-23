#ifndef VOILES_INDEXED_UNIT_H
#define VOILES_INDEXED_UNIT_H

#include "seed_machine.h"

typedef int64_t (*IndexedUnit)(SeedMachine *);

/* 固定範圍的正向巡覽。每段重設機器步數，共用表與游標。非零結果由
   呼叫端判斷命中或錯誤，正常完成則必須剛好讀到該段邊界。 */
static int64_t run_indexed_unit(IndexedUnit unit,SeedMachine initial,size_t *next,size_t *limit,size_t end,size_t width) {
    if(!width) abort();
    while(*next<end) {
        size_t start=*next, remaining=end-start;
        size_t stop=start+(remaining>width ? width : remaining);
        *limit=stop;
        SeedMachine machine=initial;
        int64_t result=unit(&machine);
        if(*limit!=stop || *next<start || *next>stop) abort();
        if(result) return result;
        if(*next!=stop) abort();
    }
    return 0;
}
#endif
