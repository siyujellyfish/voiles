/* Evaluate the discriminator once. An if-chain preserves surrounding loop targets. */
#ifdef VOILES_DIAGNOSTIC
typedef struct { uint64_t magnitude,limit; unsigned base,value; size_t budget; } CaseScan;
static int64_t case_scan_host(void *context,const char *op,const char *key) {
    CaseScan *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 17;
    if(!strcmp(key,"case_next")) {
        if(!q->budget || !word(*cursor)) return 0;
        --q->budget;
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
    while(word(*cursor)) {
        const char *before=cursor;
        q.budget=2048;
        SeedMachine machine={.context=&q,.host=case_scan_host};
        int64_t result=voiles_diagnostic_entry(&machine);
        if(result==2 && initializer && program_diagnostics && !single_source_io) {
            cursor=literal; error("語法錯誤: 整數初值超出範圍");
        }
        if(result==1 || result==2) value_failure("無效整數模式");
        if(result || cursor<=before || (word(*cursor) && q.budget)) abort();
    }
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
    size_t count, index;
} PatternFrame;

static int pattern_action(PatternFrame *p,const char *key) {
    if(!strcmp(key,"subject")) {
        statement_site();
        p->site=diagnostic; p->site.role=VALUE_EFFECT;
        expect("match"); expect("(");
        fputs("{\n",out);
        int boolean=at("true") || at("false") || bool_name(peek_word());
        if(boolean) { boolean_expression(); fputs("int64_t subject=done || part;\n",out); }
        else { native_sum(0); fputs("int64_t subject=operand_0;\n",out); }
        expect(")"); expect("{");
        p->entry=copy_pending();
        return boolean;
    }
    if(!strcmp(key,"case")) {
        if(!take("case")) return 0;
        diagnostic=p->site;
        return 1;
    }
    if(!strcmp(key,"wildcard")) {
        if(p->count) fputs("else ",out);
        p->index=0;
        return take("_");
    }
    if(!strcmp(key,"integer")) p->value=case_integer(0);
    else if(!strcmp(key,"true")) { expect("true"); p->value=1; }
    else if(!strcmp(key,"false")) { expect("false"); p->value=0; }
    else if(!strcmp(key,"next")) return p->index<p->count;
    else if(!strcmp(key,"same")) return p->labels[p->index++]==p->value;
    else if(!strcmp(key,"label")) {
        int64_t *more=realloc(p->labels,(p->count+1)*sizeof *more);
        if(!more) error("記憶體不足");
        p->labels=more; p->labels[p->count++]=p->value;
        if(p->value==INT64_MIN) fputs("if(subject==INT64_MIN)",out);
        else fprintf(out,"if(subject==INT64_C(%" PRId64 "))",p->value);
    } else if(!strcmp(key,"body")) {
        if(!at("{")) value_failure("{");
        fputs("{\n",out);
        return flow_block();
    } else if(!strcmp(key,"join")) join_pending(&p->joined,&uninitialized,0,0);
    else if(!strcmp(key,"restore")) {
        fputs("}\n",out);
        restore_pending(p->entry); p->entry=copy_pending();
    } else abort();
    return 0;
}

#ifdef VOILES_PATTERNS
#include "seed_runtime.h"
extern int64_t voiles_patterns_entry(SeedMachine *);
static int64_t pattern_host(void *context,const char *op,const char *key) {
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"pattern_action")) return pattern_action(context,key);
    abort();
}
static int parse_patterns(PatternFrame *p) {
    SeedMachine machine={.context=p,.host=pattern_host};
    return (int)voiles_patterns_entry(&machine);
}
#else
static int parse_patterns(PatternFrame *p) {
    int boolean=pattern_action(p,"subject"), wildcard=0, reachable=0;
    while(pattern_action(p,"case")) {
        if(wildcard) return -1;
        wildcard=pattern_action(p,"wildcard");
        if(!wildcard) {
            pattern_action(p,!boolean?"integer":at("true")?"true":"false");
            while(pattern_action(p,"next")) if(pattern_action(p,"same")) return -2;
            pattern_action(p,"label");
        }
        if(!pattern_action(p,"body")) { reachable=1; pattern_action(p,"join"); }
        pattern_action(p,"restore");
    }
    if(!p->count && !wildcard) return -3;
    return wildcard || (boolean && p->count==2) ? (reachable?1:2) : 0;
}
#endif

static int native_match(void) {
    PatternFrame frame={0};
    int result=parse_patterns(&frame);
    if(result==-1) error("萬用模式必須是最後一臂");
    if(result==-2) value_failure("重複模式");
    if(result==-3) error("缺少模式");
    expect("}"); free(frame.labels); free(frame.entry.items);
    merge_pending(frame.joined,0,result!=0);
    if(result==2) fputs("__builtin_unreachable();\n",out);
    fputs("}\n",out);
    return result==2;
}
