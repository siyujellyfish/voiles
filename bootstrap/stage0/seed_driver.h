static char *load(const char *path) {
    FILE *f=fopen(path,"rb");
    if(!f) { perror(path); exit(1); }
    if(fseek(f,0,SEEK_END)) {perror(path); exit(1);}
    long size=ftell(f);
    if(size<0 || (uintmax_t)size>=SIZE_MAX || fseek(f,0,SEEK_SET)) {perror(path); exit(1);}
    char *data=malloc((size_t)size+1);
    if(!data || fread(data,1,(size_t)size,f)!=(size_t)size || fclose(f)) {perror(path); exit(1);}
    if(memchr(data,0,(size_t)size)) {fprintf(stderr,"%s: 來源含 NUL\n",path); exit(1);}
    data[size]=0; return data;
}
#include "module_entry.h"

/* Export the same named two-field ABI used by the later numeric kernel. */
static void digit_exports(void) {
    const char *operations[]={"binary","octal","decimal","hexadecimal"};
    for(size_t i=0;i<4;i++) {
        Span n={operations[i],strlen(operations[i])};
        size_t j=0;
        while(j<unary_functions.count && !same(unary_functions.items[j],n)) ++j;
        if(j==unary_functions.count || contains(&seed_bool_functions,n)) error("缺少整數累加函式");
        SeedRecord *r=record_type(parameter_types.items[j]);
        if(!r || r->fields.count!=2) error("數字核心需要兩個整數欄位");
        size_t value=field_index(r,(Span){"value",5}), digit=field_index(r,(Span){"digit",5});
        fprintf(out,"int64_t seed_digit_%s(int64_t value,int64_t digit) { SeedMachine s={0}; "
                    "return v_%s(&s,0,(SeedRecord%zu){.f%zu=value,.f%zu=digit}); }\n",
                    operations[i],operations[i],(size_t)(r-records),value,digit);
    }
}
int main(int argc,char **argv) {
#ifdef VOILES_SEED_NATIVE_BUILD
#ifdef VOILES_VERSION
    if(argc==2 && !strcmp(argv[1],"--version")) {
        puts("voiles " VOILES_VERSION);
        return 0;
    }
#endif
    if(argc==2 && !strcmp(argv[1],"--help")) {
        puts("voiles 種子子集：check <入口.voil> | run <入口.voil> [-- 引數…] | test [目錄]\n"
             "build|pack <入口.voil> -o <執行檔> | emit-c|emit-rust <來源.voil> [--tokens 記號檔]");
        return 0;
    }
    if(argc>=3 && !strcmp(argv[1],"run") && (argc==3 || !strcmp(argv[3],"--")))
        return native_command(argv[2],NULL,RUN,argc==3 ? NULL : argv+4);
    if((argc==2 || argc==3) && !strcmp(argv[1],"test")) {
        char *path=join_path(argc==2 ? "." : argv[2],"test.voil");
        if(!path) {perror("malloc");return 1;}
        int result=native_command(path,NULL,TEST,NULL);
        free(path);
        return result;
    }
    if(argc==5 && (!strcmp(argv[1],"build") || !strcmp(argv[1],"pack")) && !strcmp(argv[3],"-o"))
        return native_command(argv[2],argv[4],!strcmp(argv[1],"pack") ? PACK : BUILD,NULL);
#endif
    int single=argc==2 && argv[1][0]!='-';
    int check=single || (argc==3 && !strcmp(argv[1],"check"));
    const char *input=single ? argv[1] : (argc>=3 ? argv[2] : NULL);
    if(check) {
        const char *ext=strrchr(input,'.');
        if(!ext || strcmp(ext,".voil")) { fputs("入口必須使用 .voil 副檔名\n",stderr); return 2; }
    }
    int supplied=argc==5 && !strcmp(argv[3],"--tokens");
    int digits=argc>=3 && !strcmp(argv[1],"emit-digits-c");
    if((argc!=3 && !supplied && !single) || (!check && !digits && strcmp(argv[1],"emit-c") && strcmp(argv[1],"emit-rust"))) {
        fputs("用法：voiles-seed emit-c|emit-rust 檔案.voil [--tokens 精簡記號檔]\n",stderr); return 2;
    }
    file=input; char *data=load(file); source=cursor=data;
    if(supplied) {
        char *rows=load(argv[4]);
        read_tokens(rows);
        free(rows);
        const char *saved=cursor;
        if(take("import") && !at("host")) error("記號輸入限單一來源");
        cursor=saved;
    }
    rust=!strcmp(argv[1],"emit-rust");
    out=tmpfile(); if(!out) {perror("tmpfile");return 1;}
    int entry=!rust && !digits && parse_imported_entry();
    if(!entry) parse_program();
    for(size_t i=0;i<awaited_calls.count;i++)
        if(!contains(&async_functions,awaited_calls.items[i])) error("等待需要 async 函式");
    for(size_t i=0;i<immediate_calls.count;i++)
        if(contains(&async_functions,immediate_calls.items[i])) error("async 呼叫需要直接等待");
    free(async_functions.items); free(awaited_calls.items); free(immediate_calls.items);
    for(size_t i=0;i<seed_bool_calls.count;i++)
        if(!contains(&seed_bool_functions,seed_bool_calls.items[i])) error("呼叫需要 bool 返回函式");
    for(size_t i=0;i<calls.count;i++)
        if(contains(&seed_bool_functions,calls.items[i])) error("呼叫需要 int 返回函式");
    free(seed_bool_calls.items); free(seed_bool_functions.items);
    for(size_t i=0;i<unary_calls.count;i++) {
        size_t j=0;
        while(j<unary_functions.count && !same(unary_functions.items[j],unary_calls.items[i])) ++j;
        if(j==unary_functions.count) error("實參數量不符");
        Span expected=parameter_types.items[j], actual=argument_types.items[i];
        if(expected.n!=actual.n || (expected.n && !same(expected,actual))) error("實參型別不符");
    }
    for(size_t i=0;i<calls.count;i++) if(contains(&decimal_functions,calls.items[i])) error("需要 float 呼叫位置");
    for(size_t i=0;i<nullary_calls.count;i++)
        if(contains(&unary_functions,nullary_calls.items[i])) error("實參數量不符");
    int module=list_functions.count && !contains(&functions,(Span){"main",4});
    if(!module && !contains(&functions,(Span){"main",4})) error("缺少 main");
    for(size_t i=0;i<list_functions.count;i++) if(contains(&calls,list_functions.items[i])) error("清單函式不可當作整數呼叫");
    for(size_t i=0;i<calls.count;i++)
        if(!contains(&functions,calls.items[i])) error("呼叫未宣告函式");
    if(digits) {
        if(host_imported) error("數字核心不可依賴 host");
        digit_exports();
    }
    if(check && (module || host_imported)) error("需要可執行的一般入口");
    if(fflush(out) || fseek(out,0,SEEK_SET)) error("無法完成種子輸出");
    if(!check && !rust) {
        if(!host_imported && !digits) {
            fputs("#define SEED_SITE \"",stdout);
            for(const unsigned char *p=(const unsigned char *)file;*p;p++) printf("\\%03o",*p);
            puts("\"");
        }
        puts("#include \"seed_runtime.h\"");
        if(uses_decimal || uses_text) {
            puts("#include <inttypes.h>");
            puts("static void fail(const char *site,const char *reason) { fprintf(stderr, \"%s: %s\\n\",site,reason); exit(1); }");
            puts("#define raise_fault(site,kind) (fail(SEED_SITE,\"運算失敗\"),INT64_C(0))");
            puts("#include \"native_decimal.c\"");
            if(uses_text) {
                puts("static const char *fault_site;");
                puts("#include \"seed_tables.h\"");
                puts("#include \"native_text.c\"");
            }
            puts("#undef raise_fault");
        }
        emit_record_types(stdout);
        for(size_t i=0;i<functions.count;i++) {
            if(contains(&list_functions,functions.items[i])) continue;
            fputs("static int64_t v_",stdout);
            fwrite(functions.items[i].p,1,functions.items[i].n,stdout);
            fputs("(SeedMachine *, unsigned",stdout);
            if(contains(&decimal_functions,functions.items[i])) fputs(", int64_t, int64_t",stdout);
            for(size_t j=0;j<unary_functions.count;j++) if(same(unary_functions.items[j],functions.items[i])) {
                SeedRecord *r=record_type(parameter_types.items[j]);
                if(r) printf(", SeedRecord%zu",(size_t)(r-records)); else fputs(", int64_t",stdout);
                break;
            }
            puts(");");
        }
    }
    char buf[8192]; size_t n;
    while(!check && (n=fread(buf,1,sizeof buf,out))) if(fwrite(buf,1,n,stdout)!=n) error("無法寫入輸出");
    if(ferror(out)) error("無法讀取種子產物");
    if(!check && !rust) {
        if(host_imported) puts("int64_t voiles_seed_entry(SeedMachine *s) { return v_main(s,0); }");
        else if(digits) puts("int64_t voiles_digits_main(SeedMachine *s) { return v_main(s,0); }");
        else if(!entry && !module && uses_text)
            puts("int main(int argc,char **argv) { arg_count=argc-1; arg_values=argv+1; SeedMachine s={0}; return seed_result(v_main(&s,0)); }");
        else if(!entry && !module) puts("int main(void) { SeedMachine s={0}; return seed_result(v_main(&s,0)); }");
    }
    int failed=fflush(stdout)!=0;
    release_record_types();
    free(mutable_slots.items);
    free(text_locals.items); free(moved_text.items);
    free(decimal_functions.items); free(decimal_locals.items);
    free(tokens); free(module_data); free(list_results.items); free(list_flags);
    free(list_functions.items); free(writable_ints.items);
    free(unary_functions.items); free(unary_calls.items); free(nullary_calls.items);
    fclose(out); free(bool_vars.items); free(bool_consts.items); free(locals.items); free(calls.items); free(functions.items); free(data);
    return failed;
}
