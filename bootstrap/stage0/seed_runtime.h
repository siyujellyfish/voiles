#ifndef VOILES_SEED_RUNTIME_H
#define VOILES_SEED_RUNTIME_H

#ifndef SEED_SITE
#define SEED_SITE "voiles"
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static const char *seed_site = SEED_SITE;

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
        fprintf(stderr,"%s: 自舉編譯整數溢位\n",seed_site);
        exit(1);
    }
    return left + right;
}

static inline int64_t seed_sub(int64_t left, int64_t right) {
    if ((right > 0 && left < INT64_MIN + right) ||
        (right < 0 && left > INT64_MAX + right)) {
        fprintf(stderr,"%s: 自舉編譯整數溢位\n",seed_site);
        exit(1);
    }
    return left - right;
}

typedef struct { int64_t *data; int64_t count; } SeedInts;

static inline int64_t seed_index(SeedInts input,int64_t index) {
    if(index<0 || index>=input.count) { fputs("清單索引越界\n",stderr); exit(1); }
    return input.data[index];
}

static inline int64_t seed_div(int64_t a,int64_t b) {
    if(!b || (a==INT64_MIN && b==-1)) {
        fprintf(stderr,"%s: 自舉編譯整數除法錯誤\n",seed_site);
        exit(1);
    }
    return a/b;
}

static inline int64_t seed_mul(int64_t a,int64_t b) {
    int64_t result;
    if(__builtin_mul_overflow(a,b,&result)) { fprintf(stderr,"%s: 自舉編譯整數溢位\n",seed_site); exit(1); }
    return result;
}

static inline int64_t seed_floor_div(int64_t a,int64_t b) {
    int64_t q=seed_div(a,b);
    return q-((a<0)!=(b<0) && a%b!=0);
}

static inline int64_t seed_mod(int64_t a,int64_t b) {
    if(b==-1) return 0;
    if(!b) return seed_div(a,b);
    int64_t r=a%b;
    return r && (r<0)!=(b<0) ? r+b : r;
}

static inline int64_t seed_pow(int64_t a,int64_t b) {
    if(b<0) { fprintf(stderr,"%s: 整數指數不可為負數\n",seed_site); exit(1); }
    int64_t result=1;
    while(b) {
        if(b&1) result=seed_mul(result,a);
        b/=2;
        if(b) a=seed_mul(a,a);
    }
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

/* 詞法列在掃描時或完成後輸出。兩條路徑都必須檢查立即與延後的錯誤。 */
static inline void seed_output_failure(void) {
    fputs("無法寫入輸出\n",stderr);
    exit(1);
}

static inline void seed_write_row(int64_t kind,int64_t start,int64_t end) {
    if(printf("%lld %lld %lld\n",(long long)kind,(long long)start,(long long)end)<0)
        seed_output_failure();
}

static inline int seed_result(int64_t value) {
#ifdef VOILES_RUN
    /* 只回傳數值時也要在結束前確認緩衝輸出成功。 */
    return printf("%lld\n",(long long)value)<0 || fflush(stdout)!=0;
#elif defined(VOILES_TEST)
    if(value) {
        const char *entry=getenv("VOILES_TEST_ENTRY");
        fprintf(stderr,"%s：測試失敗（回傳 %lld）\n",entry?entry:"test.voil",(long long)value);
    }
    return value!=0;
#else
    return (uint8_t)value;
#endif
}

#endif
