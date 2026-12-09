static Names text_locals, moved_text;
static int uses_text;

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
    return id;
}

static void text_index(void) {
    expect("[");
    if(take("-")) fputs("-",out);
    space();
    if(digit(*cursor)) integer_literal();
    else {
        Span n=name();
        if(text_name(n) || decimal_name(n) || local_record_type(locals.items[local_index(n)]).n)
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
    } else {
        size_t id=text_id(name());
        if(at("[")) {
            fprintf(out,"grapheme(local_%zu,",id);
            text_index();
            fputs(",SEED_SITE)",out);
        } else {
            expect("."); expect("move"); expect("("); expect(")");
            append(&moved_text,locals.items[id]);
            fprintf(out,"take(&local_%zu)",id);
        }
    }
    fputs(";\n",out);
    append(&locals,n); append(&text_locals,n);
}
