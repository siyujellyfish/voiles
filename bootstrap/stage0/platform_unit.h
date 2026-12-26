#ifndef VOILES_PLATFORM_UNIT_H
#define VOILES_PLATFORM_UNIT_H
#include "segment_unit.h"
#include <errno.h>
#include <sys/wait.h>

/* 只重試 EINTR，保存其他錯誤供離開驅動後回報。 */
typedef struct { pid_t pid; int status; } ChildWait;
static inline int wait_segment(SegmentRun *s) {
    ChildWait *child=s->frame;
    if(waitpid(child->pid,&child->status,0)!=-1) return 0;
    if(errno==EINTR) return 1;
    s->result=errno;
    return 0;
}

/* 只在成功寫完非空區塊後續讀。讀取失敗與短寫分開回報。 */
typedef struct { FILE *input,*output; } BodyCopy;
enum { COPY_READ_ERROR=1, COPY_WRITE_ERROR=2 };
static inline int copy_segment(SegmentRun *s) {
    BodyCopy *copy=s->frame;
    char buf[8192];
    size_t n=fread(buf,1,sizeof buf,copy->input);
    if(n && fwrite(buf,1,n,copy->output)!=n) s->result=COPY_WRITE_ERROR;
    else if(ferror(copy->input)) s->result=COPY_READ_ERROR;
    else return n!=0;
    return 0;
}
#endif
