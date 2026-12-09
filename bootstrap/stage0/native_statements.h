/* Bindings are identified by declaration, so a later block can reuse a name. */
static int writable_slot(size_t index) {
    for(size_t i=0;i<mutable_slots.count;i++)
        if(mutable_slots.items[i].p==locals.items[index].p) return 1;
    return 0;
}

static int at_native_statement(void) {
    if(rust) return 0;
    if(at("for") || at("while")) return 1;
    Span n=peek_word();
    if(!contains(&locals,n)) return 0;
    const char *saved=cursor;
    cursor=n.p+n.n;
    int found=at("[") || (at("=") && !at("=="));
    cursor=saved;
    return found;
}

static void native_assignment(void) {
    Span n=name();
    size_t id=local_index(n);
    if(!writable_slot(id)) error("賦值需要可變名稱");
    if(text_name(n)) {
        if(at("[")) {
            text_id(n);
            fprintf(out,"{ int64_t position=");
            text_index(); expect("=");
            fputs("; AUTO_TEXT rhs=",out);
            if(at("\"")) text_literal(0);
            else fprintf(out,"retain(local_%zu)",text_id(name()));
            fprintf(out,"; AUTO_TEXT replaced=replace_text(&local_%zu,position,rhs,SEED_SITE); (void)replaced; }\n",id);
        } else {
            expect("=");
            fputs("{ AUTO_TEXT rhs=",out);
            if(at("\"")) text_literal(0);
            else {
                size_t other=text_id(name());
                fprintf(out,"grapheme(local_%zu,",other);
                text_index();
                fputs(",SEED_SITE)",out);
            }
            fprintf(out,"; store(&local_%zu,take(&rhs)); }\n",id);
        }
    } else if(decimal_name(n)) {
        expect("=");
        fprintf(out,"local_%zu=",id);
        decimal_expression();
        fputs(";\n",out);
    } else {
        expect("=");
        fputs("{\n",out);
        native_sum(0);
        fprintf(out,"local_%zu=operand_0; }\n",id);
    }
}

static void native_simple(void);
static void native_loop(void) {
    if(nesting>=191) error("迴圈巢狀過深");
    size_t base=locals.count;
    size_t previous_moves=moved_text.count;
    if(take("for")) {
        Span index=name();
        if(contains(&locals,index) || bool_name(index)) error("重複索引名稱");
        expect("in");
        fputs("{ int64_t first,limit; {\n",out);
        native_sum(0); expect("..");
        fputs("first=operand_0; } {\n",out);
        native_sum(0);
        fprintf(out,"limit=operand_0; } for(int64_t local_%zu=first;local_%zu<limit;++local_%zu){\n",base,base,base);
        append(&locals,index);
    } else {
        expect("while"); expect("(");
        fputs("{ for(;;) {\n",out);
        boolean_expression(); expect(")");
        fputs("if(!(done || part)) break;\n",out);
    }
    fputs("seed_enter(s,depth);\n",out);
    begin_body();
    while(!at("}")) {
        if(at("return") && !seed_returns_bool && !decimal_result) {
            expect("return");
            fputs("{\n",out); native_sum(0); fputs("return operand_0; }\n",out);
            break;
        }
        if(at("var") || at("const") || at_bool_binding() || at_native_statement()) native_simple();
        else error("種子迴圈不支援此陳述");
    }
    if(moved_text.count!=previous_moves || moved_records.count!=scope_base[nesting-1].moves)
        error("迴圈不允許跨迭代移交");
    end_body();
    locals.count=base;
    fputs("} }\n",out);
}

static void native_simple(void) {
    if(at("while") || at("for")) native_loop();
    else if(at_text_binding()) text_binding();
    else if(at_decimal_binding()) decimal_binding();
    else if(at_record_binding()) record_binding();
    else if(at_bool_binding()) bool_binding();
    else if(at("var") || at("const")) {
        begin_local();
        native_sum(0);
        fputs("int64_t init=operand_0;\n",out);
        end_local();
    } else native_assignment();
}
