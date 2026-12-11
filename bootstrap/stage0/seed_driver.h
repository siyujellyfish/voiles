#include <errno.h>
static const char *import_file, *import_source, *import_site;
static const char *io_kind(int cause) {
    switch(cause) {
        case ENOENT: return "NotFound";
        case EACCES: case EPERM: return "PermissionDenied";
        case ENOTDIR: return "NotADirectory";
        case EISDIR: return "IsADirectory";
        default: return NULL;
    }
}
static char *load(const char *path) {
    FILE *f=fopen(path,"rb");
    if(!f) {
        const char *kind=io_kind(errno);
        if(import_file && public_cli) {
            size_t line,column;
            voiles_position(import_source,import_site,&line,&column);
            fprintf(stderr,"%s:%zu:%zu: 匯入失敗：",import_file,line,column);
        }
        if(!kind) perror(path);
        else if(single_source_io) fprintf(stderr,"檔案讀取錯誤（%s）：%s\n",path,kind);
        else fprintf(stderr,"%s: 檔案讀取錯誤（%s）\n",path,kind);
        exit(1);
    }
    if(fseek(f,0,SEEK_END)) {perror(path); exit(1);}
    long size=ftell(f);
    if(size<0 || (uintmax_t)size>=SIZE_MAX || fseek(f,0,SEEK_SET)) {perror(path); exit(1);}
    char *data=malloc((size_t)size+1);
    if(!data || fread(data,1,(size_t)size,f)!=(size_t)size || fclose(f)) {perror(path); exit(1);}
#ifdef VOILES_SOURCE_POSITION
    extern int voiles_check_encoding(const char *,const char *,size_t);
    if(single_source_io && !voiles_check_encoding(path,data,(size_t)size)) exit(1);
#endif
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
        if(!r || r->fields.count!=2 || !is(r->types.items[0],"int") || !is(r->types.items[1],"int")) error("數字核心需要兩個整數欄位");
        size_t value=field_index(r,(Span){"value",5}), digit=field_index(r,(Span){"digit",5});
        fprintf(out,"int64_t seed_digit_%s(int64_t value,int64_t digit) { SeedMachine s={0}; "
                    "return v_%s(&s,0,(SeedRecord%zu){.f%zu=value,.f%zu=digit}); }\n",
                    operations[i],operations[i],(size_t)(r-records),value,digit);
    }
}
int main(int argc,char **argv) {
public_cli=getenv("VOILES_PUBLIC_CLI")!=NULL;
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
    single_source_io=argc==3 && !strcmp(argv[1],"check-single");
    int single=argc==2 && argv[1][0]!='-';
    int check=single_source_io || single || (argc==3 && !strcmp(argv[1],"check"));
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
    if(single_source_io && (at("import") || at("struct") || at("share") || at("async"))) {
        space(); error("語法錯誤: 首版頂層只接受 fn、const、var 宣告");
    }
    int entry=!rust && !digits && parse_imported_entry();
    if(!entry && !rust) read_shared_integers();
    if(!entry && !rust && at("share")) {
        uses_text=1;
        while(take("share")) {
            Span n=name();
            if(contains(&shared_text,n)) error("重複共享字串");
            expect(":"); expect("str"); expect("=");
            size_t id=shared_text.count;
            fprintf(out,"static Text *local_%zu;\nstatic void init_%zu(void) {local_%zu=",id,id,id);
            text_literal(0);
            fputs(";}\n",out);
            append(&shared_text,n); append(&text_locals,n); append(&mutable_slots,n);
        }
    }
    if(!entry) {
        if(!digits) scan_scalar_signatures();
        parse_program();
    }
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
        if(!rust && named_arguments.items[i].n && !same(named_arguments.items[i],parameters.items[j]))
            error("未知具名參數");
        Span expected=parameter_types.items[j], actual=argument_types.items[i];
        if(expected.n!=actual.n || (expected.n && !same(expected,actual))) error("實參型別不符");
    }
    for(size_t i=0;i<read_calls.count;i++)
        if(contains(&consuming,read_calls.items[i])) error("需要明確移交字串");
    for(size_t i=0;i<calls.count;i++) if(contains(&decimal_functions,calls.items[i])) error("需要 float 呼叫位置");
    for(size_t i=0;i<nullary_calls.count;i++)
        if(contains(&unary_functions,nullary_calls.items[i]) || signature_of(nullary_calls.items[i])) error("實參數量不符");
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
        if(uses_os) puts("#define _POSIX_C_SOURCE 200809L");
        if(!host_imported && !digits) {
            fputs("#define SEED_SITE \"",stdout);
            for(const unsigned char *p=(const unsigned char *)file;*p;p++) printf("\\%03o",*p);
            puts("\"");
        }
        puts("#include \"seed_runtime.h\"");
        int public_runtime=public_cli && !host_imported && !digits;
        if(handler_count || public_runtime) puts("#include \"native_scalar.c\"");
        if(handler_count) {
            puts("#define PROPAGATE return 0");
            puts("#define SEED_CHECK(expr) ({ __auto_type checked=(expr); if(fault_site) { PROPAGATE; } checked; })");
        } else if(public_runtime) {
            puts("#define SEED_CHECK(expr) ({ __auto_type checked=(expr); if(fault_site) fail(fault_site,fault_message()); checked; })");
        } else if(!host_imported) puts("#define SEED_CHECK(expr) (expr)");
        if(uses_decimal || uses_text) {
            puts("#include <inttypes.h>");
            if(!handler_count && !public_runtime) puts("static void fail(const char *site,const char *reason) { fprintf(stderr, \"%s: %s\\n\",site,reason); exit(1); }");
            if(public_runtime && !handler_count) puts("#define raise_fault(site,kind) (fail((site),(kind)==CONVERSION ? \"整數轉換失敗\" : \"運算失敗\"),INT64_C(0))");
            else if(!handler_count) puts("#define raise_fault(site,kind) (fail(SEED_SITE,\"運算失敗\"),INT64_C(0))");
            puts("#include \"native_decimal.c\"");
            if(uses_text) {
                if(!handler_count && !public_runtime) puts("static const char *fault_site;");
                puts("#include \"seed_tables.h\"");
                puts("#include \"native_text.c\"");
                if(uses_os) puts("#include \"native_os.c\"");
                if(uses_nodes) puts("#include \"native_collection.c\"");
            }
            puts("#undef raise_fault");
        }
        if(handler_count || public_runtime) {
            const char *operations[]={"add","sub","mul","div","mod","floor_div","pow"};
            const char *symbols="+-*/%F^";
            for(size_t i=0;i<sizeof operations/sizeof operations[0];i++)
                printf("#define seed_%s(a,b) SEED_CHECK(arithmetic((a),'%c',(b),%s))\n",operations[i],symbols[i],public_runtime ? "SEED_SITE" : "seed_site");
        }
        if(handler_count) {
            puts("#define parse_int(a,b) SEED_CHECK(parse_int(a,b))");
            puts("#define byte_at(a,b,c,d) SEED_CHECK(byte_at(a,b,c,d))");
            puts("#define grapheme(a,b,c) SEED_CHECK(grapheme(a,b,c))");
            puts("#define replace_text(a,b,c,d) SEED_CHECK(replace_text(a,b,c,d))");
            puts("static int complete(int64_t v) { if(fault_site) fail(fault_site,fault_message()); return seed_result(v); }");
            puts("#define seed_result(v) complete(v)");
        }
        if(handler_count || public_runtime)
            puts("#define decimal_math(a,b,c,d) SEED_CHECK(decimal_math(a,b,c,SEED_SITE))");
        emit_record_types(stdout);
        for(size_t i=0;i<functions.count;i++) {
            if(contains(&list_functions,functions.items[i])) continue;
            SeedSignature *sig=signature_of(functions.items[i]);
            SeedRecord *factory_record=factory(functions.items[i]);
            if(factory_record) printf("static SeedRecord%zu v_",(size_t)(factory_record-records));
            else fputs(sig && node_signature_type(sig->result)?"static Node *v_":contains(&text_results,functions.items[i])?"static Text *v_":"static int64_t v_",stdout);
            fwrite(functions.items[i].p,1,functions.items[i].n,stdout);
            fputs("(SeedMachine *, unsigned",stdout);
            if(sig) for(size_t j=0;j<sig->types.count;j++)
                fputs(node_signature_type(sig->types.items[j])?", Node *":is(sig->types.items[j],"str")?", Text *":", int64_t",stdout);
            if(contains(&decimal_functions,functions.items[i])) fputs(", int64_t, int64_t",stdout);
            for(size_t j=0;j<unary_functions.count;j++) if(same(unary_functions.items[j],functions.items[i])) {
                SeedRecord *r=record_type(parameter_types.items[j]);
                if(is(parameter_types.items[j],"list[int]")) fputs(", Node *",stdout);
                else if(is(parameter_types.items[j],"str")) fputs(", Text *",stdout);
                else if(r) printf(", SeedRecord%zu",(size_t)(r-records)); else fputs(", int64_t",stdout);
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
        else if(!entry && !module && uses_text) {
            puts("int main(int argc,char **argv) { arg_count=argc-1; arg_values=argv+1; SeedMachine s={0};");
            for(size_t i=0;i<shared_text.count;i++) printf("init_%zu();\n",i);
            puts("int64_t value=v_main(&s,0);");
            for(size_t i=shared_text.count;i>0;i--) printf("release(&local_%zu);\n",i-1);
            puts("return seed_result(value); }");
        }
        else if(!entry && !module) puts("int main(void) { SeedMachine s={0}; return seed_result(v_main(&s,0)); }");
    }
    int failed=fflush(stdout)!=0;
    release_record_types();
    free(imported_symbols.items); free(imported_aliases.items);
    free(methods); free(mutable_slots.items); free(shared_ints.items); free(record_list_owners.items); free(record_list_types.items);
    for(size_t i=0;i<signature_count;i++) {
        free(signatures[i].names.items); free(signatures[i].types.items);
    }
    for(int kind=BOOL_LIST;kind<=STR_OPTIONAL_ALL_DICT;kind++) free(scalar_collections[kind].items);
    free(optional_ints.items); free(optional_integer_values.items); free(optional_boolean_values.items); free(optional_strings.items); free(optional_decimals.items);
    free(integer_lists.items); free(text_dicts.items); free(nested_lists.items); free(nested_dicts.items); free(borrowed_nodes.items); free(moved_nodes.items); free(selections.items);
    free(single_globals.items); free(single_booleans.items); free(single_mutable.items); free(single_pending.items);
    free(signatures); free(source_function_names.items); free(multi_parameters.items);
    free(text_results.items); free(parameters.items); free(consuming.items);
    free(read_calls.items); free(named_arguments.items);
    free(shared_text.items); free(aliases.items); free(owners.items); free(invalid_aliases.items); free(invalidations);
    free(text_locals.items); free(moved_text.items);
    free(decimal_functions.items); free(decimal_locals.items);
    free(tokens); free(module_data); free(list_results.items); free(list_flags);
    free(list_functions.items); free(writable_ints.items);
    free(unary_functions.items); free(unary_calls.items); free(nullary_calls.items);
    fclose(out); free(bool_vars.items); free(bool_consts.items); free(locals.items); free(calls.items); free(functions.items); free(data);
    return failed;
}
