/* 以真實宿主核對四種續讀契約，另用獨立位址確認每筆資源只釋放一次。 */
#define _XOPEN_SOURCE 700
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef VOILES_DIAGNOSTIC
#include <errno.h>
static int interrupts, failure;
static pid_t test_wait(pid_t pid,int *status,int options) {
    assert(pid==42 && options==0);
    if(interrupts) { --interrupts; errno=EINTR; return -1; }
    if(failure) { errno=failure; return -1; }
    *status=7<<8;
    return pid;
}
#define waitpid test_wait
#include "platform_unit.h"
#undef waitpid

static void check_platform(void) {
    ChildWait child={.pid=42};
    interrupts=4098;
    assert(!run_segments((SegmentRun){.step=wait_segment,.frame=&child}));
    assert(!interrupts && WIFEXITED(child.status) && WEXITSTATUS(child.status)==7);
    interrupts=2049;
    failure=ECHILD;
    assert(run_segments((SegmentRun){.step=wait_segment,.frame=&child})==ECHILD);
    assert(!interrupts);

    char block[8192],readback[8192];
    BodyCopy copy={tmpfile(),tmpfile()};
    assert(copy.input && copy.output);
    for(int i=0;i<2050;i++) {
        memset(block,i,sizeof block);
        assert(fwrite(block,1,sizeof block,copy.input)==sizeof block);
    }
    assert(fputc(42,copy.input)==42);
    rewind(copy.input);
    assert(!run_segments((SegmentRun){.step=copy_segment,.frame=&copy}));
    rewind(copy.output);
    for(int i=0;i<2050;i++) {
        memset(block,i,sizeof block);
        assert(fread(readback,1,sizeof readback,copy.output)==sizeof readback);
        assert(!memcmp(block,readback,sizeof block));
    }
    assert(fgetc(copy.output)==42 && fgetc(copy.output)==EOF && feof(copy.output));
    fclose(copy.output);
    rewind(copy.input);
    copy.output=fmemopen(readback,16,"w");
    assert(copy.output && !setvbuf(copy.output,NULL,_IONBF,0));
    assert(run_segments((SegmentRun){.step=copy_segment,.frame=&copy})==COPY_WRITE_ERROR);
    fclose(copy.input);
    fclose(copy.output);
    copy=(BodyCopy){fopen("/dev/null","w"),tmpfile()};
    assert(copy.input && copy.output);
    assert(run_segments((SegmentRun){.step=copy_segment,.frame=&copy})==COPY_READ_ERROR);
    fclose(copy.input);
    fclose(copy.output);
}
#endif

static void observe_free(void *);
#define free observe_free
#define VOILES_SOURCE_DRIVER
#define main unused_seed_main
#include "seed.c"
#undef main
#undef free
#include "indexed_unit.h"
#include "scan_unit.h"
#include "event_unit.h"

enum { MAX_ROWS=4097, MAX_ITEMS=13*MAX_ROWS };
static Span cells[MAX_ITEMS];
static unsigned char released[MAX_ITEMS];
static size_t created, dropped;

static Span *item(void) {
    assert(created<MAX_ITEMS);
    return &cells[created++];
}

static void observe_free(void *p) {
    if(!p) return;
    uintptr_t offset=(uintptr_t)p-(uintptr_t)cells;
    assert(offset<sizeof cells && offset%sizeof *cells==0);
    size_t id=offset/sizeof *cells;
    assert(id<created && !released[id]);
    released[id]=1;
    ++dropped;
}

