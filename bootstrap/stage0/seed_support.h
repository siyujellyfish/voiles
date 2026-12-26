/* Linux x86-64：以 C 原始碼建立的初始編譯器，只接受編譯器來源所需的小型文法。 */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *p; size_t n; } Span;
typedef struct { Span *items; size_t count, capacity; } Names;
static const char *file, *source, *cursor;
static int seed_returns_bool, program_diagnostics;
static int rust, host_imported, public_cli, single_source_io;
static const char *return_site;
static FILE *out;
static Names functions, calls, locals, mutable_slots, borrowed_text_reads;
static Span pending_local;
static Names shared_ints;
static Span qualified_module;
static Names imported_symbols, imported_aliases;
static size_t imported_text_count;
static int reading_imported_entry;
static unsigned nesting;
static struct { size_t ints, vars, constants, moves, expired, node_moves, pending_text; } scope_base[192];

#ifdef VOILES_SOURCE_POSITION
extern void voiles_position(const char *,const char *,size_t *,size_t *);
#else
/* Only the initial C seed needs the bootstrap implementation. */
static void voiles_position(const char *start,const char *end,size_t *line,size_t *column) {
    *line=1; *column=1;
    for(const char *p=start;p<end;++p) {
        if(*p=='\n' || (*p=='\r' && p[1]!='\n')) { ++*line; *column=1; }
        else ++*column;
    }
}
#endif
/* 產碼時同一來源通常向前讀。後序輸出的外層運算子可能稍早，
   留一個較早的座標供回查。來源切換或更早的位置從檔首重算。 */
typedef struct { const char *at; size_t line, column; } SitePosition;
#ifdef VOILES_DIAGNOSTIC
#include "seed_machine.h"
extern int64_t voiles_diagnostic_entry(SeedMachine *);
typedef struct { const char *site,*latest,*earlier; } PositionQuery;
static int64_t position_query_host(void *context,const char *op,const char *key) {
    const PositionQuery *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 27;
    if(!strcmp(key,"before_latest")) return q->site<q->latest;
    if(!strcmp(key,"before_earlier")) return q->site<q->earlier;
    if(!strcmp(key,"anchor_gap")) return q->latest-q->earlier;
    abort();
}
#endif
static SitePosition emitted_position(const char *site) {
    static const char *base;
    static SitePosition latest, earlier;
    if(base!=source) {
        base=source;
        earlier=latest=(SitePosition){source,1,1};
    }
    if(site==latest.at) return latest;
#ifdef VOILES_DIAGNOSTIC
    PositionQuery q={site,latest.at,earlier.at};
    SeedMachine machine={.context=&q,.host=position_query_host};
    int64_t slot=voiles_diagnostic_entry(&machine);
    if(slot<0 || slot>3) abort();
    SitePosition from=slot==0 ? (SitePosition){source,1,1} : slot==1 ? earlier : latest;
    int rotate=slot==3;
#else
    SitePosition from=latest;
    if(site<latest.at) from=site>=earlier.at ? earlier : (SitePosition){source,1,1};
    int rotate=latest.at-earlier.at>=512;
#endif
    if(site==from.at) return from;
    size_t rows,bytes;
    voiles_position(from.at,site,&rows,&bytes);
    SitePosition result={site,from.line+rows-1,rows==1 ? from.column+bytes-1 : bytes};
    if(site>latest.at) {
        if(rotate) earlier=latest;
        latest=result;
    }
    return result;
}

static const char *separator_error(const char *input,const char **site,const char *reason);
static inline void report_at(const char *path,const char *input,const char *site,const char *reason) {
    size_t line,column;
    reason=separator_error(input,&site,reason);
    voiles_position(input,site,&line,&column);
    fprintf(stderr,"%s:%zu:%zu: %s\n",path,line,column,reason);
}
static inline void error(const char *reason) {
    report_at(file,source,cursor,reason);
    exit(1);
}
static inline int first(char c) { return (c>='a'&&c<='z') || (c>='A'&&c<='Z') || c=='_'; }
static inline int digit(char c) { return c>='0' && c<='9'; }
static inline int word(char c) { return first(c) || digit(c); }
static inline int same(Span a,Span b) { return a.n==b.n && !memcmp(a.p,b.p,a.n); }
static inline int is(Span a,const char *s) { return same(a,(Span){s,strlen(s)}); }
static const char *last_emitted_site, *condition_site;
static unsigned loop_depth;
#include "diagnostic.h"
#ifdef VOILES_LOCAL_RULES
static size_t fixed_name_id(Span,const char *const *,size_t);
#endif
#ifdef VOILES_DIAGNOSTIC
static int64_t keyword_host(void *context,const char *op,const char *key) {
    Span *name=context;
    if(!strcmp(op,"diagnostic_word")) return is(*name,key);
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 25;
    if(!strcmp(key,"name_width")) return name->n;
    abort();
}
static inline int keyword(Span result) {
    SeedMachine machine={.context=&result,.host=keyword_host};
    return (int)voiles_diagnostic_entry(&machine);
}
#else
static inline int keyword(Span result) {
    static const char *const words[]={
        "fn","const","var","share","if","else","return","true","false","struct",
        "async","while","for","import","and","or","not","is","none","break",
        "continue","try","except"
    };
#ifdef VOILES_LOCAL_RULES
    return fixed_name_id(result,words,sizeof words/sizeof words[0])!=0;
#else
    for(size_t i=0;i<sizeof words/sizeof words[0];i++)
        if(is(result,words[i])) return 1;
    return 0;
#endif
}
#endif
#include "token_input.h"
static inline void space(void) {
    if(tokens) {
        cursor=source+current_token()->start;
        return;
    }
    skip_source_trivia();
}
/* 已越過開頭引號。寬鬆探測停在結尾引號，嚴格種子模式保留原 ASCII 及跳脫限制。 */
#ifdef VOILES_DIAGNOSTIC
#include "scan_unit.h"
typedef struct { size_t budget; int recover, strict; } QuotedScan;
static int64_t quoted_host(void *context,const char *op,const char *key) {
    QuotedScan *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return q->strict ? 4 : 3;
    if(!strcmp(key,"quote_next")) {
        if(!q->budget) return 0;
        --q->budget;
        return 1;
    }
    if(!strcmp(key,"quote_byte")) return (unsigned char)*cursor;
    if(!strcmp(key,"quote_recover")) return q->recover;
    if(!strcmp(key,"quote_has_next")) return cursor[1]!=0;
    if(!strcmp(key,"quote_advance")) { ++cursor; return 0; }
    abort();
}
static int scan_quoted_mode(int recover,int strict) {
    QuotedScan q={.recover=recover,.strict=strict};
    SeedMachine machine={.context=&q,.host=quoted_host};
    int64_t result=run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&cursor,0,0);
    if(result<1 || result>4) abort();
    return (int)result;
}
#endif
static int scan_quoted_body(int recover) {
#ifdef VOILES_DIAGNOSTIC
    return scan_quoted_mode(recover,0)==1;
#else
    while(*cursor && *cursor!='"') {
        if(recover && (*cursor=='\r' || *cursor=='\n')) return 0;
        if(*cursor=='\\' && cursor[1]) ++cursor;
        ++cursor;
    }
    return *cursor=='"';
#endif
}
static int scan_quoted_end(int recover) {
    if(!scan_quoted_body(recover)) return 0;
    ++cursor;
    return 1;
}
/* 名稱與數字跨度共用獨立游標，呼叫端決定是否提交解析位置。 */
#ifdef VOILES_DIAGNOSTIC
typedef struct { const char *next; size_t budget; int numeric; } SourceSpanScan;
static int64_t source_span_host(void *context,const char *op,const char *key) {
    SourceSpanScan *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 5;
    if(!strcmp(key,"span_numeric")) return q->numeric;
    if(!strcmp(key,"span_byte")) return q->budget ? (unsigned char)*q->next : -1;
    if(!strcmp(key,"span_advance") && q->budget && *q->next) {
        --q->budget;
        ++q->next;
        return 0;
    }
    abort();
}
#endif
static const char *scan_source_span(const char *start,int numeric) {
#ifdef VOILES_DIAGNOSTIC
    SourceSpanScan q={.next=start,.numeric=numeric};
    SeedMachine machine={.context=&q,.host=source_span_host};
    if(run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&q.next,2,0)) abort();
    return q.next;
#else
    const char *p=start;
    while(numeric ? digit(*p) : word(*p)) ++p;
    return p;
#endif
}
/* Quoted content is one unit even when scanning without compact tokens. */
static inline int scan_seed_symbol(const char *unterminated) {
    space();
    unsigned char c=(unsigned char)*cursor;
    if(!c) return 0;
    if(tokens) cursor=source+current_token()->end;
    else {
        ++cursor;
        if(c=='"') {
            if(!scan_quoted_end(0) && unterminated) error(unterminated);
        } else if(first(c)) {
            cursor=scan_source_span(cursor,0);
        } else if(digit(c)) {
            cursor=scan_source_span(cursor,1);
        }
    }
    return c;
}

typedef struct {
    size_t depth, group, budget;
    int previous, symbol, newline;
    const char *start;
} SeparatorScan;

#ifndef VOILES_DIAGNOSTIC
static int separator_step(SeparatorScan *q) {
    int newline=scan_source_trivia();
    if(newline<0 || !*cursor) return 0;
    q->start=cursor;
    int c=scan_seed_symbol(NULL);
    Span current={q->start,(size_t)(cursor-q->start)};
    if(!newline && !q->group && q->previous) {
        if(q->depth && (is(current,"return") || is(current,"var") || is(current,"const"))) return 1;
        if(!q->depth && q->previous=='}' && (is(current,"fn") || is(current,"struct") ||
            is(current,"async") || is(current,"share") || is(current,"import"))) return 2;
    }
    if(c=='{') ++q->depth;
    if(c=='}') { if(!q->depth) return 0; --q->depth; }
    if(c=='(' || c=='[') ++q->group;
    if(c==')' || c==']') { if(!q->group) return 0; --q->group; }
    q->previous=word(c) || c=='"' || c==')' || c==']' || c=='}' ? c : 0;
    return 3;
}
#else
static int64_t separator_host(void *context,const char *op,const char *key) {
    SeparatorScan *q=context;
    if(!strcmp(op,"diagnostic_word")) return is(((Span){q->start,(size_t)(cursor-q->start)}),key);
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 22;
    if(!strcmp(key,"separator_next")) {
        if(!q->budget) return SCAN_MORE;
        --q->budget;
        q->newline=scan_source_trivia();
        if(q->newline<0 || !*cursor) return 0;
        q->start=cursor;
        q->previous=q->symbol;
        return q->symbol=scan_seed_symbol(NULL);
    }
    if(!strcmp(key,"newline")) return q->newline;
    if(!strcmp(key,"depth")) return q->depth;
    if(!strcmp(key,"group")) return q->group;
    if(!strcmp(key,"previous")) return q->previous;
    if(!strcmp(key,"previous_word")) return word(q->previous);
    if(!strcmp(key,"open_block")) ++q->depth;
    else if(!strcmp(key,"close_block") && q->depth) --q->depth;
    else if(!strcmp(key,"open_group")) ++q->group;
    else if(!strcmp(key,"close_group") && q->group) --q->group;
    else abort();
    return 0;
}
#endif

