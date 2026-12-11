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
    const unsigned char *data;
    size_t remaining;
} SourceUnit;

extern int64_t voiles_utf8_entry(SeedMachine *);

static int64_t unit_byte(void *context,const char *op,const char *arg) {
    SourceUnit *unit=context;
    if(strcmp(op,"unit_byte") || !arg || !*arg || arg[1] || *arg<'0' || *arg>'3') abort();
    size_t index=(size_t)(*arg-'0');
    return index<unit->remaining ? unit->data[index] : -1;
}

int voiles_check_encoding(const char *path,const char *data,size_t length) {
    int valid=1;
    size_t line=1,column=1,last=0;
    for(size_t i=0;i<length;) {
        unsigned char lead=(unsigned char)data[i];
        if(lead<128) {
            ++i;
            continue;
        }
        SourceUnit unit={(const unsigned char *)data+i,length-i};
        SeedMachine machine={.context=&unit,.host=unit_byte};
        int width=(int)voiles_utf8_entry(&machine);
        if(width<0) {
            size_t rows,bytes;
            voiles_position(data+last,data+i,&rows,&bytes);
            column=rows==1 ? column+bytes-1 : bytes;
            line+=rows-1;
            last=i;
            fprintf(stderr,"%s:%zu:%zu: 詞彙錯誤: %s\n",path,line,column,
                    width==-3 ? "來源包含首版不接受的 U+FFFD 字元" : "來源包含非法 UTF-8 位元組");
            valid=0;
            width=-width;
        }
        i+=(size_t)width;
    }
    return valid;
}
