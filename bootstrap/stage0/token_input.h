/* Compact scanner rows use half-open byte offsets. Lookahead in the seed
   saves and restores source pointers, so token lookup must also rewind. */
typedef struct { size_t start, end; unsigned kind; } SeedToken;
static SeedToken *tokens;
static size_t token_count;

#ifdef VOILES_DIAGNOSTIC
/* 僅保存索引，不保留記號指標。每次按當前表重驗 lower_bound 的兩側，
   因此來源倒退、表被替換或重配後，舊提示也不會跳過邊界診斷。 */
static size_t token_hint;
typedef struct { size_t low,high,mid,offset; } TokenSearch;
static int token_candidate(TokenSearch *q,size_t index) {
    if(index>=token_count) return 3;
    if(tokens[index].start<q->offset) return 1;
    if(index && tokens[index-1].start>=q->offset) return 2;
    q->low=q->high=index;
    return 0;
}
static int64_t token_search_host(void *context,const char *op,const char *key) {
    TokenSearch *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"token_right_probe")) q->low=q->mid+1;
    else if(!strcmp(key,"token_left_probe")) q->high=q->mid;
    else if(!strcmp(key,"delimiter_mode")) return 8;
    else if(!strcmp(key,"token_here")) return token_candidate(q,token_hint);
    else if(!strcmp(key,"token_after")) return token_candidate(q,token_hint+1);
    else if(!strcmp(key,"token_before")) return token_candidate(q,token_hint-1);
    else if(strcmp(key,"token_probe")) abort();
    if(q->low==q->high) return 0;
    q->mid=q->low+(q->high-q->low)/2;
    return tokens[q->mid].start<q->offset ? 1 : 2;
}
#endif
static const SeedToken *current_token(void) {
    size_t offset=(size_t)(cursor-source);
#ifdef VOILES_DIAGNOSTIC
    TokenSearch q={.high=token_count,.offset=offset};
    SeedMachine machine={.context=&q,.host=token_search_host};
    if(voiles_diagnostic_entry(&machine) || q.low!=q.high) abort();
    size_t low=q.low;
#else
    size_t low=0, high=token_count;
    while(low<high) {
        size_t mid=low+(high-low)/2;
        if(tokens[mid].start<offset) low=mid+1;
        else high=mid;
    }
#endif
    if(low==token_count || (low && tokens[low-1].end>offset))
        error("解析位置不在記號邊界");
#ifdef VOILES_DIAGNOSTIC
    token_hint=low;
#endif
    return &tokens[low];
}

#ifdef VOILES_DIAGNOSTIC
/* 數值與索引保留 size_t 表示，不經有號宿主回傳值截斷。 */
typedef struct { const char *next; size_t value,budget; unsigned digit; } TokenNumber;
static int64_t token_number_host(void *context,const char *op,const char *key) {
    TokenNumber *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 9;
    if(!strcmp(key,"number_next")) {
        if(!q->budget || !digit(*q->next)) return 0;
        --q->budget;
        q->digit=(unsigned)(*q->next++-'0');
        return 1;
    }
    if(!strcmp(key,"number_overflow")) return q->value>(SIZE_MAX-q->digit)/10;
    if(!strcmp(key,"number_commit")) { q->value=q->value*10+q->digit; return 0; }
    abort();
}
#endif
static size_t token_number(const char **row,char separator) {
    const char *p=*row;
    if(!digit(*p)) error("記號欄位需要十進位數字");
#ifdef VOILES_DIAGNOSTIC
    TokenNumber q={.next=p};
    while(digit(*q.next)) {
        const char *before=q.next;
        q.budget=2048;
        SeedMachine machine={.context=&q,.host=token_number_host};
        int64_t result=voiles_diagnostic_entry(&machine);
        if(result==-1) error("記號數值溢位");
        if(result || q.next<=before || (digit(*q.next) && q.budget)) abort();
    }
    p=q.next;
    size_t value=q.value;
#else
    size_t value=0;
    while(digit(*p)) {
        unsigned d=(unsigned)(*p++-'0');
        if(value>(SIZE_MAX-d)/10) error("記號數值溢位");
        value=value*10+d;
    }
#endif
    if(*p!=separator) error("記號列格式錯誤");
    *row=p+1;
    return value;
}