#ifdef VOILES_DIAGNOSTIC
typedef struct { const char *input,*reason; } SeparatorQuery;
static int64_t separator_query_host(void *context,const char *op,const char *key) {
    const SeparatorQuery *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 28;
    if(!strcmp(key,"public_cli")) return public_cli;
    if(!strcmp(key,"single_source")) return single_source_io;
    if(!strcmp(key,"host_imported")) return host_imported;
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"same_source")) return q->input && q->input==source;
    if(!strcmp(key,"syntax_error")) return !strncmp(q->reason,"語法錯誤:",strlen("語法錯誤:"));
    if(!strcmp(key,"collection_error")) return strstr(q->reason,"容器常值")!=NULL;
    if(!strcmp(key,"dict_error")) return strstr(q->reason,"字典常值")!=NULL;
    abort();
}
#endif
/* 參考前端先讀完整份語法才檢查型別。種子交錯解析和產碼，所以只有在
   已經拒絕時才查找未能走到的語句邊界。不取代常值或其他明確的語法錯誤。 */
static const char *separator_error(const char *input,const char **site,const char *reason) {
#ifdef VOILES_DIAGNOSTIC
    SeparatorQuery query={input,reason};
    SeedMachine policy={.context=&query,.host=separator_query_host};
    if(!voiles_diagnostic_entry(&policy)) return reason;
#else
    if(!public_cli || single_source_io || host_imported || rust || !input || input!=source) return reason;
    if(!strncmp(reason,"語法錯誤:",strlen("語法錯誤:")) ||
       strstr(reason,"容器常值") || strstr(reason,"字典常值")) return reason;
#endif
    const char *saved=cursor;
    SeedToken *rows=tokens;
    tokens=NULL;
    cursor=input;
    SeparatorScan q={0};
#ifdef VOILES_DIAGNOSTIC
    SeedMachine machine={.context=&q,.host=separator_host};
    int status=(int)run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&cursor,SCAN_MORE,0);
#else
    int status;
    do { status=separator_step(&q); } while(status==3);
#endif
    if(status) {
        *site=q.start;
        reason=status==1 ? "語法錯誤: 語句之間必須換行" : "語法錯誤: 頂層宣告之間必須換行";
    }
    cursor=saved;
    tokens=rows;
    return reason;
}

/* 診斷游標修整可只接受水平空白，或包括 CR/LF；不跨呼叫者下界。 */
#ifdef VOILES_DIAGNOSTIC
typedef struct { const char *next,*floor; size_t budget; int all,forward; } SourceTrim;
static int64_t source_trim_host(void *context,const char *op,const char *key) {
    SourceTrim *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 14;
    if(!strcmp(key,"trim_all")) return q->all;
    if(!strcmp(key,"trim_next")) {
        if(!q->budget) return -2;
        if(!q->forward && q->next==q->floor) return -1;
        return (unsigned char)(q->forward ? *q->next : q->next[-1]);
    }
    if(!strcmp(key,"trim_advance")) {
        if(!q->budget || (!q->forward && q->next==q->floor)) abort();
        --q->budget;
        q->next+=q->forward ? 1 : -1;
        return 0;
    }
    abort();
}
#endif
static inline const char *trim_source(const char *p,const char *floor,int all,int forward) {
#ifdef VOILES_DIAGNOSTIC
    SourceTrim q={.next=p,.floor=floor,.all=all,.forward=forward};
    SeedMachine machine={.context=&q,.host=source_trim_host};
    if(run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&q.next,2,!forward)) abort();
    return q.next;
#else
    while(forward || p>floor) {
        char c=forward ? *p : p[-1];
        if(c!=' ' && c!='\t' && !(all && (c=='\r' || c=='\n'))) break;
        p+=forward ? 1 : -1;
    }
    return p;
#endif
}

#ifdef VOILES_DIAGNOSTIC
#include "indexed_unit.h"
typedef struct { size_t next,limit,end; } SymbolChain;
static int64_t symbol_chain_host(void *context,const char *op,const char *key) {
    SymbolChain *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 15;
    if(!strcmp(key,"chain_more")) return q->next<q->limit;
    if(q->next>=q->limit || q->next+1>=token_count) abort();
    const SeedToken *t=&tokens[q->next];
    if(!strcmp(key,"chain_before_end")) return t->end<q->end;
    if(!strcmp(key,"chain_kind")) return t->kind;
    if(!strcmp(key,"chain_successor")) return t[1].kind;
    if(!strcmp(key,"chain_adjacent")) return t->end==t[1].start;
    if(!strcmp(key,"chain_advance")) { ++q->next; return 0; }
    abort();
}
#endif
static const SeedToken *scan_symbol_chain(const SeedToken *t,size_t end) {
#ifdef VOILES_DIAGNOSTIC
    /* 最後一筆沒有後繼，不對它讀取 t[1]。 */
    if(t->end>=end || !token_count) return t;
    SymbolChain q={.next=(size_t)(t-tokens),.end=end};
    SeedMachine machine={.context=&q,.host=symbol_chain_host};
    int64_t result=run_indexed_unit(voiles_diagnostic_entry,machine,&q.next,&q.limit,token_count-1,2048);
    if(result && result!=2) abort();
    return &tokens[q.next];
#else
    while(t->end<end && t->kind==5 && t[1].kind==5 && t->end==t[1].start) ++t;
    return t;
#endif
}
#ifdef VOILES_DIAGNOSTIC
typedef struct { size_t budget; } PrecisionZero;
static int64_t precision_zero_host(void *context,const char *op,const char *key) {
    PrecisionZero *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 18;
    if(!strcmp(key,"zero_more")) return q->budget!=0;
    if(!q->budget || !*cursor) abort();
    if(!strcmp(key,"zero_byte")) return (unsigned char)*cursor;
    if(!strcmp(key,"zero_successor")) return (unsigned char)cursor[1];
    if(!strcmp(key,"zero_advance")) { --q->budget; ++cursor; return 0; }
    abort();
}
#endif
static inline void skip_precision_zeros(void) {
#ifdef VOILES_DIAGNOSTIC
    if(!*cursor) return;
    PrecisionZero q={0};
    SeedMachine machine={.context=&q,.host=precision_zero_host};
    if(run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&cursor,2,0)) abort();
#else
    while(*cursor=='0' && cursor[1]=='0') ++cursor;
#endif
}
#ifdef VOILES_DIAGNOSTIC
typedef struct { const char *token; size_t size; } PrefixQuery;
static int64_t prefix_host(void *context,const char *op,const char *key) {
    const PrefixQuery *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 26;
    if(!strcmp(key,"prefix_first")) return (unsigned char)*q->token;
    if(!strcmp(key,"prefix_after")) return (unsigned char)cursor[q->size];
    if(!strcmp(key,"compact_input")) return tokens!=NULL;
    if(!strcmp(key,"prefix_end") && tokens) {
        const SeedToken *t=current_token();
        size_t end=t->start+q->size;
        return scan_symbol_chain(t,end)->end==end;
    }
    abort();
}
static inline int take(const char *token) {
    space();
    PrefixQuery q={token,strlen(token)};
    if(strncmp(cursor,token,q.size)) return 0;
    SeedMachine machine={.context=&q,.host=prefix_host};
    if(!voiles_diagnostic_entry(&machine)) return 0;
    cursor+=q.size;
    return 1;
}
#else
static inline int take(const char *token) {
    space();
    size_t size=strlen(token);
    if (strncmp(cursor,token,size) || (word(token[0]) && word(cursor[size]))) return 0;
    if(tokens) {
        const SeedToken *t=current_token();
        size_t end=t->start+size;
        /* Comparisons consist of two adjacent symbol tokens. */
        t=scan_symbol_chain(t,end);
        if(t->end!=end) return 0;
    }
    cursor+=size;
    return 1;
}
#endif
static inline void reject_condition_type(void) {
    if(statement_ready((DiagnosticSite){.origin.token.p=condition_site})) {
        cursor=condition_site;
        error("靜態錯誤: 分支需要 bool 條件");
    }
}
static inline int starts(const char *token);
static void emit_site_path(FILE *stream,const char *path);
static inline void statement_site(void) {
    if(!program_diagnostics || rust || host_imported) return;
    space();
    if(last_emitted_site==cursor) return;
    last_emitted_site=cursor;
    borrowed_text_reads.count=0;
    diagnostic.field_error=NULL;
    const char *end=cursor;
    if(first(*end)) end=scan_source_span(end,0);
    else if(*end) ++end;
    diagnostic.origin=(SourceSpan){file,source,{cursor,(size_t)(end-cursor)}};
#ifdef VOILES_DIAGNOSTIC
    int kind=diagnostic_choice(diagnostic,QUERY_KIND);
    diagnostic.role=kind==1 ? VALUE_RETURN : VALUE_OTHER;
    if(kind==2) diagnostic.control_flow=1;
    if(kind==3) statement_error(diagnostic,value_messages[VALUE_EFFECT].plain);
#else
    diagnostic.role=starts("return") ? VALUE_RETURN : VALUE_OTHER;
    if(starts("if") || starts("try") || starts("with") || starts("while") || starts("for"))
        diagnostic.control_flow=1;
    if(public_cli && !single_source_io && !loop_depth && (starts("break") || starts("continue")))
        statement_error(diagnostic,value_messages[VALUE_EFFECT].plain);
#endif
    if(!public_cli) return;
    SitePosition position=emitted_position(cursor);
    fputs("\n#undef SEED_SITE\n#define SEED_SITE \"",out);
    emit_site_path(out,file);
    fprintf(out,":%zu:%zu\"\n",position.line,position.column);
}
#ifdef VOILES_DIAGNOSTIC
typedef struct { const char *end; size_t budget; int separated; } DeclarationScan;
static int64_t declaration_scan_host(void *context,const char *op,const char *key) {
    DeclarationScan *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 16;
    if(!strcmp(key,"declaration_next")) return scan_step(&q->budget,cursor<q->end);
    if(!strcmp(key,"declaration_symbol")) { (void)scan_seed_symbol("字串未結束"); return 0; }
    if(!strcmp(key,"declaration_trivia")) { q->separated=skip_source_trivia(); return 0; }
    abort();
}
#endif
static int declaration_separator(const char *end) {
#ifdef VOILES_DIAGNOSTIC
    DeclarationScan q={.end=end};
    if(cursor>=end) return 0;
    SeedMachine machine={.context=&q,.host=declaration_scan_host};
    if(run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&cursor,SCAN_MORE,0) || cursor<end) abort();
    return q.separated;
#else
    int separated=0;
    while(cursor<end) {
        (void)scan_seed_symbol("字串未結束");
        separated=skip_source_trivia();
    }
    return separated;