static void check_tables(size_t a,size_t b,size_t c,size_t d) {
    created=dropped=0;
    memset(released,0,sizeof released);
    partial_count=a; record_count=b; signature_count=c; module_names.count=d;
    partials=calloc(a,sizeof *partials);
    records=calloc(b,sizeof *records);
    signatures=calloc(c,sizeof *signatures);
    modules=calloc(d,sizeof *modules);
    assert((!a || partials) && (!b || records) && (!c || signatures) && (!d || modules));
    for(size_t i=0;i<a;i++) partials[i].pending.items=item();
    for(size_t i=0;i<b;i++) {
        records[i].types.items=item(); records[i].constants.items=item();
        records[i].fields.items=item(); records[i].defaults.items=item();
    }
    for(size_t i=0;i<c;i++) {
        signatures[i].names.items=item(); signatures[i].types.items=item();
    }
    for(size_t i=0;i<d;i++) {
        SeedModule *m=&modules[i];
        m->qualifiers.items=item(); m->aliases.items=item();
        m->symbols.items=item(); m->owners.items=item();
        m->path=i?(const char *)item():"entry.voil";
        m->data=i?(const char *)item():"fn main()->int{return 0}";
    }
    release_table_rows();
    assert(!partial_count && !record_count && !signature_count && !module_names.count);
    assert(created==dropped);
    release_table_rows();
    assert(created==dropped);
    free(partials); free(records); free(signatures); free(modules);
    partials=NULL; records=NULL; signatures=NULL; modules=NULL;
}

/* 每次重入都應取得新的機器步數，位置仍由原框架持有。 */
enum Fault { VALID, SHORT, LIMIT, OVER, FALSE_PAUSE, LOST_PAUSE, EARLY, STUCK, REVERSE,
             NO_PROGRESS, RETREAT, ZERO_WIDTH, NO_RESUME };
/* 首段加上一次完整續讀批次，最後多留兩個方向檢查的哨位。 */
enum { BATCH_END=2048*(1+2048) };
static char bytes[BATCH_END+3];
typedef struct {
    size_t n,end,limit,calls,budget;
    int backwards,resume;
    enum Fault mode;
    EventBudget events;
    const char *next;
} Probe;
static Probe *enter(SeedMachine *m) {
    Probe *s=m->context;
    if(m->steps) _Exit(70);
    ++m->steps; ++s->calls;
    return s;
}
static int64_t bounded(SeedMachine *m) {
    Probe *s=enter(m);
    s->n=s->limit;
    if(s->mode==SHORT) s->n--;
    if(s->mode==LIMIT) s->limit++;
    if(s->mode==OVER) s->n++;
    return 0;
}
static int64_t event(SeedMachine *m) {
    Probe *s=enter(m);
    if(s->mode==FALSE_PAUSE) return -2;
    while(s->n<s->end) {
        if(!take_event(&s->events)) return s->mode==LOST_PAUSE?0:-2;
        ++s->n;
    }
    return 0;
}
static int64_t scan(SeedMachine *m) {
    Probe *s=enter(m);
    if(s->mode==EARLY) { ++s->next; return SCAN_MORE; }
    if(s->mode==STUCK) { s->budget=0; return SCAN_MORE; }
    if(s->mode==REVERSE) { s->budget=0; --s->next; return SCAN_MORE; }
    for(;;) {
        int v=scan_step(&s->budget,s->n<s->end);
        if(v!=1) return v;
        s->next+=s->backwards?-1:1;
        ++s->n;
    }
}
static int64_t parse(SeedMachine *m) {
    Probe *s=enter(m);
    if(s->mode==NO_PROGRESS) return 99;
    if(s->mode==RETREAT) { --cursor; return 99; }
    if(s->resume!=(s->calls!=1)) _Exit(71);
    size_t left=s->end-s->n,k=left>2048?2048:left;
    cursor+=k;
    s->n+=k;
    return left>k?99:0;
}

static void probe(size_t end,enum Fault mode) {
    Probe s={.end=end,.mode=mode};
    SeedMachine m={.context=&s};
    size_t calls=(end+2047)/2048;
    if(run_indexed_unit(bounded,m,&s.n,&s.limit,end,mode==ZERO_WIDTH?0:2048) ||
       s.calls!=calls || s.n!=end) _Exit(72);
    if(!calls) calls=1;
    s.n=s.calls=0;
    if(run_event_unit(event,m,&s.events) || s.calls!=calls || s.n!=end) _Exit(73);
    for(int r=0;r<=1;r++) {
        s.n=s.calls=0; s.backwards=r;
        s.next=bytes+1+(r?end:0);
        if(run_scan_unit(scan,m,&s.budget,&s.next,SCAN_MORE,r) || s.calls!=calls ||
           s.n!=end || s.next!=bytes+1+(r?0:end)) _Exit(74);
    }
    s.n=s.calls=0; cursor=bytes+1;
    if(run_source_unit(parse,m,mode==NO_RESUME?NULL:&s.resume,99) ||
       s.calls!=calls || s.n!=end || cursor!=bytes+1+end) _Exit(75);
}

