/* Scalar loops cannot transfer a record across a back edge. */
static int scalar_statement_start(void) {
    return !rust && (at("for") || at("while") || contains(&locals,peek_word()));
}
static void scalar_statement(unsigned depth);
static void loop_block(unsigned depth) {
    if(depth>=128) error("迴圈區塊過深");
    begin_body();
    fputs("{\n",out);
    while(!at("}")) {
        if(take("break")) fputs("break;\n",out);
        else if(take("continue")) fputs("continue;\n",out);
        else if(take("if")) {
            expect("(");
            fputs("{\n",out);
            boolean_expression();
            expect(")");
            fputs("if(done || part) ",out);
            loop_block(depth+1);
            if(take("else")) {
                fputs("else ",out);
                loop_block(depth+1);
            }
            fputs("}\n",out);
        } else if(at_bool_binding()) bool_binding();
        else if(at("var") || at("const")) {
            begin_local();
            native_sum(0);
            fputs("int64_t init=operand_0;\n",out);
            end_local();
        } else scalar_statement(depth+1);
    }
    fputs("}\n",out);
    end_body();
}
static void scalar_statement(unsigned depth) {
    if(take("while")) {
        ++loop_depth;
        expect("(");
        fputs("for(;;) {\nseed_enter(s,depth);\n",out);
        boolean_expression();
        expect(")");
        fputs("if(!(done || part)) break;\n",out);
        loop_block(depth);
        fputs("}\n",out);
        --loop_depth;
    } else if(take("for")) {
        ++loop_depth;
        Span index=name();
        if(bool_name(index) || contains(&locals,index)) error("重複迴圈名稱");
        expect("in");
        fputs("{ int64_t lower, upper; {\n",out);
        native_sum(0);
        expect("..");
        fputs("lower=operand_0; } {\n",out);
        native_sum(0);
        size_t slot=locals.count;
        fprintf(out,"upper=operand_0; } for(int64_t local_%zu=lower; local_%zu<upper; ++local_%zu) {\n"
                    "seed_enter(s,depth);\n",slot,slot,slot);
        append(&locals,index);
        loop_block(depth);
        locals.count=slot;
        fputs("} }\n",out);
        --loop_depth;
    } else {
        Span n=name();
        size_t slot=local_index(n);
        if(!contains(&scalar_vars,n)) error("需要可變整數");
        expect("=");
        fputs("{\n",out);
        native_sum(0);
        fprintf(out,"local_%zu=operand_0; }\n",slot);
    }
}
static void simple_statement(void) {
    if(scalar_statement_start()) scalar_statement(0);
    else if(at_record_binding()) record_binding();
    else bool_binding();
}
