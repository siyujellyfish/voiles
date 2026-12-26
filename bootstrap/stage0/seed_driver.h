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
#if defined(VOILES_SOURCE_POSITION) && defined(VOILES_DIAGNOSTIC) && defined(VOILES_SINGLE_FILE)
static Names encoding_errors;
static void collect_encoding(const char *site,int width) {
    append(&encoding_errors,(Span){site,(size_t)-width});
}
#endif
static char *load(const char *path) {
    FILE *f=fopen(path,"rb");
    if(!f) {
        const char *kind=io_kind(errno);
        if(import_file && program_diagnostics) {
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
#if defined(VOILES_DIAGNOSTIC) && defined(VOILES_SINGLE_FILE)
    extern int voiles_scan_encoding(const char *,const char *,size_t,void (*)(const char *,int));
    if(single_source_io) voiles_scan_encoding(path,data,(size_t)size,collect_encoding);
#else
    extern int voiles_check_encoding(const char *,const char *,size_t);
    if(single_source_io && !voiles_check_encoding(path,data,(size_t)size)) exit(1);
#endif
#endif
    if(memchr(data,0,(size_t)size)) {fprintf(stderr,"%s: 來源含 NUL\n",path); exit(1);}
    data[size]=0; return data;
}
#include "module_entry.h"
#include "signatures.h"

/* Export the same named two-field ABI used by the later numeric kernel. */
#ifdef VOILES_DIGIT_EXPORTS
#include "seed_machine.h"
extern int64_t voiles_digit_exports_entry(SeedMachine *);
typedef struct { Span name; SeedRecord *record; int found; } DigitExport;
static int64_t digit_export_host(void *context,const char *op,const char *key) {
    DigitExport *f=context;
    if(!strcmp(op,"digit_select")) {
        *f=(DigitExport){.name={key,strlen(key)}};
        size_t i=first_name_index(&unary_functions,f->name);
        if(i!=SIZE_MAX) {
            f->found=1;
            f->record=record_type(parameter_types.items[i]);
        }
        return 0;
    }
    if(!strcmp(op,"digit_write")) { fputs(key,out); return 0; }
    if(strcmp(op,"digit_fact")) abort();
    if(!strcmp(key,"found")) return f->found;
    if(!strcmp(key,"boolean")) return contains(&seed_bool_functions,f->name);
    SeedRecord *r=f->record;
    if(!strcmp(key,"fields")) return r?(int64_t)r->fields.count:0;
    if(!r || r->fields.count!=2) abort();
    if(!strcmp(key,"first_int")) return is(r->types.items[0],"int");
    if(!strcmp(key,"second_int")) return is(r->types.items[1],"int");
    if(!strcmp(key,"name")) write_span(f->name);
    else if(!strcmp(key,"id")) fprintf(out,"%zu",(size_t)(r-records));
    else if(!strcmp(key,"value") || !strcmp(key,"digit"))
        fprintf(out,"%zu",field_index(r,(Span){key,strlen(key)}));
    else abort();
    return 0;
}
static void digit_exports(void) {
    DigitExport frame={0};
    SeedMachine machine={.context=&frame,.host=digit_export_host};
    int result=(int)voiles_digit_exports_entry(&machine);
    if(result==-1) error("缺少整數累加函式");
    if(result==-2) error("數字核心需要兩個整數欄位");
}
#else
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
#endif
static void emit_source_site(void) {
    fputs("#define SEED_SITE \"",stdout);
    emit_site_path(stdout,file);
    puts("\"");
}

#ifndef VOILES_NATIVE_PRELUDE
static void emit_arithmetic_macros(int public_runtime) {
    const char *operations[]={"add","sub","mul","div","mod","floor_div","pow"};
    const char *symbols="+-*/%F^";
    for(size_t i=0;i<sizeof operations/sizeof operations[0];i++)
        printf("#define seed_%s(a,b) SEED_CHECK(arithmetic((a),'%c',(b),%s))\n",operations[i],symbols[i],public_runtime ? "SEED_SITE" : "seed_site");
}

#endif
static void emit_fault_macro(int public_runtime) {
    if(public_runtime) puts("#define raise_fault(site,kind) (fail((site),(kind)==CONVERSION ? \"整數轉換失敗\" : \"運算失敗\"),INT64_C(0))");
    else puts("#define raise_fault(site,kind) (fail(SEED_SITE,\"運算失敗\"),INT64_C(0))");
}

#if defined(VOILES_NATIVE_PRELUDE) || defined(VOILES_NATIVE_STARTUP)
#include "seed_machine.h"
extern int64_t voiles_native_prelude_entry(SeedMachine *);
extern int64_t voiles_native_startup_entry(SeedMachine *);
typedef struct { int digits, entry, module; size_t live; } RuntimeOutput;
static int64_t runtime_output_host(void *context,const char *op,const char *key) {
    RuntimeOutput *f=context;
    if(!strcmp(op,"c_part")) { fputs(key,stdout); return 0; }
    if(!strcmp(op,"c_line")) { puts(key); return 0; }
    if(!strcmp(op,"c_fact")) {
        if(!strcmp(key,"os")) return uses_os;
        if(!strcmp(key,"host")) return host_imported;
        if(!strcmp(key,"digits")) return f->digits;
        if(!strcmp(key,"public")) return public_cli;
        if(!strcmp(key,"handlers")) return handler_count!=0 || owned_record_parameter;
        if(!strcmp(key,"decimal")) return uses_decimal;
        if(!strcmp(key,"text")) return uses_text;
        if(!strcmp(key,"nodes")) return uses_nodes;
        if(!strcmp(key,"entry")) return f->entry;
        if(!strcmp(key,"module")) return f->module;
        if(!strcmp(key,"more")) return f->live<shared_text.count;
        if(!strcmp(key,"live")) return f->live!=0;
        abort();
    }
    if(strcmp(op,"c_runtime")) abort();
    if(!strcmp(key,"site")) emit_source_site();
    else if(!strcmp(key,"local_fault")) emit_fault_macro(0);
    else if(!strcmp(key,"public_fault")) emit_fault_macro(1);
    else if(!strcmp(key,"site_macro")) fputs(public_cli && !host_imported && !f->digits?"SEED_SITE":"seed_site",stdout);
    else if(!strcmp(key,"init")) printf("init_%zu();\n",f->live++);
    else if(!strcmp(key,"release")) printf("release(&local_%zu);\n",--f->live);
    else abort();
    return 0;
}
static void emit_runtime(int64_t (*unit)(SeedMachine *),int digits,int entry,int module) {
    RuntimeOutput frame={.digits=digits,.entry=entry,.module=module};
    SeedMachine machine={.context=&frame,.host=runtime_output_host};
    unit(&machine);
}
#endif

static void emit_parameter_types(SeedSignature *sig) {
#ifdef VOILES_SIGNATURE_OUTPUT
    emit_signature(sig,1);
#else
    for(size_t j=0;j<sig->types.count;j++)
        fputs(node_signature_type(sig->types.items[j])?", Node *":is(sig->types.items[j],"str")?", Text *":", int64_t",stdout);
#endif
}

#ifdef VOILES_NATIVE_PROTOTYPES
#include "indexed_unit.h"
extern int64_t voiles_native_prototypes_entry(SeedMachine *);
typedef struct {
    Span name, parameter;
    SeedSignature *signature;
    SeedRecord *result, *record;
    size_t next, limit;
} PrototypeOutput;

static int64_t prototype_host(void *context,const char *op,const char *key) {
    PrototypeOutput *f=context;
    if(!strcmp(op,"c_part")) { fputs(key,stdout); return 0; }
    if(!strcmp(op,"c_line")) { puts(key); return 0; }
    if(strcmp(op,"prototype")) abort();
    if(!strcmp(key,"next")) {
        if(f->next==f->limit) return 0;
        if(f->next>=functions.count) abort();
        Span n=functions.items[f->next];
        *f=(PrototypeOutput){.name=n,.signature=signature_of(n),.result=factory(n),
                             .next=f->next+1,.limit=f->limit};
        return 1;
    }
    if(!strcmp(key,"special_list")) return contains(&list_functions,f->name);
    if(!strcmp(key,"factory")) return f->result!=NULL;
    if(!strcmp(key,"node")) return f->signature && node_signature_type(f->signature->result);
    if(!strcmp(key,"text")) return contains(&text_results,f->name);
    if(!strcmp(key,"signature")) return f->signature!=NULL;
    if(!strcmp(key,"decimal")) return contains(&decimal_functions,f->name);
    if(!strcmp(key,"unary")) {
        size_t j=first_name_index(&unary_functions,f->name);
        if(j==SIZE_MAX) return 0;
        f->parameter=parameter_types.items[j];
        f->record=record_type(f->parameter);
        return 1;
    }
    if(!strcmp(key,"list")) return is(f->parameter,"list[int]");
    if(!strcmp(key,"string")) return is(f->parameter,"str");
    if(!strcmp(key,"record")) return f->record!=NULL;
    if(!strcmp(key,"name")) fwrite(f->name.p,1,f->name.n,stdout);
    else if(!strcmp(key,"factory_id") && f->result) printf("%zu",(size_t)(f->result-records));
    else if(!strcmp(key,"record_id") && f->record) printf("%zu",(size_t)(f->record-records));
    else if(!strcmp(key,"parameters") && f->signature) emit_parameter_types(f->signature);
    else abort();
    return 0;
}
#endif

static void write_prelude(int digits) {
#ifdef VOILES_NATIVE_PRELUDE
    emit_runtime(voiles_native_prelude_entry,digits,0,0);
#else
    if(uses_os) puts("#define _POSIX_C_SOURCE 200809L");
    if(!host_imported && !digits) {
        emit_source_site();
    }
    puts("#include \"seed_runtime.h\"");
    int public_runtime=public_cli && !host_imported && !digits;
    /* 公開程式即使沒有 except，也須先清理區域及共享文字再報錯。 */
    int unwind=handler_count || owned_record_parameter || (public_runtime && uses_text);
    if(unwind || public_runtime) puts("#include \"native_scalar.c\"");
    if(unwind) {
        puts("#define PROPAGATE return 0");
        puts("#define SEED_CHECK(expr) ({ __auto_type checked=(expr); if(fault_site) { PROPAGATE; } checked; })");
    } else if(public_runtime) {
        puts("#define SEED_CHECK(expr) ({ __auto_type checked=(expr); if(fault_site) fail(fault_site,fault_message()); checked; })");
    } else if(!host_imported) puts("#define SEED_CHECK(expr) (expr)");
    if(uses_decimal || uses_text) {
        puts("#include <inttypes.h>");
        if(!unwind && !public_runtime) puts("static void fail(const char *site,const char *reason) { fprintf(stderr, \"%s: %s\\n\",site,reason); exit(1); }");
        if(!unwind) emit_fault_macro(public_runtime);
        puts("#include \"native_decimal.c\"");
        if(uses_text) {
            if(!unwind && !public_runtime) puts("static const char *fault_site;");
            puts("#include \"seed_tables.h\"");
            puts("#include \"native_text.c\"");
            if(uses_os) puts("#include \"native_os.c\"");
            if(uses_nodes) puts("#include \"native_collection.c\"");
        }
        puts("#undef raise_fault");
    }
    if(unwind || public_runtime) {
        emit_arithmetic_macros(public_runtime);
    }
    if(unwind) {
        puts("#define parse_int(a,b) SEED_CHECK(parse_int(a,b))");
        puts("#define byte_at(a,b,c,d) SEED_CHECK(byte_at(a,b,c,d))");
        puts("#define grapheme(a,b,c) SEED_CHECK(grapheme(a,b,c))");
        puts("#define replace_text(a,b,c,d) SEED_CHECK(replace_text(a,b,c,d))");
        puts("static int complete(int64_t v) { if(fault_site) fail(fault_site,fault_message()); return seed_result(v); }");
        puts("#define seed_result(v) complete(v)");
    }
    if(unwind || public_runtime)
        puts("#define decimal_math(a,b,c,d) SEED_CHECK(decimal_math(a,b,c,SEED_SITE))");
#endif
}

static void write_prototypes(void) {
#ifdef VOILES_NATIVE_PROTOTYPES
    PrototypeOutput frame={0};
    SeedMachine machine={.context=&frame,.host=prototype_host};
    if(run_indexed_unit(voiles_native_prototypes_entry,machine,&frame.next,&frame.limit,functions.count,2048)) abort();
#else
    for(size_t i=0;i<functions.count;i++) {
        if(contains(&list_functions,functions.items[i])) continue;
        SeedSignature *sig=signature_of(functions.items[i]);
        SeedRecord *factory_record=factory(functions.items[i]);
        if(factory_record) printf("static SeedRecord%zu v_",(size_t)(factory_record-records));
        else fputs(sig && node_signature_type(sig->result)?"static Node *v_":contains(&text_results,functions.items[i])?"static Text *v_":"static int64_t v_",stdout);
        fwrite(functions.items[i].p,1,functions.items[i].n,stdout);
        fputs("(SeedMachine *, unsigned",stdout);
        if(sig) emit_parameter_types(sig);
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
#endif
}

static void write_startup(int digits,int entry,int module) {
#ifdef VOILES_NATIVE_STARTUP
    emit_runtime(voiles_native_startup_entry,digits,entry,module);
#else
    if(host_imported) puts("int64_t voiles_seed_entry(SeedMachine *s) { return v_main(s,0); }");
    else if(digits) puts("int64_t voiles_digits_main(SeedMachine *s) { return v_main(s,0); }");
    else if(!entry && !module && uses_text) {
        puts("int main(int argc,char **argv) { signal(SIGPIPE,SIG_IGN); arg_count=argc-1; arg_values=argv+1; SeedMachine s={0};");
        for(size_t i=0;i<shared_text.count;i++) printf("init_%zu();\n",i);
        puts("int64_t value=v_main(&s,0);");
        for(size_t i=shared_text.count;i>0;i--) printf("release(&local_%zu);\n",i-1);
        puts("return seed_result(value); }");
    }
    else if(!entry && !module) puts("int main(void) { SeedMachine s={0}; return seed_result(v_main(&s,0)); }");
#endif
}

typedef struct {
    int argc;
    char **argv;
    const char *input,*rows;
    int check,single,diagnostics,emit_rust,digits;
} SeedOptions;

static void check_single_delimiters(void);
static void load_rows(const char *path) {
    char *rows=load(path);
    read_tokens(rows);
    free(rows);
}
static int open_output(const SeedOptions *options) {
    rust=options->emit_rust;
    out=tmpfile();
    if(!out) { perror("tmpfile"); return 1; }
    return 0;
}

static void finish_output(void) {
    if(fflush(out) || fseek(out,0,SEEK_SET)) error("無法完成種子輸出");
    if(ferror(out)) error("無法讀取種子產物");
}

#ifdef VOILES_DIAGNOSTIC
#include "platform_unit.h"
static void copy_body(void) {
    BodyCopy copy={out,stdout};
    int64_t result=run_segments((SegmentRun){.frame=&copy,.step=copy_segment});
    if(result==COPY_WRITE_ERROR) error("無法寫入輸出");
    if(result==COPY_READ_ERROR) error("無法讀取種子產物");
}
#else
static void copy_body(void) {
    char buf[8192]; size_t n;
    while((n=fread(buf,1,sizeof buf,out))) if(fwrite(buf,1,n,stdout)!=n) error("無法寫入輸出");
    if(ferror(out)) error("無法讀取種子產物");
}
#endif

#ifdef VOILES_COMPILE_DRIVER
#include "seed_machine.h"
typedef struct { const SeedOptions *options; int entry, module; } Compilation;
extern int64_t voiles_compile_driver_entry(SeedMachine *);
static int64_t driver_host(void *context,const char *op,const char *key) {
    Compilation *c=context;
    if(!strcmp(op,"at")) return at(key);
    if(!strcmp(op,"scan_take")) return take(key);
    if(!strcmp(op,"driver_fact")) {
        if(!strcmp(key,"compact")) return c->options->rows!=NULL;
        if(!strcmp(key,"check")) return c->options->check;
        if(!strcmp(key,"single")) return single_source_io;
#ifdef VOILES_SINGLE_FILE
        if(!strcmp(key,"single_checked")) return single_source_io;
#else
        if(!strcmp(key,"single_checked")) return 0;
#endif
        if(!strcmp(key,"rust")) return rust;
        if(!strcmp(key,"digits")) return c->options->digits;
        if(!strcmp(key,"module")) return c->module;
        if(!strcmp(key,"host")) return host_imported;
        abort();
    }
    if(strcmp(op,"driver_step")) abort();
    if(!strcmp(key,"import")) { c->entry=parse_imported_entry(); return c->entry; }
    if(!strcmp(key,"output")) return open_output(c->options) ? -5 : 0;
    if(!strcmp(key,"delimiters")) check_single_delimiters();
    else if(!strcmp(key,"rows")) load_rows(c->options->rows);
    else if(!strcmp(key,"rewind")) cursor=source;
    else if(!strcmp(key,"shared_int")) read_shared_integers();
    else if(!strcmp(key,"shared_text")) read_shared_text();
    else if(!strcmp(key,"scan")) scan_scalar_signatures();
    else if(!strcmp(key,"parse")) parse_program();
    else if(!strcmp(key,"verify")) c->module=verify_program_calls();
    else if(!strcmp(key,"exports")) digit_exports();
    else if(!strcmp(key,"finish")) finish_output();
    else if(!strcmp(key,"prelude")) write_prelude(c->options->digits);
    else if(!strcmp(key,"records")) emit_record_types(stdout);
    else if(!strcmp(key,"prototypes")) write_prototypes();
    else if(!strcmp(key,"body")) copy_body();
    else if(!strcmp(key,"startup")) write_startup(c->options->digits,c->entry,c->module);
    else abort();
    return 0;
}
static int compile_source(const SeedOptions *options) {
    Compilation frame={.options=options};
    SeedMachine machine={.context=&frame,.host=driver_host};
    int result=(int)voiles_compile_driver_entry(&machine);
    if(result==-1) { space(); error("語法錯誤: 首版頂層只接受 fn、const、var 宣告"); }
    if(result==-2) error("數字核心不可依賴 host");
    if(result==-3) error("需要可執行的一般入口");
    if(result==-4) error("記號輸入限單一來源");
    if(result==-5) return 1;
    if(result) abort();
    return 0;
}
#else
static int compile_source(const SeedOptions *options) {
    int check=options->check,digits=options->digits;
    if(single_source_io) check_single_delimiters();
    if(options->rows) {
        load_rows(options->rows);
        if(take("import") && !at("host")) error("記號輸入限單一來源");
        cursor=source;
    }
    if(open_output(options)) return 1;
    if(single_source_io && (at("import") || at("struct") || at("share") || at("async"))) {
        space(); error("語法錯誤: 首版頂層只接受 fn、const、var 宣告");
    }
    int entry=!rust && !digits && parse_imported_entry();
    if(!entry && !rust) read_shared_integers();
    if(!entry && !rust) read_shared_text();
    if(!entry) {
        if(!digits) scan_scalar_signatures();
        parse_program();
    }
    int module=verify_program_calls();
    if(digits) {
        if(host_imported) error("數字核心不可依賴 host");
        digit_exports();
    }
    if(check && (module || host_imported)) error("需要可執行的一般入口");
    finish_output();
    if(check) return 0;
    if(!rust) {
        write_prelude(digits);
        emit_record_types(stdout);
        write_prototypes();
    }
    copy_body();
    if(!rust) write_startup(digits,entry,module);
    return 0;
}
#endif

enum SeedMode {
    MODE_USAGE, MODE_VERSION, MODE_HELP, MODE_RUN, MODE_TEST, MODE_BUILD, MODE_PACK, MODE_SOURCE
};

#ifdef VOILES_SEED_OPTIONS
#include "seed_machine.h"
extern int64_t voiles_seed_options_entry(SeedMachine *);

/* 單元以具名動作選擇命令與來源，無須在兩種語言間同步列舉值。 */
static int64_t option_step(SeedOptions *o,const char *key) {
    if(!strcmp(key,"usage")) return MODE_USAGE;
#ifdef VOILES_SEED_NATIVE_BUILD
    if(!strcmp(key,"version")) return MODE_VERSION;
    if(!strcmp(key,"help")) return MODE_HELP;
    if(!strcmp(key,"test")) return MODE_TEST;
    if(!strcmp(key,"run") && o->argc>=3) return MODE_RUN;
    if(!strcmp(key,"build") && o->argc==5) return MODE_BUILD;
    if(!strcmp(key,"pack") && o->argc==5) return MODE_PACK;
#endif
    if(!strcmp(key,"path") || !strcmp(key,"input")) {
        int index=!strcmp(key,"path") ? 1 : 2;
        if(index>=o->argc) abort();
        o->input=o->argv[index];
        return MODE_SOURCE;
    }
    if(!strcmp(key,"tokens") && o->argc==5) o->rows=o->argv[4];
    else if(!strcmp(key,"check")) o->check=1;
    else if(!strcmp(key,"single")) o->single=1;
    else if(!strcmp(key,"diagnostics")) o->diagnostics=1;
    else if(!strcmp(key,"rust")) o->emit_rust=1;
    else if(!strcmp(key,"digits")) o->digits=1;
    else abort();
    return 0;
}
static int64_t options_host(void *context,const char *op,const char *key) {
    SeedOptions *o=context;
    if(!strcmp(op,"option_is")) return o->argc>1 && !strcmp(o->argv[1],key);
    if(!strcmp(op,"option_flag")) return o->argc>3 && !strcmp(o->argv[3],key);
    if(!strcmp(op,"driver_step")) return option_step(o,key);
    if(strcmp(op,"option_fact")) abort();
    if(!strcmp(key,"count")) return o->argc;
    if(!strcmp(key,"path")) return o->argc>1 && o->argv[1][0]!='-';
    if(!strcmp(key,"program")) return getenv("VOILES_PROGRAM_DIAGNOSTICS")!=NULL;
#ifdef VOILES_SEED_NATIVE_BUILD
    if(!strcmp(key,"native")) return 1;
#else
    if(!strcmp(key,"native")) return 0;
#endif
#ifdef VOILES_VERSION
    if(!strcmp(key,"version")) return 1;
#else
    if(!strcmp(key,"version")) return 0;
#endif
    abort();
}
static enum SeedMode seed_mode(SeedOptions *options) {
    SeedMachine machine={.context=options,.host=options_host};
    int64_t mode=voiles_seed_options_entry(&machine);
    if(mode<MODE_USAGE || mode>MODE_SOURCE) abort();
    return (enum SeedMode)mode;
}
#else
static enum SeedMode seed_mode(SeedOptions *o) {
    int argc=o->argc;
    char **argv=o->argv;
#ifdef VOILES_SEED_NATIVE_BUILD
#ifdef VOILES_VERSION
    if(argc==2 && !strcmp(argv[1],"--version")) return MODE_VERSION;
#endif
    if(argc==2 && !strcmp(argv[1],"--help")) return MODE_HELP;
    if(argc>=3 && !strcmp(argv[1],"run") && (argc==3 || !strcmp(argv[3],"--"))) return MODE_RUN;
    if((argc==2 || argc==3) && !strcmp(argv[1],"test")) return MODE_TEST;
    if(argc==5 && !strcmp(argv[3],"-o")) {
        if(!strcmp(argv[1],"build")) return MODE_BUILD;
        if(!strcmp(argv[1],"pack")) return MODE_PACK;
    }
#endif
    if(argc==2 && argv[1][0]!='-') {
        o->input=argv[1];
        o->check=1;
        return MODE_SOURCE;
    }
    if(argc!=3 && !(argc==5 && !strcmp(argv[3],"--tokens"))) return MODE_USAGE;
    o->input=argv[2];
    if(argc==3 && !strcmp(argv[1],"check-single")) o->check=o->single=1;
    else if(argc==3 && !strcmp(argv[1],"check")) o->check=o->diagnostics=1;
    else if(!strcmp(argv[1],"emit-c")) o->diagnostics=getenv("VOILES_PROGRAM_DIAGNOSTICS")!=NULL;
    else if(!strcmp(argv[1],"emit-rust")) o->emit_rust=1;
    else if(!strcmp(argv[1],"emit-digits-c")) o->digits=1;
    else return MODE_USAGE;
    if(argc==5) o->rows=argv[4];
    return MODE_SOURCE;
}
#endif

/* 字串錯誤在換行處恢復；開括號到檔尾才可判定缺少配對。
   兩份跨度各自有序，合併時只往前計算行列，避免每筆從檔首重掃。 */
typedef struct {
    Names open, errors, encoding;
#ifdef VOILES_DIAGNOSTIC
    struct EscapeIssue { const char *site, *message; int lexical; } *escapes;
    size_t issue_count, issue_capacity, k, l;
#endif
    const char *previous, *site;
    Span item;
    FILE *stream;
    size_t line, column, i, j, budget, merged, limit;
    int mode;
} DelimiterScan;

static void delimiter_message(DelimiterScan *q,const char *reason,int lexical) {
    size_t rows,bytes;
    voiles_position(q->previous,q->item.p,&rows,&bytes);
    q->column=rows==1 ? q->column+bytes-1 : bytes;
    q->line+=rows-1;
    q->previous=q->item.p;
    fprintf(q->stream,"%s:%zu:%zu: %s: %s\n",file,q->line,q->column,lexical ? "詞彙錯誤" : "語法錯誤",reason);
}
static void delimiter_report(DelimiterScan *q,const char *reason) {
    delimiter_message(q,reason,0);
}
static int delimiter_comment(Span item) {
    return item.n>=3 && !memcmp(item.p,"\"\"\"",3);
}

#ifdef VOILES_DIAGNOSTIC
#include "single_quote.h"
static int64_t delimiter_host(void *context,const char *op,const char *key) {
    DelimiterScan *q=context;
    if(strcmp(op,"diagnostic_fact")) abort();
    if(!strcmp(key,"delimiter_mode")) return q->mode;
    if(q->mode==1) {
        if(!strcmp(key,"scan_next")) {
            if(!q->budget) return SCAN_MORE;
            --q->budget;
            int trivia=scan_source_trivia();
            q->site=cursor;
            if(trivia<0) return -2;
            return *cursor ? (unsigned char)*cursor : -1;
        }
        if(!strcmp(key,"scan_quote")) return scan_public_quote(q);
        if(!strcmp(key,"scan_symbol")) return scan_seed_symbol(NULL);
        if(!strcmp(key,"has_open")) return q->open.count!=0;
        if(!strcmp(key,"add_open")) append(&q->open,(Span){q->site,1});
        else if(!strcmp(key,"pop_open")) {
            if(!q->open.count) abort();
            --q->open.count;
        } else if(!strcmp(key,"add_error")) {
            append(&q->errors,(Span){q->site,(size_t)(cursor-q->site)});
        } else if(!strcmp(key,"add_comment")) {
            append(&q->errors,(Span){q->site,strlen(q->site)});
        } else abort();
        return 0;
    }
    if(q->mode!=2) abort();
    if(!strcmp(key,"merge_next")) {
        q->merged=q->i+q->j+q->k+q->l;
        return q->merged<q->limit;
    }
    if(!strcmp(key,"special_first")) return special_first(q);
    if(!strcmp(key,"report_special")) { report_special(q); return 0; }
    if(!strcmp(key,"has_error")) return q->j<q->errors.count;
    if(!strcmp(key,"has_left")) return q->i<q->open.count;
    if(!strcmp(key,"left_first")) {
        if(q->i>=q->open.count || q->j>=q->errors.count) abort();
        return q->open.items[q->i].p<q->errors.items[q->j].p;
    }
    if(!strcmp(key,"select_left")) {
        if(q->i>=q->open.count) abort();
        q->item=q->open.items[q->i++];
    } else if(!strcmp(key,"select_error")) {
        if(q->j>=q->errors.count) abort();
        q->item=q->errors.items[q->j++];
    } else if(!strcmp(key,"right_brace")) return *q->item.p=='}';
    else if(!strcmp(key,"comment")) return delimiter_comment(q->item);
    else if(!strcmp(key,"report_open")) delimiter_report(q,"區塊左大括號缺少右大括號");
    else if(!strcmp(key,"report_close")) delimiter_report(q,"不成對的區塊右大括號");
    else if(!strcmp(key,"report_comment")) delimiter_report(q,"多行註解缺少結束標記");
    else if(!strcmp(key,"report_quote")) delimiter_report(q,"字串缺少結束雙引號");
    else abort();
    return 0;
}
static void scan_delimiter_events(DelimiterScan *q) {
    SeedMachine machine={.context=q,.host=delimiter_host};
    q->mode=1;
    if(run_scan_unit(voiles_diagnostic_entry,machine,&q->budget,&cursor,SCAN_MORE,0)) abort();
    /* 每張表內依位元組位置遞增。以全部已選取的筆數續讀，不重掃來源。 */
    size_t count;
    if(__builtin_add_overflow(q->open.count,q->errors.count,&count) ||
       __builtin_add_overflow(count,q->encoding.count,&count) ||
       __builtin_add_overflow(count,q->issue_count,&count)) abort();
    q->mode=2;
    if(run_indexed_unit(voiles_diagnostic_entry,machine,&q->merged,&q->limit,count,2048)) abort();
    if(q->i!=q->open.count || q->j!=q->errors.count ||
       q->k!=q->encoding.count || q->l!=q->issue_count) abort();
}
#else
static void scan_delimiter_events(DelimiterScan *q) {
    for(;;) {
        if(scan_source_trivia()<0) {
            append(&q->errors,(Span){cursor,strlen(cursor)});
            break;
        }
        if(!*cursor) break;
        const char *site=cursor;
        if(*site=='"') {
            ++cursor;
            if(!scan_quoted_end(1)) append(&q->errors,(Span){site,(size_t)(cursor-site)});
            continue;
        }
        int symbol=scan_seed_symbol(NULL);
        if(symbol=='{') append(&q->open,(Span){site,1});
        else if(symbol=='}') {
            if(q->open.count) --q->open.count;
            else append(&q->errors,(Span){site,1});
        }
    }
    while(q->i<q->open.count || q->j<q->errors.count) {
        int left=q->j==q->errors.count || (q->i<q->open.count && q->open.items[q->i].p<q->errors.items[q->j].p);
        q->item=left ? q->open.items[q->i++] : q->errors.items[q->j++];
        delimiter_report(q,left ? "區塊左大括號缺少右大括號" :
            *q->item.p=='}' ? "不成對的區塊右大括號" :
            delimiter_comment(q->item) ? "多行註解缺少結束標記" : "字串缺少結束雙引號");
    }
}
#endif
static size_t collect_single_delimiters(FILE *stream) {
    DelimiterScan q={.previous=source,.stream=stream,.line=1,.column=1};
#if defined(VOILES_SOURCE_POSITION) && defined(VOILES_DIAGNOSTIC) && defined(VOILES_SINGLE_FILE)
    q.encoding=encoding_errors;
    encoding_errors=(Names){0};
#endif
    scan_delimiter_events(&q);
    free(q.open.items);
    free(q.errors.items);
#ifdef VOILES_DIAGNOSTIC
    free(q.escapes);
    free(q.encoding.items);
    return q.i+q.j+q.k+q.l;
#else
    return q.i+q.j;
#endif
}
#ifdef VOILES_SINGLE_FILE
#include "single_file.h"
#endif
static void check_single_delimiters(void) {
    if(collect_single_delimiters(stderr)) exit(1);
    cursor=source;
#ifdef VOILES_SINGLE_FILE
    check_single_file();
    cursor=source;
#endif
}

static void release_signature(size_t i) {
    free(signatures[i].names.items); free(signatures[i].types.items);
}

#ifdef VOILES_RELEASE_TABLES
#include "event_unit.h"
extern int64_t voiles_release_tables_entry(SeedMachine *);
static int64_t release_host(void *context,const char *op,const char *key) {
    if(strcmp(op,"release_next")) abort();
    size_t *count;
    void (*release)(size_t);
    if(!strcmp(key,"partial")) { count=&partial_count; release=release_partial; }
    else if(!strcmp(key,"record")) { count=&record_count; release=release_record; }
    else if(!strcmp(key,"signature")) { count=&signature_count; release=release_signature; }
    else if(!strcmp(key,"module")) { count=&module_names.count; release=release_module; }
    else abort();
    if(!*count) return 0;
    if(!take_event(context)) return -2;
    release(--*count);
    return 1;
}
#endif

/* 此時產碼及所有引用已結束。每張表以尚未釋放的筆數作為反向游標。 */
static void release_table_rows(void) {
#ifdef VOILES_RELEASE_TABLES
    EventBudget budget;
    SeedMachine machine={.context=&budget,.host=release_host};
    if(run_event_unit(voiles_release_tables_entry,machine,&budget)) abort();
    if(partial_count || record_count || signature_count || module_names.count) abort();
#else
    while(partial_count) release_partial(--partial_count);
    while(record_count) release_record(--record_count);
    while(signature_count) release_signature(--signature_count);
    while(module_names.count) release_module(--module_names.count);
#endif
}

int main(int argc,char **argv) {
    public_cli=getenv("VOILES_PUBLIC_CLI")!=NULL;
    SeedOptions options={.argc=argc,.argv=argv};
    enum SeedMode mode=seed_mode(&options);
    program_diagnostics=public_cli || options.diagnostics;
#ifdef VOILES_SEED_NATIVE_BUILD
#ifdef VOILES_VERSION
    if(mode==MODE_VERSION) {
        puts("voiles " VOILES_VERSION);
        return 0;
    }
#endif
    if(mode==MODE_HELP) {
        puts("voiles 種子子集：check <入口.voil> | run <入口.voil> [-- 引數…] | test [目錄]\n"
             "build|pack <入口.voil> -o <執行檔> | emit-c|emit-rust <來源.voil> [--tokens 記號檔]");
        return 0;
    }
    if(mode==MODE_RUN) {
        size_t count=argc>4 ? (size_t)(argc-4) : 0;
        return native_command(argv[2],NULL,RUN,count ? argv+4 : NULL,count);
    }
    if(mode==MODE_TEST) {
        char *path=join_path(argc==2 ? "." : argv[2],"test.voil");
        if(!path) {perror("malloc");return 1;}
        int result=native_command(path,NULL,TEST,NULL,0);
        free(path);
        return result;
    }
    if(mode==MODE_BUILD || mode==MODE_PACK)
        return native_command(argv[2],argv[4],mode==MODE_PACK ? PACK : BUILD,NULL,0);
#endif
    if(mode==MODE_USAGE) {
        fputs("用法：voiles-seed emit-c|emit-rust 檔案.voil [--tokens 精簡記號檔]\n",stderr); return 2;
    }
    if(mode!=MODE_SOURCE || !options.input) abort();
    single_source_io=options.single;
    const char *input=options.input;
    if(options.check) {
        const char *ext=strrchr(input,'.');
        if(!ext || strcmp(ext,".voil")) { fputs("入口必須使用 .voil 副檔名\n",stderr); return 2; }
    }
    file=input; char *data=load(file); source=cursor=data;
    if(compile_source(&options)) {
        free(tokens);
        free(data);
        return 1;
    }
    int failed=fflush(stdout)!=0;
    release_table_rows();
    release_record_types();
    free(imported_symbols.items); free(module_names.items); free(modules);
    free(methods); free(mutable_slots.items); free(shared_ints.items); free(collection_bindings.items); free(collection_kinds);
    free(optional_ints.items); free(optional_integer_values.items); free(optional_boolean_values.items); free(optional_strings.items); free(optional_decimals.items);
    free(borrowed_nodes.items); free(node_changes.items); free(selections.items);
    free(single_globals.items); free(single_booleans.items); free(single_mutable.items); free(single_pending.items);
    free(signatures); free(source_function_names.items); free(multi_parameters.items);
    free(text_results.items); free(parameters.items); free(consuming.items);
    free(delayed_names.items); free(delayed_sites.items);
    free(last_alias_read); free(named_arguments.items);
    free(shared_text.items); free(aliases.items); free(owners.items); free(invalid_aliases.items); free(invalidations);
    free(text_locals.items); free(borrowed_text_reads.items);
    free(decimal_functions.items); free(decimal_locals.items);
    free(tokens); free(list_results.items); free(list_flags);
    free(list_functions.items); free(writable_ints.items);
    free(unary_functions.items); free(unary_calls.items); free(nullary_calls.items);
    fclose(out); free(bool_vars.items); free(bool_consts.items); free(locals.items); free(calls.items); free(functions.items); free(data);
    return failed;
}
