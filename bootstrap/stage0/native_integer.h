/* Emit each operand in a separate statement to preserve source evaluation
   order even when it calls a host operation with side effects. */
static void native_sum(unsigned depth);

static void native_factor(unsigned depth) {
    if(depth>=128) error("整數運算巢狀過深");
    if(take("-")) {
        if(take("9223372036854775808")) {
            if(at("**")) error("冪次底數超出整數上限");
            fprintf(out,"int64_t operand_%u = INT64_MIN;\n",depth);
        } else {
            native_factor(depth+1);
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
    if(take("**")) {
        fputs("{\n",out);
        native_factor(depth+1);
        fprintf(out,"operand_%u = seed_pow(operand_%u,operand_%u); }\n",depth,depth,depth+1);
    }
}

static void native_product(unsigned depth) {
    native_factor(depth);
    for(;;) {
        const char *op;
        if(take("*")) op="mul";
        else if(take("//")) op="floor_div";
        else if(take("/")) op="div";
        else if(take("%")) op="mod";
        else break;
        fputs("{\n",out);
        native_factor(depth+1);
        fprintf(out,"operand_%u = seed_%s(operand_%u,operand_%u); }\n",
                depth,op,depth,depth+1);
    }
}

static void native_sum(unsigned depth) {
    native_product(depth);
    while(at("+") || at("-")) {
        int subtract=take("-");
        if(!subtract) expect("+");
        fputs("{\n",out);
        native_product(depth+1);
        fprintf(out,"operand_%u = seed_%s(operand_%u,operand_%u); }\n",
                depth,subtract?"sub":"add",depth,depth+1);
    }
}
