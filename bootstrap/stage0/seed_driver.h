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
int main(int argc,char **argv) {
#ifdef VOILES_SEED_NATIVE_BUILD
    if(argc==5 && (!strcmp(argv[1],"build") || !strcmp(argv[1],"pack")) && !strcmp(argv[3],"-o"))
        return native_build(argv[2],argv[4],!strcmp(argv[1],"pack"));
#endif
    if(argc!=3 || (strcmp(argv[1],"emit-c") && strcmp(argv[1],"emit-rust"))) {
        fputs("用法：voiles-seed emit-c|emit-rust 檔案.voil\n",stderr); return 2;
    }
    file=argv[2]; char *data=load(file); source=cursor=data;
    rust=!strcmp(argv[1],"emit-rust");
    out=tmpfile(); if(!out) {perror("tmpfile");return 1;}
    parse_program();
    for(size_t i=0;i<seed_bool_calls.count;i++)
        if(!contains(&seed_bool_functions,seed_bool_calls.items[i])) error("呼叫需要 bool 返回函式");
    for(size_t i=0;i<calls.count;i++)
        if(contains(&seed_bool_functions,calls.items[i])) error("呼叫需要 int 返回函式");
    free(seed_bool_calls.items); free(seed_bool_functions.items);
    for(size_t i=0;i<unary_calls.count;i++)
        if(!contains(&unary_functions,unary_calls.items[i])) error("實參數量不符");
    for(size_t i=0;i<nullary_calls.count;i++)
        if(contains(&unary_functions,nullary_calls.items[i])) error("實參數量不符");
    if(!contains(&functions,(Span){"main",4})) error("缺少 main");
    for(size_t i=0;i<calls.count;i++)
        if(!contains(&functions,calls.items[i])) error("呼叫未宣告函式");
    if(fflush(out) || fseek(out,0,SEEK_SET)) error("無法完成種子輸出");
    if(!rust) {
        puts("#include \"seed_runtime.h\"");
        for(size_t i=0;i<functions.count;i++) {
            fputs("static int64_t v_",stdout);
            fwrite(functions.items[i].p,1,functions.items[i].n,stdout);
            puts(contains(&unary_functions,functions.items[i]) ? "(SeedMachine *, unsigned, int64_t);" : "(SeedMachine *, unsigned);");
        }
    }
    char buf[8192]; size_t n;
    while((n=fread(buf,1,sizeof buf,out))) if(fwrite(buf,1,n,stdout)!=n) error("無法寫入輸出");
    if(ferror(out)) error("無法讀取種子產物");
    if(!rust) {
        if(host_imported) puts("int64_t voiles_seed_entry(SeedMachine *s) { return v_main(s,0); }");
        else puts("int main(void) { SeedMachine s={0}; return (uint8_t)v_main(&s,0); }");
    }
    int failed=fflush(stdout)!=0;
    free(unary_functions.items); free(unary_calls.items); free(nullary_calls.items);
    fclose(out); free(bool_vars.items); free(bool_consts.items); free(locals.items); free(calls.items); free(functions.items); free(data);
    return failed;
}
