static Names text_locals, moved_text;
static int uses_text;
static Names shared_text, aliases, owners, invalid_aliases;
static int writable_slot(size_t index);
static unsigned loop_depth;
static int loop_continues[192];
static Names multi_parameters, text_results, parameters, consuming, read_calls, named_arguments;
static int text_result;
static inline void scalar_call(Span target,int boolean);
static unsigned result_depth;

static int declaration_in(const Names *names,Span n) {
    for(size_t i=0;i<names->count;i++) if(names->items[i].p==n.p) return 1;
    return 0;
}

static size_t owner_slot(size_t id) {
    for(size_t i=0;i<aliases.count;i++)
        if(aliases.items[i].p==locals.items[id].p) return local_index(owners.items[i]);
    return id;
}

static void invalidate_borrows(size_t id) {
    for(size_t i=0;i<aliases.count;i++) {
        if(owners.items[i].p!=locals.items[id].p ||
           !declaration_in(&locals,aliases.items[i]) ||
           declaration_in(&invalid_aliases,aliases.items[i])) continue;
        append(&invalid_aliases,aliases.items[i]);
    }
}

static void transfer_text(size_t id) {
    if(owner_slot(id)!=id || id<shared_text.count) error("不可移交借用或共享字串");
    if(declaration_in(&parameters,locals.items[id]) || declaration_in(&multi_parameters,locals.items[id]))
        append(&consuming,functions.items[functions.count-1]);
    invalidate_borrows(id);
    append(&moved_text,locals.items[id]);
    fprintf(out,"take(&local_%zu)",id);
}

static int text_name(Span n) {
    for(size_t i=0;i<locals.count;i++)
        if(same(locals.items[i],n))
            for(size_t j=0;j<text_locals.count;j++)
                if(text_locals.items[j].p==locals.items[i].p) return 1;
    return 0;
}

static size_t text_id(Span n) {
    size_t id=local_index(n);
    if(!text_name(n)) error("需要字串");
    for(size_t i=0;i<moved_text.count;i++)
        if(moved_text.items[i].p==locals.items[id].p) error("字串已移交");
    if(declaration_in(&invalid_aliases,locals.items[id])) error("借用已失效");
    return owner_slot(id);
}

static void text_index(void) {
    expect("[");
    if(take("-")) fputs("-",out);
    space();
    if(digit(*cursor)) integer_literal();
    else {
        Span n=name();
        require_initialized(n);
        if(text_name(n) || decimal_name(n) || optional_int_name(n) || collection_kind(n) || local_record_type(locals.items[local_index(n)]).n)
            error("索引需要 int");
        fprintf(out,"local_%zu",local_index(n));
    }
    expect("]");
}

static void text_byte(Span n) {
    fprintf(out,"byte_at(local_%zu,",text_id(n));
    text_index();
    fputs(",",out);
    text_index();
    fputs(",SEED_SITE)",out);
}

static int at_text_binding(void) {
    if(rust) return 0;
    const char *saved=cursor;
    int found=0;
    if(take("var") || take("const")) {
        (void)name();
        found=take(":") && at("str");
    }
    cursor=saved;
    return found;
}

static void native_sum(unsigned depth);

static void interpolation(void) {
    Span n=peek_word();
    if(text_name(n)) {
        size_t id=text_id(name());
        if(take(":")) expect("s");
        fprintf(out,"append(&buf,local_%zu->data,local_%zu->size,SEED_SITE);\n",id,id);
    } else if(bool_name(n)) {
        fputs("if(",out); emit_bool_value();
        fputs(") append(&buf,\"true\",4,SEED_SITE); else append(&buf,\"false\",5,SEED_SITE);\n",out);
    } else if(decimal_operand()) {
        fputs("format_decimal(&buf,",out);
        decimal_expression();
        int places=-1;
        if(take(":")) {
            expect(".");
            if(!digit(*cursor)) error("缺少小數位數");
            places=0;
            while(digit(*cursor)) {
                places=places*10+(*cursor++-'0');
                if(places>16) error("小數位數超出範圍");
            }
            expect("f");
        }
        fprintf(out,",%d,SEED_SITE);\n",places);
    } else {
        fputs("{\n",out);
        native_sum(0);
        int hex=0;
        if(take(":")) {
            hex=take("x");
            if(!hex) expect("d");
        }
        fprintf(out,"format_int(&buf,operand_0,%d,SEED_SITE); }\n",hex);
    }
    expect("}");
}