#ifdef VOILES_DIAGNOSTIC
/* 字串記號只核對跨度，不提前套用一般字串的 ASCII／跳脫語意。 */
typedef struct { const char *next,*end; size_t budget; int mode; } TokenSpan;
static int64_t token_span_host(void *context,const char *op,const char *key) {
    TokenSpan *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return q->mode;
    if(!strcmp(key,"validate_next")) {
        if(q->next==q->end || !q->budget) return 0;
        --q->budget;
        return 1;
    }
    if(!strcmp(key,"validate_word")) return word(*q->next);
    if(!strcmp(key,"validate_digit")) return digit(*q->next);
    if(!strcmp(key,"validate_byte")) return (unsigned char)*q->next;
    if(!strcmp(key,"validate_end")) return q->next==q->end;
    if(!strcmp(key,"validate_advance")) { ++q->next; return 0; }
    abort();
}
static void validate_token_body(const char *p,const char *end,int mode) {
    TokenSpan q={.next=p,.end=end,.mode=mode};
    while(q.next<q.end) {
        const char *before=q.next;
        q.budget=2048;
        SeedMachine machine={.context=&q,.host=token_span_host};
        int64_t result=voiles_diagnostic_entry(&machine);
        if(result==1) error("無效名稱跨度");
        if(result==2) error("整數跨度錯誤");
        if(result==3) error("字串跨度錯誤");
        if(result==4) error("字串跳脫未完成");
        if(result || q.next<=before || q.next>q.end || (q.next<q.end && q.budget)) abort();
    }
}
/* 記號表已保證非空且位於來源內。次位可讀到結尾 NUL，箭頭判斷
   不能因為輸入記號被錯誤切成一位就改用一般符號規則。 */
typedef struct { const char *start,*end; unsigned kind; } TokenShape;
static int64_t token_shape_host(void *context,const char *op,const char *key) {
    const TokenShape *q=context;
    const char *p=q->start,*end=q->end;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 20;
    if(!strcmp(key,"shape_kind")) return q->kind;
    if(!strcmp(key,"shape_name")) return first(*p);
    if(!strcmp(key,"shape_digit")) return digit(*p);
    if(!strcmp(key,"shape_keyword")) return keyword((Span){p,(size_t)(end-p)});
    if(!strcmp(key,"following_word")) return word(*end);
    if(!strcmp(key,"following_digit")) return digit(*end);
    if(!strcmp(key,"shape_first")) return (unsigned char)*p;
    if(!strcmp(key,"shape_second")) return (unsigned char)p[1];
    if(!strcmp(key,"shape_last")) return (unsigned char)end[-1];
    if(!strcmp(key,"shape_single")) return end-p==1;
    if(!strcmp(key,"shape_pair")) return end-p==2;
    if(!strcmp(key,"check_name")) validate_token_body(p,end,10);
    else if(!strcmp(key,"check_integer")) validate_token_body(p,end,11);
    else if(!strcmp(key,"check_string") && end-p>=2) validate_token_body(p+1,end-1,12);
    else abort();
    return 0;
}
static void validate_span(SeedToken t) {
    TokenShape shape={source+t.start,source+t.end,t.kind};
    SeedMachine machine={.context=&shape,.host=token_shape_host};
    int64_t result=voiles_diagnostic_entry(&machine);
    if(result==1) error("名稱遭截斷");
    if(result==2) error("名稱分類錯誤");
    if(result==3) error("整數記號錯誤");
    if(result==4) error("字串記號錯誤");
    if(result==5) error("箭頭記號錯誤");
    if(result==6) error("種子需要精簡模式的有效記號");
    if(result) abort();
}
#else
static void validate_span(SeedToken t) {
    const char *p=source+t.start, *end=source+t.end;
    if(first(*p)) {
        for(const char *q=p;q<end;q++) if(!word(*q)) error("無效名稱跨度");
        if(word(*end)) error("名稱遭截斷");
        if(t.kind!=(keyword((Span){p,t.end-t.start}) ? 1u : 2u)) error("名稱分類錯誤");
    } else if(digit(*p)) {
        if(t.kind!=3 || digit(*end)) error("整數記號錯誤");
        for(;p<end;p++) if(!digit(*p)) error("整數跨度錯誤");
    } else if(*p=='"') {
        if(t.kind!=4 || end-p<2 || end[-1]!='"') error("字串記號錯誤");
        for(++p;p<end-1;p++) {
            if(*p=='"' || *p=='\r' || *p=='\n') error("字串跨度錯誤");
            if(*p=='\\' && ++p==end-1) error("字串跳脫未完成");
        }
    } else if(*p=='-' && p[1]=='>') {
        if(t.kind!=6 || end-p!=2) error("箭頭記號錯誤");
    } else if(t.kind!=5 || end-p!=1 || (unsigned char)*p>=128 || *p=='#') {
        error("種子需要精簡模式的有效記號");
    }
}
#endif