#endif
}
static inline void finish_declaration(void) {
    if(!public_cli) return;
    space();
    if(!*cursor || *cursor=='}') return;
    const char *p=trim_source(cursor,source,0,0);
    if(p==source || p[-1]=='\r' || p[-1]=='\n') return;
    /* 預讀可能已越過註解。從宣告起點重新找出最後一段空白，
       不能逆向配對引號，字串內也可能有跳脫引號。 */
    if(p-source>=3 && !memcmp(p-3,"\"\"\"",3) && diagnostic.origin.input==source && diagnostic.origin.token.p) {
        const char *end=cursor;
        cursor=diagnostic.origin.token.p;
        int separated=declaration_separator(end);
        cursor=end;
        if(separated) return;
    }
    error("語法錯誤: 語句之間必須換行");
}
static inline void expect(const char *s) {
    if(!take(s)) {
        if(expected_value(s)) value_failure(s);
        error(s);
    }
}
static inline Span name(void) {
    space();
    if(*cursor=='=' && condition_assignment())
        error("語法錯誤: 此階段不接受的運算式或來源形式");
    if(tokens) {
        const SeedToken *t=current_token();
        if(t->kind==1) { cursor=source+t->end; value_failure("關鍵字不能作為名稱"); }
        if(t->kind!=2) value_failure(public_name_error() ? "語法錯誤: 需要合法的名稱或型別名稱" : "預期名稱");
        cursor=source+t->end;
        return (Span){source+t->start,t->end-t->start};
    }
    if (!first(*cursor)) value_failure(public_name_error() ? "語法錯誤: 需要合法的名稱或型別名稱" : "預期名稱");
    const char *start=cursor++;
    cursor=scan_source_span(cursor,0);
    Span result={start,(size_t)(cursor-start)};
    if(keyword(result)) value_failure("關鍵字不能作為名稱");
    return result;
}
/* 共通名稱巡覽在 binding_state.h 定義。 */
static inline int contains(const Names *names,Span n);
static inline void append(Names *names,Span n) {
    if(names->count==names->capacity) {
        if(names->capacity>SIZE_MAX/2/sizeof(Span)) error("名稱表過大");
        size_t cap=names->capacity ? names->capacity*2 : 32;
        Span *items=realloc(names->items,cap*sizeof *items);
        if (!items) error("記憶體不足");
        names->items=items; names->capacity=cap;
    }
    names->items[names->count++]=n;
}
static inline void write_span(Span s) { if(fwrite(s.p,1,s.n,out)!=s.n) error("無法寫入"); }

static inline int host_arity(Span n) {
#define HOST(symbol,arity) if(is(n,#symbol)) return arity;
#include "host.def"
#undef HOST
    error("未知宿主函式");
    return -1;
}
#ifdef VOILES_DIAGNOSTIC
typedef struct { const char *next,*end; size_t budget; FILE *stream; int path; } QuotedOutput;
static int64_t quoted_output_host(void *context,const char *op,const char *key) {
    QuotedOutput *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return q->path ? 19 : 7;
    if(!strcmp(key,"output_next")) return scan_byte(&q->budget,q->next,q->end);
    if(!strcmp(key,"output_octal")) {
        fprintf(q->stream,"\\%03o",(unsigned)(unsigned char)*q->next++);
        return 0;
    }
    if(!strcmp(key,"output_escape")) { fputc('\\',q->stream); return 0; }
    if(!strcmp(key,"output_byte")) { fputc(*q->next++,q->stream); return 0; }
    abort();
}
static void emit_encoded_bytes(FILE *stream,const char *start,const char *end,int path) {
    QuotedOutput q={.next=start,.end=end,.stream=stream,.path=path};
    if(start==end) return;
    SeedMachine machine={.context=&q,.host=quoted_output_host};
    if(run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&q.next,SCAN_MORE,0) || q.next!=end) abort();
}
static void emit_quoted_c(const char *start,const char *end) {
    emit_encoded_bytes(out,start,end,0);
}
#endif
/* 路徑固定逐位元組輸出三位八進位，包含非 ASCII、引號和反斜線。 */
static void emit_site_path(FILE *stream,const char *path) {
#ifdef VOILES_DIAGNOSTIC
    emit_encoded_bytes(stream,path,path+strlen(path),1);
#else
    for(const unsigned char *p=(const unsigned char *)path;*p;++p)
        fprintf(stream,"\\%03o",(unsigned)*p);
#endif
}
static inline void string_literal(void) {
    space();
    const char *start=cursor;
    const char *limit=tokens ? source+current_token()->end : NULL;
    if (*cursor++!='"') { --cursor; error("需要字串"); }
#ifdef VOILES_DIAGNOSTIC
    int result=scan_quoted_mode(0,1);
    if(result==2) error("字串未結束");
    if(result==3) error("種子字串需要可列印 ASCII 或跳脫");
    if(result==4) error("無效字串跳脫");
    if(result!=1) abort();
#else
    while(*cursor && *cursor!='"') {
        unsigned char c=(unsigned char)*cursor++;
        if(c<32 || c>126) error("種子字串需要可列印 ASCII 或跳脫");
        if(c=='\\') {
            if(!*cursor || !strchr("nrt\\\"",*cursor)) error("無效字串跳脫");
            ++cursor;
        }
    }
    if(!*cursor) error("字串未結束");
#endif
    ++cursor;
    if(limit && cursor!=limit) error("字串記號未完整消耗");
    /* C11 的三字元組可能改寫字串；以分段輸出問號避免轉譯。 */
    if(rust) write_span((Span){start,(size_t)(cursor-start)});
    else {
#ifdef VOILES_DIAGNOSTIC
        emit_quoted_c(start,cursor);
#else
        for(const char *p=start;p<cursor;p++) {
            if(*p=='?') fputc('\\',out);
            fputc(*p,out);
        }
#endif
    }
}
static inline int starts(const char *token) {
    const char *saved=cursor;
    int match=take(token);
    cursor=saved;
    return match;
}
/* Outstanding initialization obligations on the current control-flow path. */
static Names uninitialized, entry_pending[192], delayed_names, delayed_sites;
static Names copy_pending(void);
static void restore_pending(Names state) {
    free(uninitialized.items);
    uninitialized=state;
}
typedef enum { DECLARE_INT, DECLARE_COLLECTION, DECLARE_UNIQUE, WRITE_BOOL, PENDING_READ, JOIN_PATHS, LEAVE_SCOPE, TYPE_OF_SLOT, COMPLETE_INIT, COPY_PENDING,
               LOOKUP_BOOL, LOCAL_MEMBER } LocalRule;
typedef struct {
    LocalRule kind;
    Span name;
    size_t index;
    int other_exits, current_exits;
    const Names *input, *lookup;
    Names *output;
    Span target;
    size_t limit;
} LocalQuery;
static int local_rule(LocalQuery query);
/* 正數沿用容器編號，0 是未找到，獨立的布林表由 bool_name 處理。 */
enum { SLOT_INT=-1, SLOT_TEXT=-2, SLOT_DECIMAL=-3, SLOT_OPTIONAL=-4, SLOT_RECORD=-5 };
static int slot_type(size_t id) {
    if(id==SIZE_MAX) return 0;
    return local_rule((LocalQuery){.kind=TYPE_OF_SLOT,.index=id,.name=locals.items[id]});
}
#include "binding_state.h"
#include "module_scope.h"
static int local_allowed(LocalRule kind,Span n) {
    LocalQuery q={.kind=kind,.name=n,.index=visible_slot(n)};
    return local_rule(q);
}
static int pending_name(Span n) {
    return uninitialized.count && local_allowed(PENDING_READ,n);
}
static const char *delayed_origin(Span n) {
    size_t i=binding_index(&delayed_names,n,delayed_names.count,BY_NAME);
    return i==SIZE_MAX ? NULL : delayed_sites.items[i].p;
}
static int pending_diagnostic(Span n,const char **delayed) {
#ifdef VOILES_DIAGNOSTIC
    DiagnosticQuery query={.site=diagnostic,.mode=QUERY_PENDING,.name=n};
    int result=query_diagnostic(&query);
    *delayed=query.delayed;
    return result;
#else
    if(single_source_io) return 1;
    if(!program_diagnostics) return 0;
    if(diagnostic.origin.token.p && !flow_diagnostic(diagnostic) && (*delayed=delayed_origin(n))) return 2;
    if(return_site && return_site==last_emitted_site) return 3;
    return 0;
#endif
}
static void require_initialized(Span n) {
    if(!pending_name(n)) return;
    const char *delayed=NULL;
    switch(pending_diagnostic(n,&delayed)) {
        case 0: value_failure("讀取前必須初始化"); break;
        case 1: cursor=n.p; error("靜態錯誤: 變數在所有可達路徑完成初始化前不可讀取"); break;
        case 2: cursor=delayed; error("靜態錯誤: 此執行路徑需要初值"); break;
        case 3: cursor=return_site; error("靜態錯誤: 回傳型別不符"); break;
        default: abort();
    }
}
/* 區域宣告及結構欄位共用首次提交；讀寫權限仍由各自的語意規則檢查。 */
static void complete_pending(Names *pending,Span n) {
    LocalQuery q={.kind=COMPLETE_INIT,.target=n,.input=pending,.output=pending};
    if(local_rule(q)) abort();
}
static void mark_initialized(Span n) {
    if(!pending_name(n)) return;
    complete_pending(&uninitialized,n);
}
static Names bool_vars, bool_consts;
static inline Span peek_word(void) {
    const char *saved=cursor;
    space();
    const char *start=cursor;
    if(tokens) {
        const SeedToken *t=current_token();
        if(t->kind==1 || t->kind==2) cursor=source+t->end;
    } else if(first(*cursor)) cursor=scan_source_span(cursor,0);
    Span result={start,(size_t)(cursor-start)};
    cursor=saved;
    return result;
}
static inline int bool_name(Span n) {
#ifdef VOILES_LOCAL_RULES
    return local_rule((LocalQuery){.kind=LOOKUP_BOOL,.name=n});
#else
    return contains(&bool_vars,n) || contains(&bool_consts,n);
#endif
}
/* 低三位表示宣告型別，第 4 位表示沒有初值的 var。探測不提交游標。 */
enum { DECL_OTHER, DECL_INT, DECL_BOOL, DECL_FLOAT, DECL_TEXT, DECL_OPTIONAL,
       DECL_CONTAINER, DECL_TYPE_MASK=7, DECL_DELAYED=8 };
#ifdef VOILES_DECLARATION_PROBE
#include "seed_machine.h"
extern int64_t voiles_declaration_probe_entry(SeedMachine *);
static int64_t declaration_probe_host(void *context,const char *op,const char *key) {
    (void)context;
    if(!strcmp(op,"decl_take")) return take(key);
    if(!strcmp(op,"at")) return starts(key);
    if(strcmp(op,"decl_probe")) abort();
    if(!strcmp(key,"bool_name")) return bool_name(peek_word());
    if(!strcmp(key,"name")) { (void)name(); return 1; }
    abort();
}
static int probe_declaration(void) {
    SeedMachine machine={.host=declaration_probe_host};
    return (int)voiles_declaration_probe_entry(&machine);
}
#else
static int probe_declaration(void) {
    int mutable=take("var");
    if(!mutable && !take("const")) {
        if(!bool_name(peek_word())) return DECL_OTHER;
        (void)name();
        return starts("=") && !starts("==") ? DECL_BOOL : DECL_OTHER;
    }
    (void)name();
    if(!take(":")) return DECL_OTHER;
    int kind=take("int") ? DECL_INT : take("bool") ? DECL_BOOL : take("float") ? DECL_FLOAT : DECL_OTHER;
    if(kind) return kind | (mutable && !starts("=") ? DECL_DELAYED : 0);
    if(starts("str")) return DECL_TEXT;
    if(starts("Optional")) return DECL_OPTIONAL;
    if(starts("list") || starts("dict")) return DECL_CONTAINER;
    return DECL_OTHER;
}
#endif