static void text_literal(int formatted) {
    expect("\"");
    fputs("({ Builder buf __attribute__((cleanup(drop_builder)))={0};\n",out);
    while(*cursor && *cursor!='"') {
        unsigned char c=(unsigned char)*cursor++;
        if(c=='\n' || c=='\r') error("字串不可跨行");
        if(formatted && (c=='{' || c=='}')) {
            if(*cursor==c) ++cursor;
            else if(c=='{') { interpolation(); continue; }
            else error("未配對的右大括號");
        } else if(c=='\\') {
            const char *escapes="nrt0\\\"";
            const char *match=*cursor ? strchr(escapes,*cursor) : NULL;
            if(!match) error("不支援的字串跳脫");
            c=(unsigned char)"\n\r\t\0\\\""[match-escapes];
            ++cursor;
        }
        fprintf(out,"append(&buf,\"\\%03o\",1,SEED_SITE);\n",c);
    }
    expect("\"");
    fputs("finish(&buf,SEED_SITE); })",out);
}

static void text_expression(void) {
    if(++result_depth>128) error("字串運算過深");
    if(at("\"")) text_literal(0);
    else if(at("f") && peek_word().p[1]=='"') { expect("f"); text_literal(1); }
    else {
        Span origin=name();
        if(at("(")) {
            if(!contains(&text_results,origin)) error("需要已宣告的字串函式");
            scalar_call(origin,0);
        } else {
            size_t id=text_id(origin);
            if(take(".")) {
                expect("move"); expect("("); expect(")");
                transfer_text(local_index(origin));
            } else {
                fputs("({ int64_t pos=",out);
                text_index();
                if(take("=")) {
                    if(!writable_slot(local_index(origin))) error("需要可變字串");
                    if(id==local_index(origin)) invalidate_borrows(id);
                    fputs("; AUTO_TEXT replacement=",out);
                    text_expression();
                    fprintf(out,"; replace_text(&local_%zu,pos,replacement,SEED_SITE); })",id);
                } else fprintf(out,"; grapheme(local_%zu,pos,SEED_SITE); })",id);
            }
        }
    }
    --result_depth;
}

static int at_borrow(void) {
    const char *saved=cursor;
    Span n=peek_word();
    if(!n.n) return 0;
    cursor=n.p+n.n;
    int found=take(".") && at("borrow");
    cursor=saved;
    return found;
}

static void text_binding(void) {
    int mutable=take("var");
    if(!mutable) expect("const");
    Span n=name();
    if(contains(&locals,n) || bool_name(n)) error("重複區域名稱");
    expect(":"); expect("str"); expect("=");
    if(mutable) append(&mutable_slots,n);
    uses_text=1;
    fprintf(out,"AUTO_TEXT local_%zu=",locals.count);
    if(take("arg")) {
        expect("("); fputs("argument(",out); integer_literal(); expect(")");
        fputs(",SEED_SITE)",out);
    } else if(take("read_utf8")) {
        expect("("); size_t id=text_id(name()); expect(")");
        fprintf(out,"read_text(local_%zu,SEED_SITE)",id);
    } else if(at("\"") || at("f") || at("t")) {
        int formatted=take("f");
        if(!formatted && take("t")) {
            if(mutable) error("模板結果需要 const");
            formatted=1;
        }
        text_literal(formatted);
    } else if(at_borrow()) {
        Span origin=name();
        size_t id=text_id(origin);
        expect("."); expect("borrow"); expect("("); expect(")");
        if(id!=local_index(origin) || (mutable && !writable_slot(id)))
            error("借用來源不可變或已是借用");
        for(size_t i=0;i<aliases.count;i++) {
            if(owners.items[i].p==locals.items[id].p && declaration_in(&locals,aliases.items[i]) &&
               !declaration_in(&invalid_aliases,aliases.items[i]) &&
               (mutable || writable_slot(local_index(aliases.items[i]))))
                error("字串借用衝突");
        }
        append(&aliases,n);
        append(&owners,locals.items[id]);
        fputs("NULL",out);
    } else text_expression();
    fputs(";\n",out);
    append(&locals,n); append(&text_locals,n);
}
