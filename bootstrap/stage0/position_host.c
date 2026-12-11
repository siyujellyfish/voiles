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