static int declaration_probe(void) {
    const char *saved=cursor;
    int result=probe_declaration();
    cursor=saved;
    return result;
}
static inline int at_bool_binding(void) {
    return (declaration_probe()&DECL_TYPE_MASK)==DECL_BOOL;
}
static inline void emit_bool_value(void) {
    if(take("true")) fputs(rust ? "true" : "1",out);
    else if(take("false")) fputs(rust ? "false" : "0",out);
    else {
        Span n=name();
        require_initialized(n);
        if(!bool_name(n)) error("需要已初始化的 bool 值");
        fputs(rust ? "v_" : "b_",out); write_span(n);
    }
}
static inline void boolean_expression(void);
static int scan_optional_candidates(void);

#ifdef VOILES_LOCAL_HEADERS
#include "seed_machine.h"
extern int64_t voiles_local_headers_entry(SeedMachine *);
typedef struct { int kind, mask; Span n; } LocalHeader;
static int64_t header_host(void *context,const char *op,const char *key) {
    LocalHeader *h=context;
    if(!strcmp(op,"decl_take")) return take(key);
    if(!strcmp(op,"expect")) { expect(key); return 0; }
    if(strcmp(op,"header_step")) abort();
    if(!strcmp(key,"single")) return single_source_io;
    if(!strcmp(key,"bool")) return h->kind==DECL_BOOL;
    if(!strcmp(key,"delayed")) return h->kind==DECL_DELAYED;
    if(!strcmp(key,"optional")) return h->kind==DECL_OPTIONAL;
    if(!strcmp(key,"candidates")) {
        h->mask=scan_optional_candidates();
        return h->mask;
    }
    if(!strcmp(key,"name")) { h->n=name(); return 0; }
    if(!strcmp(key,"write")) { h->n=name(); return local_allowed(WRITE_BOOL,h->n); }
    if(!strcmp(key,"unique")) return local_allowed(DECLARE_UNIQUE,h->n);
    abort();
}
static int local_header(LocalHeader *h) {
    if(single_source_io) space();
    const char *start=cursor;
    SeedMachine machine={.context=h,.host=header_host};
    int result=(int)voiles_local_headers_entry(&machine);
    if(result==-1) error("const");
    if(result==-2) reject_bool_write();
    if(result==-3) error(h->kind==DECL_OPTIONAL?"重複 Optional 名稱":"重複區域名稱");
    if(result==-4) error("未支援 Optional 候選集合");
    if(result==-5) { cursor=h->n.p; error("靜態錯誤: const 宣告不可再次賦值"); }
    if(result==-6) { cursor=start; error("靜態錯誤: 同一作用域重複宣告變數"); }
    return result;
}
#endif

static inline void single_expression(const char *mode);
static inline void bool_binding(void) {
#ifdef VOILES_LOCAL_HEADERS
    LocalHeader h={.kind=DECL_BOOL};
    int mode=local_header(&h);
    int mutable=mode==2, declaration=mode!=0;
    Span n=h.n;
    if(declaration) fputs(rust ? (mutable ? "let mut " : "let ") : "_Bool ",out);
#else
    int mutable=take("var");
    int declaration=mutable || take("const");
    Span n=name();
    if(declaration) {
        if(!local_allowed(DECLARE_UNIQUE,n)) error("重複區域名稱");
        expect(":"); expect("bool");
        fputs(rust ? (mutable ? "let mut " : "let ") : "_Bool ",out);
    } else if(!local_allowed(WRITE_BOOL,n)) reject_bool_write();
#endif
    expect("=");
    if(declaration) diagnostic.role=VALUE_SCALAR;
    single_expression(declaration ? "bool_initial" : "bool_assign");
    if(rust || declaration) { fputs(rust ? "v_" : "b_",out); write_span(n); }
    fputs(rust ? " = " : (declaration ? "; {\n" : "{\n"),out);
    boolean_expression();
    if(!rust) { fputs("b_",out); write_span(n); fputs(" = done || part; }\n",out); }
    else fputs(";\n",out);
    if(!declaration) mark_initialized(n);
    if(declaration) { diagnostic.typed_local=1; append(mutable ? &bool_vars : &bool_consts,n); }
}

#ifdef VOILES_SEED_DIGITS
extern int64_t seed_digit_binary(int64_t,int64_t);
extern int64_t seed_digit_octal(int64_t,int64_t);
extern int64_t seed_digit_decimal(int64_t,int64_t);
extern int64_t seed_digit_hexadecimal(int64_t,int64_t);
#endif

#ifdef VOILES_INTEGER_VALUES
#include "scan_unit.h"
extern int64_t voiles_integer_values_entry(SeedMachine *);
typedef struct {
    uint64_t value,limit;
    const char *end;
    unsigned base,digit;
    size_t budget;
    int mode,found;
#ifdef VOILES_SEED_DIGITS
    int64_t (*advance)(int64_t,int64_t);
#endif
} MagnitudeScan;

/* 保留無號幅值的宿主表示，尤其 INT64_MAX+1 不得經有號回傳值截斷。
   voil 控制逐字元巡覽、分隔符、停止、溢位及提交順序。 */
static int64_t magnitude_host(void *context,const char *op,const char *key) {
    MagnitudeScan *q=context;
    if(strcmp(op,"int_fact")) abort();
    if(!strcmp(key,"literal_mode")) return q->mode;
    if(!strcmp(key,"literal_next")) {
        int step=scan_step(&q->budget,q->mode!=2 || (q->end ? cursor<q->end : digit(*cursor)));
        if(step!=1) return step;
        unsigned char c=(unsigned char)*cursor;
        q->digit=q->mode==2 ? (unsigned)(c-'0') :
            digit(c) ? (unsigned)(c-'0') : c>='a' && c<='f' ? (unsigned)(c-'a'+10) :
            c>='A' && c<='F' ? (unsigned)(c-'A'+10) : 16u;
        return 1;
    }
    if(!strcmp(key,"literal_separator")) return *cursor=='_';
    if(!strcmp(key,"literal_valid")) return q->digit<q->base;
    if(!strcmp(key,"literal_found")) return q->found;
    if(!strcmp(key,"literal_overflow")) return q->value>(q->limit-q->digit)/q->base;
    if(!strcmp(key,"literal_consume")) ++cursor;
    else if(!strcmp(key,"literal_commit")) {
#ifdef VOILES_SEED_DIGITS
        if(q->value>((uint64_t)INT64_MAX-q->digit)/q->base) q->value=q->limit;
        else q->value=(uint64_t)q->advance((int64_t)q->value,q->digit);
#else
        q->value=q->value*q->base+q->digit;
#endif
        q->found=1;
    } else abort();
    return 0;
}
static int scan_magnitude(MagnitudeScan *q) {
    SeedMachine machine={.context=q,.host=magnitude_host};
    return (int)run_scan_unit(voiles_integer_values_entry,machine,&q->budget,&cursor,SCAN_MORE,0);
}
#endif

#ifdef VOILES_SEED_DIGITS
/* 單檔檢查與公開入口共用字面值規則，種子記號輸入維持原有拼字限制。 */
static int public_integer_input(void) {
    return (public_cli || single_source_io) && !tokens;
}
static uint64_t public_integer_magnitude(uint64_t limit) {
    const char *start=cursor;
    unsigned base=10;
    int64_t (*advance)(int64_t,int64_t)=seed_digit_decimal;
    if(cursor[0]=='0') {
        switch(cursor[1]) {
            case 'b': base=2; advance=seed_digit_binary; break;
            case 'o': base=8; advance=seed_digit_octal; break;
            case 'x': base=16; advance=seed_digit_hexadecimal; break;
        }
        if(base!=10) cursor+=2;
    }
#ifdef VOILES_INTEGER_VALUES
    MagnitudeScan q={.limit=limit,.base=base,.mode=1,.advance=advance};
    int result=scan_magnitude(&q);
    if(!result) return q.value;
    cursor=start;
    if(result==-1) error(single_source_io ? "靜態錯誤: 整數字面值超出有號 64 位元範圍" : "語法錯誤: 整數字面值無效或超出有號 64 位元範圍");
    if(result==-2) error(single_source_io ? "靜態錯誤: 整數字面值格式不合法" : "語法錯誤: 整數字面值無效或超出有號 64 位元範圍");
    abort();
#else
    uint64_t value=0;
    int found=0;
    for(;;) {
        unsigned char c=(unsigned char)*cursor;
        if(c=='_') { ++cursor; continue; }
        unsigned d=digit(c) ? c-'0' : c>='a' && c<='f' ? c-'a'+10 :
                                      c>='A' && c<='F' ? c-'A'+10 : 16;
        if(d>=base) break;
        if(value>(limit-d)/base) {
            cursor=start;
            error(single_source_io ? "靜態錯誤: 整數字面值超出有號 64 位元範圍" : "語法錯誤: 整數字面值無效或超出有號 64 位元範圍");
        }
        if(value>((uint64_t)INT64_MAX-d)/base) value=limit;
        else value=(uint64_t)advance((int64_t)value,d);
        ++cursor;
        found=1;
    }
    if(!found) {
        cursor=start;
        error(single_source_io ? "靜態錯誤: 整數字面值格式不合法" : "語法錯誤: 整數字面值無效或超出有號 64 位元範圍");
    }
    return value;
#endif
}
#endif
static inline uint64_t unsigned_literal(void) {
    space();
    if(!digit(*cursor)) error("需要十進位整數");
#ifdef VOILES_SEED_DIGITS
    if(public_integer_input()) return public_integer_magnitude(INT64_MAX);
#endif
    if(*cursor=='0' && digit(cursor[1])) error("種子只支援標準十進位拼字");
    const char *limit=tokens ? source+current_token()->end : NULL;
#ifdef VOILES_INTEGER_VALUES
    MagnitudeScan q={.limit=INT64_MAX,.base=10,.mode=2,.end=limit
#ifdef VOILES_SEED_DIGITS
                     ,.advance=seed_digit_decimal
#endif
    };
    int result=scan_magnitude(&q);
    if(result==-1) error("整數溢位");
    if(result) abort();
    return q.value;
#else
    uint64_t v=0;
    while(limit ? cursor<limit : digit(*cursor)) {
        unsigned d=(unsigned)(*cursor++-'0');
        if(v>((uint64_t)INT64_MAX-d)/10) error("整數溢位");
#ifdef VOILES_SEED_DIGITS
        v=(uint64_t)seed_digit_decimal((int64_t)v,d);
#else
        v=v*10+d;
#endif
    }
    return v;
#endif
}
#if defined(VOILES_SOURCE_DRIVER) || defined(VOILES_TEXT_EXPRESSION) || defined(VOILES_COLLECTION_ITEMS) || defined(VOILES_COLLECTION_SYNTAX) || \
    defined(VOILES_OPERATORS) || defined(VOILES_DECIMAL_EXPRESSION) || defined(VOILES_BOOLEAN_LOGIC) || defined(VOILES_SINGLE_EXPR) || \
    defined(VOILES_BINDINGS) || defined(VOILES_FLOW) || defined(VOILES_PATTERNS)
