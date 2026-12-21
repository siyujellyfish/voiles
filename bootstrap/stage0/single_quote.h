/* 跳脫可以出現在未閉合字串內。分表保留其來源順序，與起始引號分開合併。 */
typedef struct {
    DelimiterScan *scan;
    const char *escape;
    size_t budget;
    int unicode, whitespace, digits;
} SingleQuote;

/* Rust char::is_whitespace 對應的 Unicode White_Space，換行由外層先處理。 */
static int escape_space(const unsigned char *p) {
    if(*p<128) return *p==' ' || (*p>=9 && *p<=13);
    if(*p==0xc2) return p[1]==0x85 || p[1]==0xa0;
    if(*p==0xe1 && p[1]==0x9a) return p[2]==0x80;
    if(*p==0xe2 && p[1]==0x80)
        return (p[2]>=0x80 && p[2]<=0x8a) || p[2]==0xa8 || p[2]==0xa9 || p[2]==0xaf;
    if(*p==0xe2 && p[1]==0x81) return p[2]==0x9f;
    return *p==0xe3 && p[1]==0x80 && p[2]==0x80;
}

static int64_t single_quote_host(void *context,const char *op,const char *key) {
    SingleQuote *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return 21;
    if(!strcmp(key,"quote_next")) {
        if(!q->budget) return 0;
        --q->budget;
        return 1;
    }
    if(!strcmp(key,"quote_byte")) return (unsigned char)*cursor;
    if(!strcmp(key,"unicode")) return q->unicode;
    if(!strcmp(key,"whitespace")) return q->whitespace;
    if(!strcmp(key,"digits")) return q->digits;
    if(!strcmp(key,"escape")) q->escape=cursor++;
    else if(!strcmp(key,"advance")) { if(!*cursor) abort(); ++cursor; }
    else if(!strcmp(key,"begin_unicode")) {
        ++cursor;
        q->unicode=1;
        q->digits=q->whitespace=0;
    } else if(!strcmp(key,"count_unicode")) {
        if(escape_space((const unsigned char *)cursor)) q->whitespace=1;
        if(q->digits<7 && strchr("0123456789abcdefABCDEF",*cursor)) ++q->digits;
        ++cursor;
    } else if(!strcmp(key,"end_unicode")) { ++cursor; q->unicode=0; }
    else {
        DelimiterScan *d=q->scan;
        struct EscapeIssue issue={.site=q->escape};
        if(!strcmp(key,"unknown")) { issue.message="字串含未知跳脫序列"; issue.lexical=1; }
        else if(!strcmp(key,"incomplete")) issue.message="字串跳脫不完整";
        else if(!strcmp(key,"spaces")) issue.message="Unicode 跳脫內不允許空白";
        else if(!strcmp(key,"long")) issue.message="Unicode 跳脫最多六位十六進位數字";
        else if(!strcmp(key,"no_open")) issue.message="Unicode 跳脫缺少左大括號";
        else if(!strcmp(key,"no_close")) issue.message="Unicode 跳脫缺少右大括號";
        else abort();
        d->escapes=seed_reserve(d->escapes,&d->issue_capacity,d->issue_count,sizeof *d->escapes);
        d->escapes[d->issue_count++]=issue;
    }
    return 0;
}

static int scan_public_quote(DelimiterScan *scan) {
    SingleQuote q={.scan=scan};
    SeedMachine machine={.context=&q,.host=single_quote_host};
    ++cursor;
    int64_t result=run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&cursor,0,0);
    if(result==2) return 0;
    if(result!=1 || *cursor!='"') abort();
    ++cursor;
    return 1;
}

static int next_encoding(const DelimiterScan *q) {
    return q->k<q->encoding.count &&
        (q->l==q->issue_count || q->encoding.items[q->k].p<q->escapes[q->l].site);
}

static int special_first(const DelimiterScan *q) {
    if(q->k==q->encoding.count && q->l==q->issue_count) return 0;
    const char *site=next_encoding(q) ? q->encoding.items[q->k].p : q->escapes[q->l].site;
    return (q->i==q->open.count || site<q->open.items[q->i].p)
        && (q->j==q->errors.count || site<q->errors.items[q->j].p);
}

static void report_special(DelimiterScan *q) {
    if(next_encoding(q)) {
        q->item=q->encoding.items[q->k++];
        delimiter_message(q,q->item.n==3 ? "來源包含首版不接受的 U+FFFD 字元" : "來源包含非法 UTF-8 位元組",1);
    } else {
        if(q->l>=q->issue_count) abort();
        struct EscapeIssue issue=q->escapes[q->l++];
        q->item=(Span){issue.site,1};
        delimiter_message(q,issue.message,issue.lexical);
    }
}
