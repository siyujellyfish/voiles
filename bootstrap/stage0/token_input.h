/* Compact scanner rows use half-open byte offsets. Lookahead in the seed
   saves and restores source pointers, so token lookup must also rewind. */
typedef struct { size_t start, end; unsigned kind; } SeedToken;
static SeedToken *tokens;
static size_t token_count;

static const SeedToken *current_token(void) {
    size_t offset=(size_t)(cursor-source);
    size_t low=0, high=token_count;
    while(low<high) {
        size_t mid=low+(high-low)/2;
        if(tokens[mid].start<offset) low=mid+1;
        else high=mid;
    }
    if(low==token_count || (low && tokens[low-1].end>offset))
        error("解析位置不在記號邊界");
    return &tokens[low];
}

static size_t token_number(const char **row,char separator) {
    const char *p=*row;
    if(!digit(*p)) error("記號欄位需要十進位數字");
    size_t value=0;
    while(digit(*p)) {
        unsigned d=(unsigned)(*p++-'0');
        if(value>(SIZE_MAX-d)/10) error("記號數值溢位");
        value=value*10+d;
    }
    if(*p!=separator) error("記號列格式錯誤");
    *row=p+1;
    return value;
}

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

static void read_tokens(const char *rows) {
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
}
