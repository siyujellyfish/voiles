/* Evaluate the discriminator once. An if-chain preserves surrounding loop targets. */
#ifdef VOILES_DIAGNOSTIC
typedef struct { uint64_t magnitude,limit; unsigned base,value; size_t budget; } CaseScan;
static int64_t case_scan_host(void *context,const char *op,const char *key) {
    CaseScan *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 17;
    if(!strcmp(key,"case_next")) {
        int step=scan_step(&q->budget,word(*cursor));
        if(step!=1) return step;
        char c=*cursor++;
        q->value=digit(c)?(unsigned)(c-'0'):c>='a' && c<='f'?(unsigned)(c-'a'+10):
                 c>='A' && c<='F'?(unsigned)(c-'A'+10):16;
        return 1;
    }
    if(!strcmp(key,"case_valid")) return q->value<q->base;
    if(!strcmp(key,"case_overflow")) return q->magnitude>(q->limit-q->value)/q->base;
    if(!strcmp(key,"case_commit")) { q->magnitude=q->magnitude*q->base+q->value; return 0; }
    abort();
}
static uint64_t scan_case_magnitude(unsigned base,uint64_t limit,int initializer,const char *literal) {
    CaseScan q={.base=base,.limit=limit};
    SeedMachine machine={.context=&q,.host=case_scan_host};
    int64_t result=run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&cursor,SCAN_MORE,0);
    if(result==2 && initializer && program_diagnostics && !single_source_io) {
        cursor=literal; error("語法錯誤: 整數初值超出範圍");
    }
    if(result==1 || result==2) value_failure("無效整數模式");
    if(result || word(*cursor)) abort();
    return q.magnitude;
}
#endif
static int64_t case_integer(int initializer) {
    int negative=take("-");
    space();
    const char *literal=cursor;
    unsigned base=10;
    if(cursor[0]=='0' && cursor[1]=='x') { base=16; cursor+=2; }
    else if(cursor[0]=='0' && digit(cursor[1])) error("整數常值前導零");
    const char *start=cursor;
    uint64_t limit=(uint64_t)INT64_MAX+negative;
#ifdef VOILES_DIAGNOSTIC
    uint64_t magnitude=scan_case_magnitude(base,limit,initializer,literal);
#else
    uint64_t magnitude=0;
    while(word(*cursor)) {
        char c=*cursor++;
        unsigned value=digit(c)?(unsigned)(c-'0'):c>='a' && c<='f'?(unsigned)(c-'a'+10):
                       c>='A' && c<='F'?(unsigned)(c-'A'+10):16;
        if(value>=base || magnitude>(limit-value)/base) {
            if(initializer && program_diagnostics && !single_source_io && value<base) {
                cursor=literal; error("語法錯誤: 整數初值超出範圍");
            }
            value_failure("無效整數模式");
        }
        magnitude=magnitude*base+value;
    }
#endif
    if(cursor==start) error("模式需要整數常值");
    if(magnitude>(uint64_t)INT64_MAX) return INT64_MIN;
    return negative?-(int64_t)magnitude:(int64_t)magnitude;
}

typedef struct {
    DiagnosticSite site;
    Names entry, joined;
    int64_t *labels, value;
    size_t count, capacity, low, high, middle;
    int resume, boolean, reachable;
} PatternFrame;

static void insert_pattern(PatternFrame *p) {
    if(p->count==p->capacity) {
        if(p->capacity>SIZE_MAX/2/sizeof *p->labels) error("模式表過大");
        size_t capacity=p->capacity ? p->capacity*2 : 16;
        int64_t *more=realloc(p->labels,capacity*sizeof *more);
        if(!more) error("記憶體不足");
        p->labels=more;
        p->capacity=capacity;
    }
    if(p->low<p->count)
        memmove(p->labels+p->low+1,p->labels+p->low,(p->count-p->low)*sizeof *p->labels);
    p->labels[p->low]=p->value;
    ++p->count;
}

