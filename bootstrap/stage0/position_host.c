#include <string.h>
#include "seed_runtime.h"

typedef struct {
    const unsigned char *next, *limit, *start;
    size_t line;
} Position;

extern int64_t voiles_position_entry(SeedMachine *);

static int64_t operate(void *context,const char *op,const char *arg) {
    Position *p=context;
    (void)arg;
    if(!strcmp(op,"source_byte")) return p->next==p->limit ? -1 : *p->next++;
    if(!strcmp(op,"following_byte")) return *p->next;
    if(!strcmp(op,"line_start")) { p->start=p->next; return 1; }
    abort();
}

/* The input is NUL-terminated. Lookahead remains valid at EOF and chunk boundaries. */
void voiles_position(const char *source,const char *offset,size_t *line,size_t *column) {
    const unsigned char *end=(const unsigned char *)offset;
    Position p={.next=(const unsigned char *)source,.start=(const unsigned char *)source,.line=1};
    while(p.next<end) {
        p.limit=end-p.next>8192 ? p.next+8192 : end;
        SeedMachine machine={.context=&p,.host=operate};
        p.line+=(size_t)voiles_position_entry(&machine);
    }
    *line=p.line; *column=(size_t)(end-p.start)+1;
}

typedef struct {
    const char *path,*data;
    size_t length,index,budget,line,column,last;
    int valid,mode;
} EncodingScan;

extern int64_t voiles_utf8_entry(SeedMachine *);

static void encoding_report(EncodingScan *q,int width) {
    size_t rows,bytes;
    voiles_position(q->data+q->last,q->data+q->index,&rows,&bytes);
    q->column=rows==1 ? q->column+bytes-1 : bytes;
    q->line+=rows-1;
    q->last=q->index;
    fprintf(stderr,"%s:%zu:%zu: 詞彙錯誤: %s\n",q->path,q->line,q->column,
            width==-3 ? "來源包含首版不接受的 U+FFFD 字元" : "來源包含非法 UTF-8 位元組");
    q->valid=0;
}
static int64_t unit_byte(void *context,const char *op,const char *arg) {
    EncodingScan *q=context;
    if(strcmp(op,"unit_byte") || !arg || !*arg) abort();
    if(!strcmp(arg,"mode")) return q->mode;
    if(!arg[1] && *arg>='0' && *arg<='3') {
        size_t offset=(size_t)(*arg-'0');
        return offset<q->length-q->index ? (unsigned char)q->data[q->index+offset] : -1;
    }
#ifndef VOILES_UTF8_REFERENCE
    if(!strcmp(arg,"next")) {
        if(q->index==q->length || !q->budget) return 0;
        --q->budget;
        return 1;
    }
    if(!strcmp(arg,"bad1")) { encoding_report(q,-1); return 0; }
    if(!strcmp(arg,"bad3")) { encoding_report(q,-3); return 0; }
    if(!strncmp(arg,"advance",7) && arg[7]>='1' && arg[7]<='4' && !arg[8]) {
        size_t width=(size_t)(arg[7]-'0');
        if(width>q->length-q->index) abort();
        q->index+=width;
        return 0;
    }
#endif
    abort();
}

int voiles_check_encoding(const char *path,const char *data,size_t length) {
    EncodingScan q={.path=path,.data=data,.length=length,.line=1,.column=1,.valid=1};
#ifdef VOILES_UTF8_REFERENCE
    /* 舊宿主逐碼點迴圈僅供同核心獨立比較，不進入正式編譯組態。 */
    while(q.index<length) {
        unsigned char lead=(unsigned char)data[q.index];
        if(lead<128) { ++q.index; continue; }
        SeedMachine machine={.context=&q,.host=unit_byte};
        int width=(int)voiles_utf8_entry(&machine);
        if(width<0) { encoding_report(&q,width); width=-width; }
        q.index+=(size_t)width;
    }
#else
    q.mode=1;
    while(q.index<length) {
        size_t before=q.index;
        q.budget=2048;
        SeedMachine machine={.context=&q,.host=unit_byte};
        if(voiles_utf8_entry(&machine) || q.index<=before || (q.index<length && q.budget)) abort();
    }
#endif
    return q.valid;
}
