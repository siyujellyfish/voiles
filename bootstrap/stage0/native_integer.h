/* Emit each operand in a separate statement to preserve source evaluation
   order even when it calls a host operation with side effects. */
/* Emit only the basename so builds are independent of the checkout path.
   Octal escapes keep arbitrary filesystem bytes out of C syntax. */
static void arithmetic_location(const char *position) {
    static const char *previous_source, *previous_position;
    static size_t line,column;
    if(previous_source!=source || position<previous_position) {
        previous_source=previous_position=source;
        line=column=1;
    }
    for(const char *p=previous_position;p<position;p++) {
        if(*p=='\r' || *p=='\n') {
            if(*p=='\r' && p+1<position && p[1]=='\n') ++p;
            ++line; column=1;
        } else ++column;
    }
    previous_position=position;
    const char *base=strrchr(file,'/');
    fputs("seed_location=\"",out);
    for(const char *p=base ? base+1 : file;*p;p++) fprintf(out,"\\%03o",(unsigned char)*p);
    fprintf(out,":%zu:%zu: \";\n",line,column);
}

static void native_factor(unsigned depth) {
    if(depth>=128) error("整數運算巢狀過深");
    space();
    const char *position=cursor;
    if(take("-")) {
        if(take("9223372036854775808")) {
            if(at("**")) error("冪次底數超出整數上限");
            fprintf(out,"int64_t operand_%u = INT64_MIN;\n",depth);
        } else {
            native_factor(depth+1);
            arithmetic_location(position);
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
        arithmetic_location(position);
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
        arithmetic_location(position);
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
        arithmetic_location(position);
        fprintf(out,"operand_%u = seed_%s(operand_%u,operand_%u); }\n",
                depth,subtract?"sub":"add",depth,depth+1);
    }
}
