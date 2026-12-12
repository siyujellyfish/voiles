/* Emit each operand in a separate statement to preserve source evaluation
   order even when it calls a host operation with side effects. */
static void native_sum(unsigned depth);

/* Keep the fault site on the operator, not on the entry file or the last
   nested argument. Host bootstrapping deliberately retains its old ABI. */
static void emit_arithmetic_site(const char *position) {
    if(host_imported || public_cli) return;
    size_t line,column;
    voiles_position(source,position,&line,&column);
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
#ifdef VOILES_SEED_DIGITS
        if(public_cli && !tokens) {
            space();
            const char *saved=cursor;
            if(digit(*cursor) && public_integer_magnitude((uint64_t)INT64_MAX+1)==(uint64_t)INT64_MAX+1) {
                if(at("**")) error("冪次底數超出整數上限");
                fprintf(out,"int64_t operand_%u = INT64_MIN;\n",depth);
                return;
            }
            cursor=saved;
        }
#endif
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

/* Only the return production accepts a compound assignment. */
static int compound_return(void) {
    Span target=peek_word();
    if(host_imported || !target.n) return 0;
    const char *saved=cursor;
    cursor=target.p+target.n;
    space();
    const char *operation=cursor;
    if(!take("+=")) { cursor=saved; return 0; }
    diagnostic.role=VALUE_EFFECT;
    require_initialized(target);
    if(!reading_imported_entry && contains(&shared_ints,target) && !contains(&locals,target) && !bool_name(target)) {
        fputs("int64_t previous=shared_",out); write_span(target); fputs(";\n",out);
        native_sum(0); emit_arithmetic_site(operation);
        fputs("operand_0=seed_add(previous,operand_0); shared_",out); write_span(target);
        fputs("=operand_0;\n",out);
        return 1;
    }
    size_t slot=local_index(target);
    if(!writable_slot(slot) || text_name(target) || decimal_name(target) ||
       optional_int_name(target) || collection_kind(target) || local_record_type(locals.items[slot]).n)
        value_failure("加法賦值需要可變 int");
    fprintf(out,"int64_t previous=local_%zu;\n",slot);
    native_sum(0);
    emit_arithmetic_site(operation);
    fprintf(out,"local_%zu=seed_add(previous,operand_0); operand_0=local_%zu;\n",slot,slot);
    return 1;
}
