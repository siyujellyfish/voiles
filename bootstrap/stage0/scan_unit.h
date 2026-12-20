#ifndef VOILES_SCAN_UNIT_H
#define VOILES_SCAN_UNIT_H

#include "seed_runtime.h"

typedef int64_t (*ScanUnit)(SeedMachine *);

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