/* 註解內部的換行不分隔語句。 */
#ifdef VOILES_DIAGNOSTIC
typedef struct { size_t budget; int newline; } TriviaScan;
static int64_t trivia_host(void *context,const char *op,const char *key) {
    TriviaScan *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 6;
    if(!strcmp(key,"trivia_next")) {
        if(!q->budget) return 4;
        --q->budget;
        cursor+=strspn(cursor," \t");
        if(*cursor=='\r' || *cursor=='\n') return 1;
        if(*cursor=='#') return 2;
        if(!strncmp(cursor,"\"\"\"",3)) return 3;
        return 0;
    }
    if(!strcmp(key,"trivia_newline")) { q->newline=1; ++cursor; return 0; }
    if(!strcmp(key,"trivia_line")) { cursor+=strcspn(cursor,"\r\n"); return 0; }
    if(!strcmp(key,"trivia_block")) {
        const char *end=strstr(cursor+3,"\"\"\"");
        if(!end) return 0;
        cursor=end+3;
        return 1;
    }
    if(!strcmp(key,"trivia_separated")) return q->newline;
    abort();
}
static int scan_source_trivia(void) {
    /* 普通記號及水平空白的快速路徑，不需要建立語意機器。 */
    cursor+=strspn(cursor," \t");
    if(*cursor!='\r' && *cursor!='\n' && *cursor!='#' && strncmp(cursor,"\"\"\"",3)) return 0;
    TriviaScan q={0};
    for(;;) {
        const char *before=cursor;
        q.budget=2048;
        SeedMachine machine={.context=&q,.host=trivia_host};
        int64_t result=voiles_diagnostic_entry(&machine);
        if(result>=-1 && result<=1) return (int)result;
        if(result!=2 || q.budget || cursor<=before) abort();
    }
}
#else
static int scan_source_trivia(void) {
    int newline=0;
    for(;;) {
        cursor+=strspn(cursor," \t");
        if(*cursor=='\r' || *cursor=='\n') {
            newline=1;
            ++cursor;
            continue;
        }
        if(*cursor=='#') {
            cursor+=strcspn(cursor,"\r\n");
        } else if(!strncmp(cursor,"\"\"\"",3)) {
            const char *end=strstr(cursor+3,"\"\"\"");
            if(!end) return -1;
            cursor=end+3;
        } else return newline;
    }
}
#endif

static int skip_source_trivia(void) {
    int result=scan_source_trivia();
    if(result<0) error("語法錯誤: 多行註解缺少結束標記");
    return result;
}

#ifdef VOILES_DIAGNOSTIC
typedef struct {
    const char *rows;
    size_t length,capacity,budget,kind,start,end;
    SeedToken item;
    int done;
} TokenLoad;
static int64_t token_load_host(void *context,const char *op,const char *key) {
    TokenLoad *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 13;
    if(!strcmp(key,"row_next")) {
        if(q->done || !q->budget) return 0;
        --q->budget;
        skip_source_trivia();
        q->kind=token_number(&q->rows,' ');
        q->start=token_number(&q->rows,' ');
        q->end=token_number(&q->rows,'\n');
        q->item=(SeedToken){q->start,q->end,(unsigned)q->kind};
        return 1;
    }
    if(!strcmp(key,"row_position")) return q->start==(size_t)(cursor-source) && q->end<=q->length && q->end>=q->start;
    if(!strcmp(key,"row_eof")) return q->kind==9;
    if(!strcmp(key,"row_eof_valid")) return q->start==q->length && q->end==q->length && !*q->rows;
    if(!strcmp(key,"row_kind_valid")) return q->kind>=1 && q->kind<=6 && q->start!=q->end;
    if(!strcmp(key,"row_validate")) { validate_span(q->item); return 0; }
    if(!strcmp(key,"row_append")) {
        if(token_count==q->capacity) {
            if(q->capacity>SIZE_MAX/sizeof *tokens/2) error("記號過多");
            q->capacity=q->capacity ? q->capacity*2 : 128;
            SeedToken *next=realloc(tokens,q->capacity*sizeof *tokens);
            if(!next) error("記憶體不足");
            tokens=next;
        }
        tokens[token_count++]=q->item;
        return 0;
    }
    if(!strcmp(key,"row_finish")) { q->done=1; return 0; }
    if(!strcmp(key,"row_advance")) { cursor=source+q->end; return 0; }
    abort();
}
#endif
static void read_tokens(const char *rows) {
#ifdef VOILES_DIAGNOSTIC
    token_hint=0;
    TokenLoad q={.rows=rows,.length=strlen(source)};
    while(!q.done) {
        size_t before=token_count;
        q.budget=2048;
        SeedMachine machine={.context=&q,.host=token_load_host};
        int64_t result=voiles_diagnostic_entry(&machine);
        if(result==1) error("記號與來源位置不符");
        if(result==2) error("記號結尾錯誤");
        if(result==3) error("記號類別或長度錯誤");
        if(result || token_count<=before || (!q.done && q.budget)) abort();
    }
    cursor=source;
#else
    size_t length=strlen(source), capacity=0;
    for(;;) {
        skip_source_trivia();
        size_t kind=token_number(&rows,' ');
        size_t start=token_number(&rows,' ');
        size_t end=token_number(&rows,'\n');
        if(start!=(size_t)(cursor-source) || end>length || end<start)
            error("記號與來源位置不符");
        SeedToken t={start,end,(unsigned)kind};
        if(kind==9) {
            if(start!=length || end!=length || *rows) error("記號結尾錯誤");
        } else {
            if(kind<1 || kind>6 || start==end) error("記號類別或長度錯誤");
            validate_span(t);
        }
        if(token_count==capacity) {
            if(capacity>SIZE_MAX/sizeof *tokens/2) error("記號過多");
            capacity=capacity ? capacity*2 : 128;
            SeedToken *next=realloc(tokens,capacity*sizeof *tokens);
            if(!next) error("記憶體不足");
            tokens=next;
        }
        tokens[token_count++]=t;
        if(kind==9) break;
        cursor=source+end;
    }
    cursor=source;
#endif
}