/* 即使在批次末端提前命中，結果也不能被續讀旗標截斷或誤判。 */
static int64_t early_hit(SeedMachine *m) {
    Probe *s=enter(m);
    s->n=s->limit;
    return s->calls==s->end ? INT64_MIN : 0;
}

/* 超過單機五十萬步，並在外層換批前嵌入一個有獨立額度的巡覽。 */
static int64_t nested_batch(SeedMachine *m) {
    Probe *s=enter(m);
    if(s->calls==2049) {
        Probe inner={.end=4098};
        SeedMachine machine={.context=&inner};
        assert(run_indexed_unit(early_hit,machine,&inner.n,&inner.limit,5000,1)==INT64_MIN);
        assert(inner.calls==inner.end);
    }
    s->n=s->limit;
    return 0;
}

#ifdef VOILES_DIAGNOSTIC
static void invalid_batch(int mode) {
    SegmentRun run={.pending=mode!=2};
    SegmentDriver driver={.run=&run,.count=mode==0 ? 2047 : 2048};
    segment_host(&driver,"diagnostic_fact",mode==1 ? "segment_next" : "segment_batch");
}
#endif

int main(void) {
    Probe long_run={.end=1048578};
    SeedMachine machine={.context=&long_run};
    assert(!run_indexed_unit(nested_batch,machine,&long_run.n,&long_run.limit,long_run.end,1));
    assert(long_run.calls==long_run.end && long_run.n==long_run.end);
#ifdef VOILES_DIAGNOSTIC
    check_platform();
#endif
    for(size_t hit=2048;hit<=2050;hit++) {
        Probe s={.end=hit};
        SeedMachine m={.context=&s};
        assert(run_indexed_unit(early_hit,m,&s.n,&s.limit,5000,1)==INT64_MIN);
        assert(s.calls==hit && s.n==hit);
    }
    probe(BATCH_END-1,VALID);
    probe(BATCH_END,VALID);
    probe(BATCH_END+1,VALID);
    const size_t sizes[]={0,1,2047,2048,2049,4095,4096,4097,8192,8193};
    for(size_t i=0;i<sizeof sizes/sizeof *sizes;i++) {
        size_t n=sizes[i];
        probe(n,VALID);
        if(n>MAX_ROWS) continue;
        check_tables(n,n,n,n);
        check_tables(n,0,0,0); check_tables(0,n,0,0);
        check_tables(0,0,n,0); check_tables(0,0,0,n);
    }
    check_tables(1,2047,2048,1);
    check_tables(2047,2,2046,2);
    /* 異常續讀必須被拒絕，不能退化成重複讀取或靜默結束。 */
    int last=NO_RESUME;
#ifdef VOILES_DIAGNOSTIC
    last+=3;
#endif
    for(int i=SHORT;i<=last;i++) {
        pid_t child=fork();
        if(child==0) {
            struct rlimit limit={0,0};
            if(setrlimit(RLIMIT_CORE,&limit)) _Exit(76);
            alarm(3);
#ifdef VOILES_DIAGNOSTIC
            if(i>NO_RESUME) invalid_batch(i-NO_RESUME-1);
            else
#endif
                probe(4097,i);
            _Exit(77);
        }
        int status;
        assert(child>0 && waitpid(child,&status,0)==child);
        assert(WIFSIGNALED(status) && WTERMSIG(status)==SIGABRT);
    }
    puts("續讀契約與四表釋放核對通過");
}
