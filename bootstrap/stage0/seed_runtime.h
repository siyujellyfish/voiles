#ifndef VOILES_SEED_RUNTIME_H
#define VOILES_SEED_RUNTIME_H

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

static inline int64_t seed_add(int64_t left, int64_t right) {
    if ((right > 0 && left > INT64_MAX - right) ||
        (right < 0 && left < INT64_MIN - right)) {
        fputs("自舉編譯整數溢位\n", stderr);
        exit(1);
    }
    return left + right;
}

static inline int64_t seed_sub(int64_t left, int64_t right) {
    if ((right > 0 && left < INT64_MIN + right) ||
        (right < 0 && left > INT64_MAX + right)) {
        fputs("自舉編譯整數溢位\n", stderr);
        exit(1);
    }
    return left - right;
}

#endif
