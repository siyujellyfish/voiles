#ifndef VOILES_SCAN_UNIT_H
#define VOILES_SCAN_UNIT_H

#include "seed_machine.h"

typedef int64_t (*ScanUnit)(SeedMachine *);

/* 先檢查是否還有輸入。-3 與字面值的格式錯誤及溢位分開。 */
enum { SCAN_MORE=-3 };
static inline int scan_step(size_t *budget,int pending) {
    if(!pending) return 0;
    if(!*budget) return SCAN_MORE;
    --*budget;
    return 1;
}

/* 原始位元組為 0～255，-1 表示抵達邊界。 */
static inline int scan_byte(size_t *budget,const char *next,const char *end) {
    int step=scan_step(budget,next<end);
    return step==1 ? (unsigned char)*next : step ? step : -1;
}

/* 游標可指向來源或暫存的探測位置。只有額度用完且沿指定方向移動才可續讀。
   各單元的結束值不同，交還呼叫端解讀。 */
static int64_t run_scan_unit(ScanUnit unit,SeedMachine initial,size_t *budget,const char **next,int64_t more,int reverse) {
    for(;;) {
        const char *before=*next;
        *budget=2048;
        SeedMachine machine=initial;
        int64_t result=unit(&machine);
        if(result!=more) return result;
        if(*budget || (reverse ? *next>=before : *next<=before)) abort();
    }
}
#endif
