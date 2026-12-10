/* Emit each operand in a separate statement to preserve source evaluation
   order even when it calls a host operation with side effects. */
static void native_sum(unsigned depth);

/* Keep the fault site on the operator, not on the entry file or the last
   nested argument. Host bootstrapping deliberately retains its old ABI. */
static void emit_arithmetic_site(const char *position) {
    if(host_imported) return;
    size_t line=1,column=1;
    for(const char *p=source;p<position;++p) {
        if(*p=='\r' || *p=='\n') {
            if(*p=='\r' && p+1<position && p[1]=='\n') ++p;
            ++line; column=1;
        } else ++column;
    }
    const char *base=strrchr(file,'/');
    fputs("seed_site=\"",out);
    for(const unsigned char *p=(const unsigned char *)(base ? base+1 : file);*p;++p)
        fprintf(out,"\\%03o",*p);
    fprintf(out,":%zu:%zu\";\n",line,column);
}

static void native_factor(unsigned depth) {
    if(depth>=128) error("整數運算巢狀過深");
    space(); const char *position=cursor;
    if(take("-")) {
        if(take("9223372036854775808")) {
            if(at("**")) error("冪次底數超出整數上限");
            fprintf(out,"int64_t operand_%u = INT64_MIN;\n",depth);
        } else {
            native_factor(depth+1);
            emit_arithmetic_site(position);
            fprintf(out,"int64_t operand_%u = seed_sub(0,operand_%u);\n",depth,depth+1);
        }
        return;
    }
    if(take("(")) {
        native_sum(depth+1);
        expect(")");
        fprintf(out,"int64_t operand_%u = operand_%u;\n",depth,depth+1);
    } else {
        fprintf(out,"int64_t operand_%u = ",depth);
        atom();
        fputs(";\n",out);
    }
    space(); position=cursor;
    if(take("**")) {
        fputs("{\n",out);
        native_factor(depth+1);
        emit_arithmetic_site(position);
        fprintf(out,"operand_%u = seed_pow(operand_%u,operand_%u); }\n",depth,depth,depth+1);
    }
}

static void native_product(unsigned depth) {
    native_factor(depth);
    for(;;) {
        space(); const char *position=cursor;
        const char *op;
        if(take("*")) op="mul";
        else if(take("//")) op="floor_div";
        else if(take("/")) op="div";
        else if(take("%")) op="mod";
        else break;
        fputs("{\n",out);
        native_factor(depth+1);
        emit_arithmetic_site(position);
        fprintf(out,"operand_%u = seed_%s(operand_%u,operand_%u); }\n",
                depth,op,depth,depth+1);
    }
}

static void native_sum(unsigned depth) {
    native_product(depth);
    while(at("+") || at("-")) {
        space(); const char *position=cursor;
        int subtract=take("-");
        if(!subtract) expect("+");
        fputs("{\n",out);
        native_product(depth+1);
        emit_arithmetic_site(position);
        fprintf(out,"operand_%u = seed_%s(operand_%u,operand_%u); }\n",
                depth,subtract?"sub":"add",depth,depth+1);
    }
}
