/* Unicode 表的主機介面負責逐行讀取、游標與輸出緩衝。 */
#define _POSIX_C_SOURCE 200809L
#include <string.h>
#include "seed_machine.h"

typedef struct {
    char *line;
    size_t capacity, row, next, end;
    FILE *output;
} TableInput;

extern int64_t voiles_seed_entry(SeedMachine *);

static int64_t operate(void *context,const char *op,const char *key) {
    TableInput *t=context;
    if(!strcmp(op,"scan_step") && !strcmp(key,"line")) {
        ssize_t n=getline(&t->line,&t->capacity,stdin);
        ++t->row;
        if(n<0) return feof(stdin) && !ferror(stdin) ? 0 : -1;
        if(memchr(t->line,0,(size_t)n)) return -1;
        t->next=0;
        t->end=(size_t)n;
        if(t->end && t->line[t->end-1]=='\n') --t->end;
        if(t->end && t->line[t->end-1]=='\r') --t->end;
        return 1;
    }
    if(!strcmp(op,"source_byte")) {
        if(t->next==t->end) return -1;
        return (unsigned char)t->line[t->next++];
    }
    if(!strcmp(op,"at_end")) return t->next==t->end;
    if(!strcmp(op,"scan_take")) {
        size_t n=strlen(key);
        if(n>t->end-t->next || memcmp(t->line+t->next,key,n)) return 0;
        t->next+=n;
        return 1;
    }
    if(!strcmp(op,"emit")) return fputs(key,t->output)==EOF;
    abort();
}

/* 三張表全部驗證後才寫出標頭，避免留下部分可用的範圍。 */
int main(void) {
    char *data=NULL;
    size_t size=0;
    TableInput input={.output=open_memstream(&data,&size)};
    if(!input.output) { perror("open_memstream"); return 1; }
    SeedMachine machine={.context=&input,.host=operate};
    int failed=voiles_seed_entry(&machine)!=0;
    if(failed) fprintf(stderr,"Unicode 表第 %zu 行資料無效或不完整\n",input.row);
    if(fclose(input.output)) failed=1;
    if(!failed && (fwrite(data,1,size,stdout)!=size || fflush(stdout))) failed=1;
    free(data);
    free(input.line);
    return failed;
}