#include "seed_machine.h"
typedef int64_t (*SourceUnit)(SeedMachine *);
/* 各單元使用獨立於正常結果的續讀碼。每段使用新機器，保留呼叫端的狀態和游標。 */
#include "segment_unit.h"
typedef struct { int *resume; int64_t more; } SourceSegment;
static int source_segment(SegmentRun *s) {
    SourceSegment *q=s->frame;
    const char *start=cursor;
    if(segment_call(s)!=q->more) return 0;
    if(!q->resume || cursor<=start) abort();
    *q->resume=1;
    return 1;
}
static int64_t run_source_unit(SourceUnit unit,SeedMachine initial,int *resume,int64_t more) {
    SourceSegment q={resume,more};
    return run_segments((SegmentRun){.unit=unit,.initial=initial,.frame=&q,.step=source_segment});
}
#endif
#include "single_expr.h"
#include "records.h"
static inline void integer_literal(void) {
    uint64_t v=unsigned_literal();
    fprintf(out,rust ? "%" PRIu64 "i64" : "INT64_C(%" PRIu64 ")",v);
}

static inline int at(const char *token) {
    /* 引號是整個字串記號的前綴，探測時不切割記號。 */
    if(tokens && !strcmp(token,"\"")) return current_token()->kind==4;
    return starts(token);
}
static int record_operand(const char *);
static void record_scalar(const char *);
#include "decimal_input.h"
/* Optional[int] 的宣告身分與普通整數分開，不得由 C 隱含轉型。 */
static Names optional_ints, optional_strings, optional_decimals;
static int optional_int_name(Span n) {
    return local_in(&optional_ints,n);
}
static int collection_kind(Span n);
enum StandardResult { NOT_STANDARD, STANDARD_INT, STANDARD_TEXT, STANDARD_BYTES };
static enum StandardResult standard_result(Span);
static enum StandardResult standard_call_ahead(void);
static void emit_standard(Span);
#include "text_input.h"
#include "containers.h"
#ifdef VOILES_METHOD_DISPATCH
static void read_record_scalar(SeedRecord *,size_t,const char *);
#else
static void method_call(SeedRecord *,size_t,Span,int);
#endif
static void integer_record(SeedRecord *r,size_t i) {
#ifdef VOILES_METHOD_DISPATCH
    read_record_scalar(r,i,"int");
#else
    require_live_record(locals.items[i]); expect(".");
    require_complete(locals.items[i]);
    Span field=name();
    if(starts("(")) { method_call(r,i,field,0); return; }
    size_t slot=field_index(r,field);
    Span type=r->types.items[slot];
    if(is(type,"str")) {
        fprintf(out,"byte_at(local_%zu.f%zu,",i,slot);
        text_index(); fputs(",",out); text_index(); fputs(",SEED_SITE)",out);
    } else {
        if(!is(type,"int")) error("欄位需要整數");
        fprintf(out,"local_%zu.f%zu",i,slot);
    }
#endif
}
#ifdef VOILES_INTEGER_VALUES
static inline void local_value(Span n);
#else
static inline void local_value(Span n) {
    require_initialized(n);
    size_t i=visible_slot(n);
    int kind=slot_type(i);
    if(kind==SLOT_OPTIONAL) {
        reject_condition_type();
        reject_collection_return();
        error("Optional 需要有效缺失比較縮限");
    }
    if(kind>0) {
        if(kind!=1 && kind!=2) error("需要整數清單");
        size_t id=collection_slot(n,1);
        expect(".");
        if(kind==1 && take("pop")) {
            expect("("); expect(")");
            fprintf(out,"SEED_CHECK(pop_number(local_%zu,SEED_SITE))",id);
        } else {
            expect(kind==1?"append":"set"); expect("(");
            collection_update_value(id,kind);
            expect(")");
        }
        return;
    }
    if(kind==SLOT_TEXT || (!kind && imported_text_slot(n)!=SIZE_MAX)) {
        if(take(".")) {
            expect("to_int"); expect("("); expect(")");
            fprintf(out,"parse_int(local_%zu,SEED_SITE)",text_id(n));
        } else text_byte(n);
        return;
    }
    if(kind==SLOT_DECIMAL) error("float 不可作為 int");
    if(kind==SLOT_RECORD) {
        integer_record(record_type(local_record_type(locals.items[i])),i);
        return;
    }
    if(kind==SLOT_INT) {
        if(rust) { fputs("v_",out); write_span(n); }
        else fprintf(out,"local_%zu",i);
        return;
    }
    if(reading_imported_entry) {
        size_t alias=imported_int_index(n);
        if(alias!=SIZE_MAX) {
            fputs("shared_",out); write_span(imported_symbols.items[alias]); return;
        }
    }
    if(local_shared_int(n)) {
        fputs("shared_",out); write_span(n); return;
    }
    if(single_source_io) { cursor=n.p; error("靜態錯誤: 找不到已宣告且可讀取的具名變數"); }
    value_failure("未知或未初始化的區域名稱");
}
#endif
/* Resolve the source spelling before emitting the canonical record type. */
static SeedRecord *visible_record(Span root) {
    if(reading_imported_entry) {
        if(is_qualifier(root) && take(".")) {
            Span member=name();
            SeedRecord *r=module_record(root,member);
            return r && (size_t)(r-records)<imported_records && member.p[0]!='_' ? r : NULL;
        }
        size_t i=first_name_index(&imported_aliases,root);
        if(i!=SIZE_MAX) {
            Span n=imported_symbols.items[i];
            return active_module ? module_record(active_module->owners.items[i],n) : record_type(n);
        }
    }
    SeedRecord *r=record_type(root);
    return r && (!reading_imported_entry || (size_t)(r-records)>=imported_records) ? r : NULL;
}

static inline int at_record_binding(void) {
    const char *saved=cursor;
    int result=0;
    if(take("var") || take("const")) {
        (void)name();
        if(take(":") && peek_word().n && !keyword(peek_word())) result=visible_record(name())!=NULL;
    }
    cursor=saved; return result;
}
#include "record_values.h"
#include "local_rules.h"
/* check-single 不一定產生程式診斷。宣告位置不依賴發射到 C 的來源標記。 */
static inline const char *integer_declaration_site(void) {
    statement_site();
    space();
    return cursor;
}
#ifndef VOILES_INTEGER_VALUES
static inline void begin_local(void) {
    const char *declaration=integer_declaration_site();
    int mutable=take("var");
    if(!mutable) expect("const");
    pending_local=name();
    if(mutable && !rust) append(&mutable_slots,pending_local);
    if(!local_allowed(DECLARE_INT,pending_local)) {
        if(single_source_io) { cursor=declaration; error("靜態錯誤: 同一作用域重複宣告變數"); }
        reject_duplicate_int();
    }
    space();
    if(single_source_io && !at(":")) error("語法錯誤: 一般變數宣告必須標註型別");
    expect(":"); expect("int");
    if(single_source_io && !mutable && !at("=")) { cursor+=strspn(cursor," \t"); error("語法錯誤: const 宣告時必須立即初始化"); }
    if(public_cli && !host_imported && !mutable && !at("=")) error("語法錯誤: const 宣告必須立即初始化");
    expect("="); single_expression("initial");
    if(rust) {
        fputs(mutable?"let mut v_":"let v_",out); write_span(pending_local); fputs(": i64 = ",out);
    } else fprintf(out,"int64_t local_%zu; {\n",locals.count);
}
static inline void end_local(void) {
    if(rust) fputs(";\n",out);
    else fprintf(out,"local_%zu = init; }\n",locals.count);
    append(&locals,pending_local);
}
#endif
static Names unary_functions, unary_calls, nullary_calls, seed_bool_functions, seed_bool_calls;
static size_t imported_count;
static Names async_functions;
/* 簽章表依語法順序登記，呼叫圖則在引數解析完才登記。
   巢狀呼叫或同一匯入別名的不同使用點不能拿函式名稱回推位置。 */
typedef struct { SourceSpan origin; const char *message; } ReturnSite;
static ReturnSite *scalar_sites, *unary_sites, *nullary_sites, *bool_sites;