static int pattern_action(PatternFrame *p,const char *key) {
    if(!strcmp(key,"resume")) return p->resume;
    if(!strcmp(key,"begin")) {
        statement_site();
        p->site=diagnostic; p->site.role=VALUE_EFFECT;
        expect("match"); expect("(");
        fputs("{\n",out);
    } else if(!strcmp(key,"bool_name")) return bool_name(peek_word());
    else if(!strcmp(key,"boolean")) {
        p->boolean=1;
        boolean_expression(); fputs("int64_t subject=done || part;\n",out);
    } else if(!strcmp(key,"number")) {
        native_sum(0); fputs("int64_t subject=operand_0;\n",out);
    } else if(!strcmp(key,"open")) {
        expect(")"); expect("{");
    } else if(!strcmp(key,"is_bool")) return p->boolean;
    else if(!strcmp(key,"has_labels")) return p->count!=0;
    else if(!strcmp(key,"pair")) return p->count==2;
    else if(!strcmp(key,"reachable")) return p->reachable;
    else if(!strcmp(key,"case")) {
        if(!take("case")) return 0;
        diagnostic=p->site;
        p->low=0; p->high=p->count;
        return 1;
    } else if(!strcmp(key,"else")) fputs("else ",out);
    else if(!strcmp(key,"wildcard")) return take("_");
    else if(!strcmp(key,"integer")) p->value=case_integer(0);
    else if(!strcmp(key,"true")) { expect("true"); p->value=1; }
    else if(!strcmp(key,"false")) { expect("false"); p->value=0; }
    else if(!strcmp(key,"search")) return p->low<p->high;
    else if(!strcmp(key,"compare")) {
        p->middle=p->low+(p->high-p->low)/2;
        int64_t item=p->labels[p->middle];
        return (p->value>item)-(p->value<item);
    } else if(!strcmp(key,"lower")) p->high=p->middle;
    else if(!strcmp(key,"upper")) p->low=p->middle+1;
    else if(!strcmp(key,"label")) {
        insert_pattern(p);
        if(p->value==INT64_MIN) fputs("if(subject==INT64_MIN)",out);
        else fprintf(out,"if(subject==INT64_C(%" PRId64 "))",p->value);
    } else if(!strcmp(key,"snapshot")) p->entry=copy_pending();
    else if(!strcmp(key,"body")) {
        if(!at("{")) value_failure("{");
        fputs("{\n",out);
        SourceSpan outer=diagnostic.pattern;
        diagnostic.pattern=p->site.origin;
        int terminal=flow_block((TextRestore){p->site.origin,value_messages[VALUE_EFFECT].plain});
        diagnostic.pattern=outer;
        return terminal;
    } else if(!strcmp(key,"join")) {
        p->reachable=1;
        join_pending(&p->joined,&uninitialized,0,0);
    } else if(!strcmp(key,"restore")) {
        fputs("}\n",out);
        restore_pending(p->entry);
        p->entry=(Names){0};
    } else if(!strcmp(key,"complete")) {
        /* 已窮盡才用所有續行臂的聯集取代入口；否則未命中的路徑保留整份入口。 */
        restore_pending(p->joined);
        p->joined=(Names){0};
    } else abort();
    return 0;
}

#ifdef VOILES_PATTERNS
#include "seed_machine.h"
extern int64_t voiles_patterns_entry(SeedMachine *);
static int64_t pattern_host(void *context,const char *op,const char *key) {
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"pattern_action")) return pattern_action(context,key);
    abort();
}
static int parse_patterns(PatternFrame *p) {
    SeedMachine machine={.context=p,.host=pattern_host};
    return (int)run_source_unit(voiles_patterns_entry,machine,&p->resume,3);
}
#else
static int parse_patterns(PatternFrame *p) {
    pattern_action(p,"begin");
    int boolean=at("true") || at("false") || bool_name(peek_word());
    pattern_action(p,boolean?"boolean":"number");
    pattern_action(p,"open");
    int wildcard=0;
    while(pattern_action(p,"case")) {
        if(wildcard) return -1;
        if(p->count) pattern_action(p,"else");
        wildcard=pattern_action(p,"wildcard");
        if(wildcard && boolean && p->count==2) return -4;
        if(!wildcard) {
            pattern_action(p,!boolean?"integer":at("true")?"true":"false");
            while(pattern_action(p,"search")) {
                int order=pattern_action(p,"compare");
                if(!order) return -2;
                pattern_action(p,order<0?"lower":"upper");
            }
            pattern_action(p,"label");
        }
        pattern_action(p,"snapshot");
        if(!pattern_action(p,"body")) pattern_action(p,"join");
        pattern_action(p,"restore");
    }
    if(!p->count && !wildcard) return -3;
    if(!wildcard && !(boolean && p->count==2)) return 0;
    pattern_action(p,"complete");
    return p->reachable?1:2;
}
#endif

static int native_match(void) {
    PatternFrame frame={0};
    int result=parse_patterns(&frame);
    if(public_cli && !single_source_io && !host_imported) {
        if(result==-1) {
            cursor-=sizeof("case")-1;
            error("語法錯誤: 需要 case，且預設分支只能出現在末尾");
        }
        if(result==-3) error("語法錯誤: match 需要至少一個 case");
    }
    if(result==-1) error("萬用模式必須是最後一臂");
    if(result==-2) value_failure("重複模式");
    if(result==-3) error("缺少模式");
    if(result==-4) value_failure("布林模式已窮盡");
    expect("}"); free(frame.labels); free(frame.joined.items);
    if(result==2) fputs("__builtin_unreachable();\n",out);
    fputs("}\n",out);
    return result==2;
}
