#ifndef VOILES_SEED_MACHINE_H
#define VOILES_SEED_MACHINE_H

/* 手寫宿主與產生單元共用的機器、步數限制及表格配置。 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    uint64_t steps;
    void *context;
    int64_t (*host)(void *, const char *, const char *);
} SeedMachine;

static inline void seed_enter(SeedMachine *machine, unsigned depth) {
    if (depth >= 192 || ++machine->steps > 500000) {
        fputs("自舉編譯預算耗盡\n", stderr);
        exit(1);
    }
}

static inline void *seed_reserve(void *data,size_t *capacity,size_t count,size_t width) {
    if(count<*capacity) return data;
    if(count>SIZE_MAX/width/2) exit(1);
    *capacity=count ? count*2 : 8;
    void *next=realloc(data,*capacity*width);
    if(!next) exit(1);
    return next;
}

#endif