static void register_call(Names *table,Span target) {
    size_t old=table->capacity;
    append(table,target);
    if(!public_cli || single_source_io) return;
    ReturnSite **rows=table==&seed_bool_calls ? &bool_sites : table==&calls ? &scalar_sites : table==&unary_calls ? &unary_sites : &nullary_sites;
    if(old!=table->capacity) {
        if(table->capacity>SIZE_MAX/sizeof(ReturnSite)) error("呼叫表過大");
        ReturnSite *next=realloc(*rows,table->capacity*sizeof *next);
        if(!next) error("記憶體不足");
        *rows=next;
    }
    if(table==&seed_bool_calls) {
        (*rows)[table->count-1]=(ReturnSite){diagnostic.origin,
            !host_imported && condition_site && diagnostic.origin.token.p==condition_site ?
            "靜態錯誤: 分支需要 bool 條件" : NULL};
        return;
    }
    (*rows)[table->count-1]=(ReturnSite){diagnostic.origin,
        !host_imported && (diagnostic.role==VALUE_RETURN || diagnostic.role==VALUE_TEXT)
            ? value_message(diagnostic) : NULL};
}
#include "call_checks.h"
#include "arguments.h"
#ifdef VOILES_SCALAR_CALLS
#include "scalar_calls.h"
#else
static inline void checked_call(Span target,int boolean,int awaited,int qualified) {
    if(imported_count && !qualified) {
        size_t slot=first_name_index(&imported_aliases,target);
        if(slot!=SIZE_MAX) target=imported_function(slot);
        else if(first_name_prefix(&functions,target,imported_count)!=SIZE_MAX)
            reject_hidden_call(target);
    }
    int reads_text=0;
    register_call(boolean ? &seed_bool_calls : &calls,target);
    expect("(");
    SeedSignature *sig=signature_of(target);
    if(!rust && !host_imported) fputs("SEED_CHECK(",out);
    if(sig) {
        if(is(sig->result,"none")) { reject_condition_type(); value_failure("none 不可當作純量"); }
        if(node_signature_type(sig->result)) error("容器或 Optional 結果不可當作純量");
        reads_text=multi_call(sig);
        size_t index=remember_call(target,awaited);
        call_checks.items[index].reads_text=reads_text;
        if(!host_imported) fputs(")",out);
        return;
    }
    if(boolean && rust) fputs("{\n",out);
    fputs("v_",out); write_span(target); fputs("(s, depth + 1",out);
    space();
    if(take(")")) register_call(&nullary_calls,target);
    else {
        size_t call_index=unary_calls.count;
        register_call(&unary_calls,target);
        append(&argument_types,(Span){0});
        append(&named_arguments,rust ? (Span){0} : argument_label());
        fputs(", ",out);
        Span type={0};
        space();
        if(digit(*cursor)) integer_literal();
        else if(!rust && (at("\"") || text_call_ahead())) {
            uses_text=1;
            type=(Span){"str",3};
            text_expression();
        } else {
            Span arg=name();
            size_t id=local_index(arg);
            type=local_record_type(locals.items[id]);
            if(collection_kind(arg)) {
                node_move(arg,1);
                type=(Span){"list[int]",9};
            } else if(text_name(arg) && take(".")) {
                expect("move"); expect("("); expect(")");
                text_id(arg);
                type=(Span){"str",3};
                transfer_text(id);
            } else if(text_name(arg) && starts(")")) {
                reads_text=1;
                type=(Span){"str",3};
                fprintf(out,"retain(local_%zu)",text_id(arg));
            } else if(type.n && starts(".")) {
                const char *saved=cursor;
                expect(".");
                if(take("move")) {
                    require_live_record(locals.items[id]); expect("("); expect(")");
                    emit_record_move(id,record_type(type));
                } else { cursor=saved; local_value(arg); type=(Span){0}; }
            } else local_value(arg);
        }
        argument_types.items[call_index]=type;
        expect(")");
    }
    fputs(rust ? ")?" : ")",out);
    if(!rust && !host_imported) fputs(")",out);
    size_t check=remember_call(target,awaited);
    call_checks.items[check].reads_text=reads_text;
    if(boolean && rust) fputs("\n}",out);
}
#endif
static inline void scalar_call(Span target,int boolean) {
    checked_call(target,boolean,0,0);
}
#ifdef VOILES_INTEGER_VALUES
#include "integer_values.h"
#else
static inline void atom(void) {
    if(!rust && take("await")) {
        Span target=name();
        if(is_qualifier(target) && take(".")) {
            Span symbol=name();
            if(symbol.p[0]=='_') reject_return_call("私有模組成員");
            if(!at("(") || exported_index(target,&functions,symbol)==SIZE_MAX || contains(&text_results,symbol))
                reject_return_call("需要模組整數函式");
            checked_call(symbol,0,1,1);
        } else checked_call(target,0,1,0);
        (void)visit_borrows(0,AWAIT_BORROW);
        return;
    }
    space();
    if(digit(*cursor)) { integer_literal(); return; }
    Span n=name();
    if(at("(") && standard_result(n)!=NOT_STANDARD) {
        if(standard_result(n)!=STANDARD_INT) error("一般整數運算需要 int 標準函式");
        emit_standard(n); return;
    }
    if(is_qualifier(n) && take(".")) {
        Span symbol=name();
        if(symbol.p[0]=='_') reject_return_call("私有模組成員");
        if(at("(")) {
            size_t i=exported_index(n,&functions,symbol);
            if(i==SIZE_MAX || contains(&text_results,symbol)) reject_return_call("需要模組整數函式");
            checked_call(symbol,0,0,1);
        } else if(contains(&shared_text,symbol)) {
            size_t id=exported_index(n,&shared_text,symbol);
            if(id==SIZE_MAX) error("未知模組字串");
            text_byte_slot(id);
        } else {
            if(exported_index(n,&shared_ints,symbol)==SIZE_MAX) error("未知共享整數");
            fputs("shared_",out); write_span(symbol);
        }
    } else if(!rust && (is(n,"len") || is(n,"stdout")) && starts("(") && uses_text) {
        expect("(");
        Span value=name();
        if(is(n,"len") && !contains(&locals,value)) reject_collection_return();
        if(is(n,"len") && collection_kind(value)) {
            fprintf(out,"((int64_t)local_%zu->size)",collection_slot(value,0));
            expect(")");
            return;
        }
        size_t id=text_id(value);
        expect(")");
        fprintf(out,is(n,"len") ? "length(local_%zu,SEED_SITE)" : "print_text(stdout,local_%zu,SEED_SITE)",id);
    } else if(is(n,"host")) {
        if(!host_imported) error("缺少 import host");
        expect("."); n=name(); int arity=host_arity(n); expect("(");
        fputs(rust?"s.":"s->host(s->context,\"",out); write_span(n);
        fputs(rust?"(":"\",",out);
        if(arity) string_literal(); else if(!rust) fputs("NULL",out);
        expect(")"); fputs(rust?")?":")",out);
    } else if(!starts("(")) local_value(n);
    else {
        if(returns_text(n) || factory(n)) value_failure("結果不可當作整數");
        scalar_call(n,0);
    }
}

#endif
static inline int at_end(void) { space(); return !*cursor; }
static inline void import_host(void) { expect("import"); expect("host"); host_imported=1; }
#include "list_body.h"
static void set_handler(unsigned);
static int single_outer_return;
static Names single_globals, single_booleans, single_mutable, single_pending;

#ifdef VOILES_SINGLE_DECLARATIONS
#include "seed_machine.h"
extern int64_t voiles_single_declarations_entry(SeedMachine *);
typedef struct {
    int local;
    Span binding, reference;
    const char *after_type, *value, *end;
} SingleDeclaration;
static int64_t single_decl_host(void *context,const char *op,const char *key) {
    SingleDeclaration *d=context;
    if(!strcmp(op,"decl_take")) return take(key);
    if(!strcmp(op,"at")) return at(key);
    if(strcmp(op,"single_decl")) abort();
    if(!strcmp(key,"local")) return d->local;
    if(!strcmp(key,"name")) { d->binding=name(); return 0; }
    if(!strcmp(key,"declared")) return contains(&single_globals,d->binding);
    if(!strcmp(key,"function")) return contains(&functions,d->binding);
    if(!strcmp(key,"horizontal")) { cursor+=strspn(cursor," \t"); return 0; }
    if(!strcmp(key,"initialize")) {
        d->after_type=cursor;
        if(!take("=")) return 0;
        space(); d->value=cursor;
        return 1;
    }
    if(!strcmp(key,"after_type")) { cursor=d->after_type; return 0; }
    if(!strcmp(key,"pending")) { append(&single_pending,d->binding); return 0; }
    if(!strcmp(key,"number")) {
        if(!digit(*cursor)) return 0;
        (void)unsigned_literal();
        return 1;
    }
    if(!strcmp(key,"reference")) {
        d->reference=name();
        return contains(&single_globals,d->reference);
    }
    if(!strcmp(key,"uninitialized")) return contains(&single_pending,d->reference);
    if(!strcmp(key,"boolean")) return contains(&single_booleans,d->reference);
    if(!strcmp(key,"newline")) { d->end=cursor; return skip_source_trivia(); }
    if(!strcmp(key,"end")) return !*cursor;
    if(!strcmp(key,"register")) {
        cursor=d->end;
        append(&single_globals,d->binding);
    } else if(!strcmp(key,"register_var")) append(&single_mutable,d->binding);
    else if(!strcmp(key,"register_bool")) append(&single_booleans,d->binding);
    else abort();
    return 0;
}
static void single_declaration(int local) {
    SingleDeclaration d={.local=local};
    SeedMachine machine={.context=&d,.host=single_decl_host};
    int mode=(int)voiles_single_declarations_entry(&machine);
    if(mode==-1) error("const");
    if(mode==-2) error("重複頂層名稱");
    if(mode==-3) error(":");
    if(mode==-4) error("語法錯誤: 首版僅接受明確的 int 或 bool 型別");
    if(mode==-5) error("語法錯誤: const 宣告時必須立即初始化");
    if(mode==-6) { cursor=d.value; error("靜態錯誤: 找不到已宣告且可讀取的具名變數"); }
    if(mode==-7) { cursor=d.value; error("靜態錯誤: 宣告初值與標註型別不一致"); }
    if(mode==-8) error("語法錯誤: 一般變數宣告必須標註型別");
    if(mode==-9) error("語法錯誤: 頂層宣告必須以換行分隔");
    if(mode) abort();
}
#endif

static inline void single_global(void) {
    space();
    if(!single_source_io) error("種子模組頂層需要函式或結構");
#ifdef VOILES_SINGLE_DECLARATIONS
    single_declaration(0);
#else
    int mutable=take("var");
    if(!mutable) expect("const");
    Span binding=name();
    if(contains(&single_globals,binding) || contains(&functions,binding)) error("重複頂層名稱");
    expect(":"); space();
    int boolean=take("bool");
    if(!boolean && !take("int")) error("語法錯誤: 首版僅接受明確的 int 或 bool 型別");
    const char *after_type=cursor;
    if(take("=")) {
        space(); const char *value=cursor;
        int rhs=take("true") || take("false");
        if(!rhs && digit(*cursor)) (void)unsigned_literal();
        else if(!rhs) {
            Span n=name();
            if(!contains(&single_globals,n) || contains(&single_pending,n)) { cursor=value; error("靜態錯誤: 找不到已宣告且可讀取的具名變數"); }
            rhs=contains(&single_booleans,n);
        }
        if(rhs!=boolean) { cursor=value; error("靜態錯誤: 宣告初值與標註型別不一致"); }
    } else if(!mutable) error("語法錯誤: const 宣告時必須立即初始化");
    else { cursor=after_type; append(&single_pending,binding); }
    append(&single_globals,binding);
    if(mutable) append(&single_mutable,binding);
    if(boolean) append(&single_booleans,binding);
    const char *end=cursor;
    if(!skip_source_trivia() && *cursor) error("語法錯誤: 頂層宣告必須以換行分隔");
    cursor=end;
#endif
}

