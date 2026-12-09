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

typedef struct { int64_t *data; int64_t count; } SeedInts;

static inline int64_t seed_index(SeedInts input,int64_t index) {
    if(index<0 || index>=input.count) { fputs("清單索引越界\n",stderr); exit(1); }
    return input.data[index];
}

static inline int64_t seed_mul(int64_t a,int64_t b) {
    int64_t result;
    if(__builtin_mul_overflow(a,b,&result)) { fputs("自舉編譯整數溢位\n",stderr); exit(1); }
    return result;
}

static inline void *seed_reserve(void *data,size_t *capacity,size_t count,size_t width) {
    if(count<*capacity) return data;
    if(count>SIZE_MAX/width/2) exit(1);
    *capacity=count ? count*2 : 8;
    void *next=realloc(data,*capacity*width);
    if(!next) exit(1);
    return next;
}

static inline SeedInts seed_read_bytes(const char *path) {
    FILE *stream=fopen(path,"rb");
    if(!stream) { perror(path); exit(1); }
    SeedInts bytes={0};
    size_t capacity=0;
    int byte;
    while((byte=fgetc(stream))!=EOF) {
        bytes.data=seed_reserve(bytes.data,&capacity,(size_t)bytes.count,sizeof *bytes.data);
        bytes.data[bytes.count++]=byte;
    }
    int failed=ferror(stream);
    if(fclose(stream) || failed) {
        free(bytes.data);
        fprintf(stderr,"無法讀取 %s\n",path);
        exit(1);
    }
    return bytes;
}

#endif
