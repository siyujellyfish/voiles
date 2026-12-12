/* Evaluate the discriminator once. An if-chain preserves surrounding loop targets. */
static int64_t case_integer(int initializer) {
    int negative=take("-");
    space();
    const char *literal=cursor;
    unsigned base=10;
    if(cursor[0]=='0' && cursor[1]=='x') { base=16; cursor+=2; }
    else if(cursor[0]=='0' && digit(cursor[1])) error("整數常值前導零");
    const char *start=cursor;
    uint64_t magnitude=0, limit=(uint64_t)INT64_MAX+negative;
    while(word(*cursor)) {
        char c=*cursor++;
        unsigned value=digit(c)?(unsigned)(c-'0'):c>='a' && c<='f'?(unsigned)(c-'a'+10):
                       c>='A' && c<='F'?(unsigned)(c-'A'+10):16;
        if(value>=base || magnitude>(limit-value)/base) {
            if(initializer && public_cli && !single_source_io && value<base) {
                cursor=literal; error("語法錯誤: 整數初值超出範圍");
            }
            value_failure("無效整數模式");
        }
        magnitude=magnitude*base+value;
    }
    if(cursor==start) error("模式需要整數常值");
    if(magnitude>(uint64_t)INT64_MAX) return INT64_MIN;
    return negative?-(int64_t)magnitude:(int64_t)magnitude;
}

static int native_match(void) {
    statement_site();
    DiagnosticSite match_site=diagnostic; match_site.role=VALUE_EFFECT;
    expect("match"); expect("(");
    fputs("{\n",out);
    int boolean=at("true") || at("false") || bool_name(peek_word());
    if(boolean) { boolean_expression(); fputs("int64_t subject=done || part;\n",out); }
    else { native_sum(0); fputs("int64_t subject=operand_0;\n",out); }
    expect(")"); expect("{");
    Names entry=copy_pending(), joined={0};
    int64_t *labels=NULL;
    size_t count=0;
    int wildcard=0, reachable=0;
    while(take("case")) {
        diagnostic=match_site;
        if(wildcard) error("萬用模式必須是最後一臂");
        if(count) fputs("else ",out);
        wildcard=take("_");
        if(!wildcard) {
            int64_t value=0;
            if(!boolean) value=case_integer(0);
            else if(take("true")) value=1;
            else expect("false");
            for(size_t i=0;i<count;i++) if(labels[i]==value) value_failure("重複模式");
            int64_t *more=realloc(labels,(count+1)*sizeof *more);
            if(!more) error("記憶體不足");
            labels=more; labels[count++]=value;
            if(value==INT64_MIN) fputs("if(subject==INT64_MIN)",out);
            else fprintf(out,"if(subject==INT64_C(%" PRId64 "))",value);
        }
        if(!at("{")) value_failure("{");
        fputs("{\n",out);
        if(!flow_block()) {
            reachable=1;
            for(size_t i=0;i<uninitialized.count;i++)
                if(!contains(&joined,uninitialized.items[i])) append(&joined,uninitialized.items[i]);
        }
        fputs("}\n",out);
        restore_pending(entry); entry=copy_pending();
    }
    if(!count && !wildcard) error("缺少模式");
    expect("}"); free(labels); free(entry.items);
    int exhaustive=wildcard || (boolean && count==2);
    merge_pending(joined,0,exhaustive);
    if(exhaustive && !reachable) fputs("__builtin_unreachable();\n",out);
    fputs("}\n",out);
    return exhaustive && !reachable;
}