#ifdef VOILES_LOCAL_RULES
/* 與名稱查詢使用不同宿主上下文，避免巢狀查詢改變載入游標。 */
typedef struct {
    const Names *input;
    size_t index, limit;
    int shared;
    Span current;
} GlobalLoad;
static int64_t global_load_host(void *context,const char *op,const char *key) {
    GlobalLoad *q=context;
    if(strcmp(op,"local_fact")) abort();
    if(!strcmp(key,"lookup")) return q->shared ? 6 : 5;
    if(!strcmp(key,"load_next")) {
        if(q->index==q->limit) return 0;
        q->current=q->input->items[q->index++];
        return 1;
    }
    Span n=q->current;
    if(!strcmp(key,"load_hidden")) return reading_imported_entry && q->index-1<imported_text_count;
    if(!strcmp(key,"load_mutable")) return contains(&single_mutable,n);
    if(!strcmp(key,"load_boolean")) return contains(&single_booleans,n);
    if(!strcmp(key,"load_registered")) return declaration_in(&mutable_slots,n);
    if(!strcmp(key,"load_pending")) return contains(&single_pending,n);
    if(!strcmp(key,"load_int")) append(&locals,n);
    else if(!strcmp(key,"load_placeholder")) append(&locals,(Span){"",0});
    else if(!strcmp(key,"load_var_bool")) append(&bool_vars,n);
    else if(!strcmp(key,"load_const_bool")) append(&bool_consts,n);
    else if(!strcmp(key,"load_register")) append(&mutable_slots,n);
    else if(!strcmp(key,"load_obligation")) append(&uninitialized,n);
    else abort();
    return 0;
}
static void load_global_slots(const Names *input,int shared) {
    GlobalLoad q={.input=input,.shared=shared};
    SeedMachine machine={.context=&q,.host=global_load_host};
    if(run_indexed_unit(voiles_local_rules_entry,machine,&q.index,&q.limit,input->count,2048)) abort();
}
#endif
static void load_single_globals(void) {
    /* 只在整次載入入口清空義務，不在每個分段清空。 */
    uninitialized.count=0;
#ifdef VOILES_LOCAL_RULES
    load_global_slots(&single_globals,0);
#else
    for(size_t i=0;i<single_globals.count;i++) {
        Span n=single_globals.items[i];
        int mutable=contains(&single_mutable,n);
        if(contains(&single_booleans,n)) append(mutable ? &bool_vars : &bool_consts,n);
        else append(&locals,n);
        if(mutable && !declaration_in(&mutable_slots,n)) append(&mutable_slots,n);
        if(contains(&single_pending,n)) append(&uninitialized,n);
    }
#endif
}
static void load_shared_slots(void) {
#ifdef VOILES_LOCAL_RULES
    load_global_slots(&shared_text,1);
#else
    for(size_t i=0;i<shared_text.count;i++)
        append(&locals,reading_imported_entry && i<imported_text_count ? (Span){"",0} : shared_text.items[i]);
#endif
}
static inline void single_decl_type(void) {
    if(!single_source_io || (!at("var") && !at("const"))) return;
    const char *saved=cursor;
#ifdef VOILES_SINGLE_DECLARATIONS
    single_declaration(1);
#else
    int mutable=take("var");
    if(!mutable) expect("const");
    (void)name(); space();
    if(!take(":")) error("語法錯誤: 一般變數宣告必須標註型別");
    space();
    if(!take("int") && !take("bool")) error("語法錯誤: 首版僅接受明確的 int 或 bool 型別");
    const char *after_type=cursor;
    if(!mutable && !at("=")) { cursor=after_type+strspn(after_type," \t"); error("語法錯誤: const 宣告時必須立即初始化"); }
#endif
    cursor=saved;
}
static void reject_main_result(const char *site,const char *reason) {
    if(public_cli && !single_source_io && !host_imported) {
        cursor=site;
        error("靜態錯誤: 跨檔直線執行需要已驗證的 int 函式簽章");
    }
    error(reason);
}
#ifdef VOILES_FUNCTION_HEADERS
#include "function_entry.h"
#endif
static inline void begin_function(void) {
#ifdef VOILES_FUNCTION_HEADERS
    FunctionEntry entry={0};
    if(read_function_entry(&entry)) return;
    Span n=entry.n, parameter=entry.parameter, param_type=entry.type;
#else
    diagnostic=(DiagnosticSite){0};
    delayed_names.count=delayed_sites.count=0;
    single_outer_return=0;
    space(); const char *function_site=cursor;
    if(single_source_io && !at("fn")) { space(); error("語法錯誤: 首版頂層只接受 fn、const、var 宣告"); }
    if(returned_record) { returned_record=NULL; set_handler(0); }
    none_result=decimal_result=text_result=collection_result=optional_result=0;
    int asynchronous=!rust && take("async");
    expect("fn"); Span n=name();
    if(single_source_io) {
        const char *saved=cursor;
        expect("("); space();
        if(!at(")")) error("語法錯誤: 首版函式不得有參數");
        cursor=saved;
    }
    if(asynchronous) {
        check_await(WAIT_ENTRY,n);
        append(&async_functions,n);
    }
    if (import_name_taken(n) || record_type(n) || contains(&functions,n)) reject_duplicate_function(n);
    append(&functions,n);
    locals.count=0;
    if(!rust && !host_imported) {
        bool_vars.count=bool_consts.count=0;
        if(single_source_io) {
            if(contains(&single_globals,n)) error("重複頂層名稱");
            load_single_globals();
        }
        SeedSignature *sig=signature_of(n);
        if(sig && sig->scalar) { scalar_declaration(sig,asynchronous,function_site); return; }
    }
    expect("(");
    Span parameter={0}, param_type={0};
    SeedRecord *parameter_record=NULL;
    if(!take(")")) {
        if(shared_text.count) error("共享字串子集僅支援無參數函式");
        if(is(n,"main")) error("main 不接受參數");
        parameter=name(); expect(":");
        if(asynchronous) check_await(WAIT_RAW_PARAMETER,peek_word());
        if(!rust && take("float")) { decimal_signature(n,parameter); return; }
        if(take("list")) {
            const char *saved=cursor;
            expect("["); expect("int"); expect("]");
            if(at(",")) { cursor=saved; list_signature(n,parameter); return; }
            if(rust) error("清單參數需要原生輸出");
            uses_nodes=uses_text=1;
            param_type=(Span){"list[int]",9};
            register_collection(parameter,1);
        } else if(!rust && take("str")) {
            uses_text=1;
            param_type=(Span){"str",3};
            append(&text_locals,parameter);
        } else if(!take("int")) {
            parameter_record=visible_record(name());
            if(rust || !parameter_record) error("未支援的參數型別");
            param_type=parameter_record->name;
            append(&record_bindings,parameter); append(&binding_types,param_type);
        }
        if(asynchronous) check_await(WAIT_TAIL,parameter);
        if(!rust && at(",")) { multi_signature(n,parameter,param_type); return; }
        append(&parameters,parameter);
        append(&parameter_types,param_type); expect(")");
        append(&locals,parameter); append(&unary_functions,n);
    }
    load_shared_slots();
    expect("->"); seed_returns_bool=take("bool");
    if(seed_returns_bool) {
        if(asynchronous) check_await(WAIT_RESULT,(Span){"bool",4});
        if(is(n,"main")) {
            if(single_source_io) { cursor=function_site; error("靜態錯誤: 首版入口 fn main() 必須標註 -> int"); }
            reject_main_result(function_site,"main 必須返回 int");
        }
        append(&seed_bool_functions,n);
    } else if(!rust && take("str")) {
        if(asynchronous) check_await(WAIT_TEXT,(Span){"str",3});
        if(is(n,"main")) reject_main_result(function_site,"需要整數入口");
        text_result=uses_text=1;
        append(&text_results,n);
    } else if(!rust && record_type(peek_word())) {
        if(asynchronous) check_await(WAIT_FACTORY,peek_word());
        if(parameter.n || is(n,"main")) error("結構工廠需要無參數函式");
        returned_record=record_type(name()); set_handler(0);
        append(&factories,n); append(&factory_types,returned_record->name);
    } else expect("int");
#endif
    if(returned_record) fprintf(out,"static SeedRecord%zu v_",(size_t)(returned_record-records));
    else fputs(rust?"fn v_":text_result?"static Text *v_":"static int64_t v_",out);
    write_span(n);
    fputs(rust ? "(s: &mut Machine, depth: usize" : "(SeedMachine *s, unsigned depth",out);
    if(parameter.n) {
        if(rust) { fputs(", v_",out); write_span(parameter); fputs(": i64",out); }
        else if(is(param_type,"list[int]")) fputs(", Node *argument_0",out);
        else if(is(param_type,"str")) fputs(", Text *argument_0",out);
#ifndef VOILES_FUNCTION_HEADERS
        else if(parameter_record) fprintf(out,", SeedRecord%zu %s",(size_t)(parameter_record-records),
                                         parameter_record->owns_text?"argument_0":"local_0");
#endif
        else fputs(", int64_t local_0",out);
    }
    fputs(rust ? (seed_returns_bool ? ") -> Result<bool,Fault> {\ns.enter(depth)?;\n" : ") -> R {\ns.enter(depth)?;\n")
               : ") {\nseed_enter(s, depth);\n",out);
#ifndef VOILES_FUNCTION_HEADERS
    if(parameter_record && parameter_record->owns_text) {
        owned_record_parameter=1;
        size_t id=(size_t)(parameter_record-records);
        fprintf(out,"__attribute__((cleanup(drop_%zu))) SeedRecord%zu local_0=argument_0;\n",id,id);
    }
#endif
    if(is(param_type,"list[int]")) fputs("AUTO_NODE local_0=argument_0;\n",out);
    if(is(param_type,"str")) fputs("AUTO_TEXT local_0=argument_0;\n",out);
}
static inline void check_slot(const char *local) {
    if(!local || (strcmp(local,"left") && strcmp(local,"right") && strcmp(local,"result") && strcmp(local,"init")))
        error("無效種子暫存名稱");
}
/* 同一份回傳型別供區塊、尾端及提前返回查詢，選路由各 voil 單元決定。 */
static inline int result_fact(const char *key) {
    if(!strcmp(key,"record")) return returned_record!=NULL;
    if(!strcmp(key,"none")) return none_result;
    if(!strcmp(key,"bool")) return seed_returns_bool;
    if(!strcmp(key,"decimal")) return decimal_result;
    if(!strcmp(key,"text")) return text_result;
    if(!strcmp(key,"collection")) return collection_result;
    if(!strcmp(key,"optional")) return optional_result;
    abort();
}
static int at_none_call(void) {
    SeedSignature *sig=signature_of(peek_word());
    return sig && is(sig->result,"none");
}
static void emit_none_call(void) {
#ifdef VOILES_SCALAR_CALLS
    ScalarCall frame={.target=name(),.effect=1};
    SeedMachine machine={.context=&frame,.host=invoke_host};
    /* 只從已核對過 none 簽章的語句和返回式進入。 */
    if(voiles_scalar_calls_entry(&machine)) abort();
#else
    Span target=name();
    expect("("); fputs("SEED_CHECK(",out);
    multi_call(signature_of(target));
    remember_call(target,0); fputs(")",out);
#endif
}
#ifndef VOILES_FLOW
static void none_value(void) {
    if(take("none")) fputs("0",out);
    else if(at_none_call()) emit_none_call();
    else value_failure("需要 none 返回值");
    if(!at("}")) error("none 返回後需要結束區塊");
}
#endif
#include "native_integer.h"
#include "standard_calls.h"
#ifdef VOILES_FLOW
static inline void term(const char *local);
#else
static inline void term(const char *local) {
    check_slot(local);
    if(condition_site && (!strcmp(local,"left") || !strcmp(local,"right")) &&
       (at("none") || at("true") || at("false") || at("\""))) reject_condition_type();
    if(returned_record && !strcmp(local,"result")) {
        diagnostic.role=VALUE_RECORD_RESULT;
        size_t id=local_index(name());
        expect("."); expect("move"); expect("("); expect(")");
        fprintf(out,"SeedRecord%zu result=",(size_t)(returned_record-records));
        emit_record_move(id,returned_record);
        fputs(";\n",out);
        if(!at("}")) error("結構返回後需要結束區塊");
        return;
    }
    if(none_result && !strcmp(local,"result")) {
        fputs("int64_t result=",out); none_value(); fputs(";\n",out); return;
    }
    if(optional_result && !strcmp(local,"result")) {
        fputs("Node *result=({\n",out);
        optional_value(optional_result,OPTIONAL_RETURN);
        if(!at("}")) error("Optional 返回後需要結束區塊");
        fputs("move_node(&candidate); });\n",out);
        return;
    }
    if(collection_result && !strcmp(local,"result")) {
        fputs("Node *result=",out);
        if(at_collection_call()) collection_call(collection_result);
        else node_move(name(),collection_result);
        if(!at("}")) error("容器返回後需要結束區塊");
        fputs(";\n",out);
        return;
    }
    if(text_result && !strcmp(local,"result")) {
        diagnostic.role=VALUE_TEXT_RESULT;
        fputs("Text *result=",out);
        text_expression();
        if(!at("}")) error("字串返回值後需要結束區塊");
        fputs(";\n",out);
        return;
    }
    if(decimal_result && !strcmp(local,"result")) {
        fputs("int64_t result=",out);
        decimal_expression(); fputs(";\n",out);
        return;
    }
    if(element && !strcmp(local,"result")) { list_result(); return; }
    if(program_diagnostics && !strcmp(local,"result") && (at("true") || at("false"))) {
        space();
        if(single_source_io) error("靜態錯誤: 回傳值型別與函式標註不一致");
        cursor=return_site;
        error("靜態錯誤: 需要已驗證的 int 返回值");
    }
    if(rust) { atom(); return; }
    fprintf(out,"int64_t %s; {\n",local);
    if(strcmp(local,"result") || !compound_return()) native_product(0);
    fprintf(out,"%s = operand_0; }\n",local);
}
#endif
#ifndef VOILES_OPERATORS
static inline void additive_term(const char *local) {
    check_slot(local);
    space(); const char *position=cursor;
    int subtract=at("-");
    expect(subtract ? "-" : "+");
    if(rust) {
        fputs(subtract ? ".checked_sub(" : ".checked_add(",out);
        atom();
        fputs(").ok_or(Fault::Overflow)?",out);
    } else {
        fputs("{\n",out);
        native_product(0);
        emit_arithmetic_site(position);
        fprintf(out,"%s = seed_%s(%s,operand_0); }\n",local,subtract?"sub":"add",local);
    }
}
#endif
/* 保持各加減項的深度及錯誤位置。同層長鏈不消耗語法遞迴深度。 */
static inline void term_chain(const char *local) {
    term(local);
    if(!at("+") && !at("-")) return;
#ifdef VOILES_OPERATORS
    drive_operators((OperatorFrame){.mode="tail",.local=local});
#else
    while(at("+") || at("-")) additive_term(local);
#endif
}
static const char *comparison_op[192];
static int implicit_body[192], continuation;
static void inspect_flow_body(void);
static void push_body_scope(void) {
    entry_pending[nesting]=copy_pending();
    scope_base[nesting].node_moves=node_changes.count;
    scope_base[nesting].moves=restricted_moves;
    scope_base[nesting].pending_text=0;
    scope_base[nesting].expired=invalid_aliases.count;
    scope_base[nesting].ints=locals.count; scope_base[nesting].vars=bool_vars.count;
    scope_base[nesting].constants=bool_consts.count; comparison_op[nesting]=NULL;
    implicit_body[nesting++]=continuation;
}
static void pop_body_scope(void) {
    --nesting;
    restore_pending(entry_pending[nesting]);
    locals.count=scope_base[nesting].ints;
    bool_vars.count=scope_base[nesting].vars;
    bool_consts.count=scope_base[nesting].constants;
    restricted_moves=scope_base[nesting].moves;
    node_changes.count=scope_base[nesting].node_moves;
}
#ifdef VOILES_BODY_SCOPE
#include "body_scope.h"
#else
static inline void begin_body(void) {
    condition_site=NULL;
    if(nesting==192) error("種子解析巢狀過深");
    if(!nesting && program_diagnostics && !single_source_io) {
        diagnostic.object_result=returned_record!=NULL;
        diagnostic.text_result=text_result;
        diagnostic.typed_signature=seed_returns_bool || decimal_result || none_result || optional_result || collection_result ||
            bool_consts.count || bool_vars.count;
    }
    push_body_scope();
    if(!continuation) expect("{");
    continuation=0;
    if(single_source_io) {
        space();
        if(at("}")) error("語法錯誤: 語句區塊至少必須有一條語句");
    }
    if(program_diagnostics && !single_source_io && nesting==1) inspect_flow_body();
    if(element) {
        scope_base[nesting-1].constants=0;
        list_statements(0);
    }
}
static inline void end_body(void) {
    if(!nesting) error("種子區塊邊界錯誤");
    pop_body_scope();
    if(!loop_depth) invalid_aliases.count=scope_base[nesting].expired;
    if(!implicit_body[nesting]) expect("}");
    else if(!at("}")) error("條件延續缺少區塊結尾");
    if(single_source_io && !nesting && !single_outer_return) {
        cursor+=strspn(cursor," \t");
        if(!*cursor && cursor>source) --cursor;
        error("語法錯誤: 函式最外層最後一條語句必須為明確 return");
    }
}
static inline void begin_return(void) { if(nesting==1) single_outer_return=1; statement_site(); space(); return_site=cursor; expect("return"); single_expression("return"); if(rust) fputs("Ok(",out); }
static inline void end_return(void) { fputs(rust?")\n":"return result;\n",out); }
static inline void if_condition_start(void) {
    expect("if"); space();
    if(single_source_io && !at("(")) error("語法錯誤: if 與 else if 條件須有完整圓括號");
    expect("("); single_expression("condition");
}
static inline void begin_if(void) {
    statement_site(); condition_site=last_emitted_site;
    if(single_source_io && at("}")) {
        space();
        ++cursor;
        if(!*cursor) --cursor;
        error("語法錯誤: 函式最外層最後一條語句必須為明確 return");
    }
    if_condition_start();
    if(rust) fputs("if ",out);
}
#endif
static inline void boolean_expression(void);
static unsigned condition_depth;
static void missing_comparison(void) {
    if(public_cli && !single_source_io && condition_site && at("!")) {
        space();
        error("語法錯誤: if 條件需要右括號");
    }
    value_failure("需要比較運算子");
}
#ifdef VOILES_BOOLEAN_LOGIC
#include "boolean_logic.h"
#else
static inline int at_boolean_group(void) {
    if(!at("(")) return 0;
    const char *saved=cursor;
    expect("(");
    size_t depth=1;
    while(depth) {
        space();
        if(!*cursor) error("缺少條件右括號");
        if(tokens) {
            if(*cursor=='(') ++depth;
            else if(*cursor==')') --depth;
            cursor=source+current_token()->end;
            continue;
        }
        if(*cursor=='"') {
            ++cursor;
            while(*cursor && *cursor!='"') {
                if(*cursor=='\\' && cursor[1]) ++cursor;
                ++cursor;
            }
            if(!*cursor) error("字串尚未結束");
        } else if(*cursor=='(') ++depth;
        else if(*cursor==')') --depth;
        ++cursor;
    }
    space();
    int boolean=!strchr("+-*/<>!=",*cursor);
    cursor=saved;
    return boolean;
}
static inline int at_boolean_condition(void) {
    Span n=peek_word();
    if(decimal_operand() || record_operand("bool") || at_boolean_group() || at("not") || at("true") || at("false") || bool_name(n)) return 1;
    if(!n.n) return 0;
    const char *saved=cursor;
    cursor=n.p+n.n;
    int standalone=at_boolean_group();
    space();
    standalone=standalone && !strchr("+-*/<>!=",*cursor);
    cursor=saved;
    return standalone;
}
static inline void boolean_operand(void) {
    if(record_operand("bool")) { record_scalar("bool"); return; }
    if(at("true") || at("false") || bool_name(peek_word())) {emit_bool_value(); return;}
    scalar_call(name(),1);
}
static inline const char *read_comparison(void) {
    static const char *const operators[]={"!=","==","<=",">=","<",">"};
    for(size_t i=0;i<sizeof operators/sizeof operators[0];i++) {
        if(take(operators[i])) {
            if(rust) fprintf(out," %s ",operators[i]);
            return operators[i];
        }
    }
    missing_comparison();
    return NULL;
}
static inline size_t open_negations(void) {
    size_t count=0;
    while(take("not")) { ++count; if(rust) fputs("!(",out); }
    return count;
}
static inline void close_negations(size_t count) {
    while(count--) fputc(')',out);
}
static inline void condition_operand(void) {
    size_t negations=open_negations();
    if(at_boolean_group()) {
        if(condition_depth>=128) error("種子條件巢狀過深");
        ++condition_depth;
        expect("(");
        fputs(rust ? "(" : "int grouped; {\n",out);
        boolean_expression(); expect(")");
        fputs(rust ? ")" : "grouped = done || part; } part = grouped;\n",out);
        --condition_depth;
    } else if(decimal_operand()) {
        fputs("int64_t lhs=",out);
        decimal_expression(); expect("!=");
        fputs("; part=decimal_unequal(lhs,",out);
        decimal_expression(); fputs(");\n",out);
    } else if(at_boolean_condition()) {
        if(!rust) fputs("part = ",out);
        boolean_operand();
        if(public_cli && !rust && take("!=")) {
            fputs("; part = part != (",out);
            if(at("none") || digit(*cursor)) reject_condition_type();
            boolean_operand();
            fputs(")",out);
        }
        if(!rust) fputs(";\n",out);
    } else {
        term_chain("left");
        const char *op=read_comparison();
        term_chain("right");
        if(!rust) fprintf(out,"part = left %s right;\n",op);
    }
    if(rust) close_negations(negations);
    else if(negations%2) fputs("part = !part;\n",out);
}
#endif
static inline void comparison(void) {
    if(!nesting) error("比較式缺少本體");
    comparison_op[nesting-1]=read_comparison();
}
static inline void condition_tail(void) {
#ifdef VOILES_OPERATORS
    parse_operators("condition",0);
#else
    while(at("and") || at("or")) {
        int conjunction=take("and");
        if(!conjunction) expect("or");
        if(rust) fputs(conjunction ? " && " : " || ",out);
        else fputs(conjunction ? "if (!done && part) {\n" :
                   "done = done || part; if (!done) {\n",out);
        condition_operand();
        if(!rust) fputs("}\n",out);
    }
#endif
}
static inline void boolean_expression(void) {
    if(!rust) fputs("int done=0, part; {\n",out);
    condition_operand();
    if(!rust) fputs("}\n",out);
    condition_tail();
}
static inline void boolean_result(void) {
    boolean_expression();
    if(!rust) fputs("int64_t result = done || part;\n",out);
}
#ifndef VOILES_BOOLEAN_LOGIC
static inline void end_condition(void) {
    if(at("<") || at(">") || at("==") || at("!=")) reject_condition_type();
    expect(")");
    condition_site=NULL;
}
static inline void boolean_branch(void) {
    boolean_expression(); end_condition();
    fputs(rust ? " {\n" : "if (done || part) {\n",out);
}
static inline void branch(void) {
    if(!nesting || !comparison_op[nesting-1]) error("缺少比較運算子");
    if(at("and") || at("or")) {
        if(!rust) fprintf(out,"int done=0, part=left %s right;\n",comparison_op[nesting-1]);
        condition_tail(); end_condition();
        fputs(rust ? " {\n" : "if (done || part) {\n",out);
        return;
    }
    end_condition();
    if(rust) fputs(" {\n",out);
    else fprintf(out,"if (left %s right) {\n",comparison_op[nesting-1]);
}
#endif
#ifndef VOILES_BODY_SCOPE
static inline void alternative(void) {
    if(!take("else")) {
        if(rust || at("}")) error("條件分支缺少返回值");
        continuation=1;
    }
    fputs("} else {\n",out);
}
#endif
static inline void close_block(void) { fputs("}\n",out); }
#include "native_statements.h"
