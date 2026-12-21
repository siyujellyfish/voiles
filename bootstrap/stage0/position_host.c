#include <string.h>
#include "indexed_unit.h"
#ifndef VOILES_UTF8_REFERENCE
#include "scan_unit.h"
#endif

typedef struct {
    const unsigned char *data;
    size_t next,limit,start,line;
} Position;

extern int64_t voiles_position_entry(SeedMachine *);

static int64_t operate(void *context,const char *op,const char *arg) {
    Position *p=context;
    (void)arg;
    if(!strcmp(op,"source_byte")) return p->next==p->limit ? -1 : p->data[p->next++];
    if(!strcmp(op,"following_byte")) return p->data[p->next];
    if(!strcmp(op,"line_start")) { p->start=p->next; return 1; }
    abort();
}

static int64_t position_segment(SeedMachine *machine) {
    Position *p=machine->context;
    size_t before=p->next;
    int64_t breaks=voiles_position_entry(machine);
    if(breaks<0 || (uint64_t)breaks>p->limit-before) abort();
    p->line+=(size_t)breaks;
    return 0;
}

/* 來源以 NUL 結尾。CR 位於段末或目標位置之前時，仍可預讀下一位。 */
void voiles_position(const char *source,const char *offset,size_t *line,size_t *column) {
    size_t end=(size_t)(offset-source);
    Position p={.data=(const unsigned char *)source,.line=1};
    SeedMachine machine={.context=&p,.host=operate};
    if(run_indexed_unit(position_segment,machine,&p.next,&p.limit,end,8192)) abort();
    *line=p.line;
    *column=end-p.start+1;
}

typedef struct {
    const char *path,*next,*end,*last;
    size_t budget,line,column;
    int valid,mode;
    void (*collect)(const char *,int);
} EncodingScan;

extern int64_t voiles_utf8_entry(SeedMachine *);

static void encoding_report(EncodingScan *q,int width) {
    if(q->collect) {
        q->collect(q->next,width);
        q->valid=0;
        return;
    }
    size_t rows,bytes;
    voiles_position(q->last,q->next,&rows,&bytes);
    q->column=rows==1 ? q->column+bytes-1 : bytes;
    q->line+=rows-1;
    q->last=q->next;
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
        return offset<(size_t)(q->end-q->next) ? (unsigned char)q->next[offset] : -1;
    }
#ifndef VOILES_UTF8_REFERENCE
    if(!strcmp(arg,"next")) return scan_byte(&q->budget,q->next,q->end);
    if(!strcmp(arg,"bad1")) { encoding_report(q,-1); return 0; }
    if(!strcmp(arg,"bad3")) { encoding_report(q,-3); return 0; }
    if(!strncmp(arg,"advance",7) && arg[7]>='1' && arg[7]<='4' && !arg[8]) {
        size_t width=(size_t)(arg[7]-'0');
        if(width>(size_t)(q->end-q->next)) abort();
        q->next+=width;
        return 0;
    }
#endif
    abort();
}

int voiles_scan_encoding(const char *path,const char *data,size_t length,void (*collect)(const char *,int)) {
    if(!length) return 1;
    EncodingScan q={.path=path,.next=data,.end=data+length,.last=data,.line=1,.column=1,.valid=1,.collect=collect};
#ifdef VOILES_UTF8_REFERENCE
    /* 舊宿主逐碼點迴圈僅供同核心獨立比較，不進入正式編譯組態。 */
    while(q.next<q.end) {
        unsigned char lead=(unsigned char)*q.next;
        if(lead<128) { ++q.next; continue; }
        SeedMachine machine={.context=&q,.host=unit_byte};
        int width=(int)voiles_utf8_entry(&machine);
        if(width<0) { encoding_report(&q,width); width=-width; }
        q.next+=(size_t)width;
    }
#else
    q.mode=1;
    SeedMachine machine={.context=&q,.host=unit_byte};
    if(run_scan_unit(voiles_utf8_entry,machine,&q.budget,&q.next,SCAN_MORE,0) || q.next!=q.end) abort();
#endif
    return q.valid;
}

int voiles_check_encoding(const char *path,const char *data,size_t length) {
    return voiles_scan_encoding(path,data,length,NULL);
}
