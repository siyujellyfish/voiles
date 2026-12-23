/* 初代只翻譯 parser.voil 所用的子集。收集宣告、核對前向呼叫後才輸出。
   後續兩代仍逐位元組比較 C 來源與連結產物。 */
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *text; int size; } Name;
static const char *path,*source,*cursor;
static Name *functions;
static size_t count,capacity;
static enum { DECLARE, VERIFY, EMIT } phase;

static _Noreturn void reject(const char *message) {
    size_t line=1,column=1;
    for(const char *p=source;p<cursor;p++) {
        if(*p=='\r' || *p=='\n') {
            if(*p!='\n' || p==source || p[-1]!='\r') ++line;
            column=1;
        } else ++column;
    }
    fprintf(stderr,"%s:%zu:%zu: 初代種子：%s\n",path,line,column,message);
    exit(1);
}

static int letter(char c) {
    return (c>='a' && c<='z') || (c>='A' && c<='Z') || c=='_';
}
static int digit(char c) { return c>='0' && c<='9'; }
static int word(char c) { return letter(c) || digit(c); }
static void space(void) {
    cursor+=strspn(cursor," \t\r\n");
    while(*cursor=='#') {
        cursor+=strcspn(cursor,"\r\n");
        cursor+=strspn(cursor," \t\r\n");
    }
}
static int take(const char *s) {
    space();
    size_t n=strlen(s);
    if(strncmp(cursor,s,n) || (word(*s) && word(cursor[n]))) return 0;
    cursor+=n;
    return 1;
}
static void expect(const char *s) { if(!take(s)) reject(s); }
static int is(Name n,const char *s) {
    return (size_t)n.size==strlen(s) && !memcmp(n.text,s,(size_t)n.size);
}
static Name name(void) {
    space();
    const char *begin=cursor;
    if(!letter(*cursor)) reject("需要名稱");
    do ++cursor; while(word(*cursor));
    return (Name){begin,(int)(cursor-begin)};
}
static _Noreturn void reject_name(Name n,const char *message) {
    cursor=n.text;
    reject(message);
}
static int known(Name n) {
    for(size_t i=0;i<count;i++) {
        if(functions[i].size==n.size && !memcmp(functions[i].text,n.text,(size_t)n.size)) return 1;
    }
    return 0;
}
static void declare(Name n) {
    static const char *const reserved[]={
        "host","fn","const","var","share","if","else","return","true","false","struct",
        "async","while","for","import","and","or","not","is","none","break","continue","try","except"
    };
    for(size_t i=0;i<sizeof reserved/sizeof *reserved;i++) if(is(n,reserved[i])) reject_name(n,"保留名稱");
    if(known(n)) reject_name(n,"重複函式");
    if(count==capacity) {
        if(capacity>SIZE_MAX/2/sizeof *functions) reject("函式過多");
        capacity=capacity?capacity*2:16;
        Name *next=realloc(functions,capacity*sizeof *functions);
        if(!next) reject("記憶體不足");
        functions=next;
    }
    functions[count++]=n;
}

#define WRITE(...) do { if(phase==EMIT) printf(__VA_ARGS__); } while(0)
static int arity(Name n) {
#define HOST(symbol,width) if(is(n,#symbol)) return width;
#include "parser_ops.def"
#undef HOST
    reject_name(n,"未知的解析器宿主操作");
}
static void operand(void) {
    space();
    if(digit(*cursor)) {
        int64_t value=0;
        do {
            int d=*cursor-'0';
            if(value>(INT64_MAX-d)/10) reject("整數溢位");
            value=value*10+d;
            ++cursor;
        } while(digit(*cursor));
        WRITE("INT64_C(%" PRId64 ")",value);
    } else if(take("host")) {
        expect(".");
        Name op=name();
        int width=arity(op);
        expect("(");
        WRITE("s->host(s->context,\"%.*s\",",op.size,op.text);
        if(width) {
            expect("\"");
            const char *begin=cursor;
            while(word(*cursor)) ++cursor;
            if(cursor==begin || *cursor!='"') reject("宿主鍵必須是非空的 ASCII 單字");
            WRITE("\"%.*s\"",(int)(cursor-begin),begin);
            ++cursor;
        } else WRITE("NULL");
        expect(")");
        WRITE(")");
    } else {
        Name n=name();
        if(phase==VERIFY && !known(n)) reject_name(n,"未宣告的函式");
        expect("("); expect(")");
        WRITE("v_%.*s(s, depth + 1)",n.size,n.text);
    }
}

/* 每一項都獨立求值，保留會改變解析游標的宿主操作順序。 */
static void sum(const char *slot) {
    WRITE("int64_t %s; ",slot);
    int first=1;
    do {
        WRITE("{\nint64_t operand_0 = ");
        operand();
        WRITE(";\n%s = ",slot);
        if(first) WRITE("operand_0");
        else WRITE("seed_add(%s,operand_0)",slot);
        WRITE("; }\n");
        first=0;
    } while(take("+"));
}
static void block(unsigned depth) {
    if(depth>=192) reject("分支過深");
    expect("{");
    if(take("return")) {
        sum("result");
        WRITE("return result;\n");
    } else {
        expect("if"); expect("(");
        sum("left");
        int equal=take("==");
        if(!equal) expect("!=");
        sum("right");
        expect(")");
        WRITE("if (left %s right) {\n",equal?"==":"!=");
        block(depth+1);
        expect("else");
        WRITE("} else {\n");
        block(depth+1);
        WRITE("}\n");
    }
    expect("}");
}
static void program(void) {
    cursor=source;
    expect("import"); expect("host");
    space();
    while(*cursor) {
        expect("fn");
        Name n=name();
        if(phase==DECLARE) declare(n);
        expect("("); expect(")"); expect("->"); expect("int");
        WRITE("static int64_t v_%.*s(SeedMachine *s, unsigned depth) {\nseed_enter(s, depth);\n",n.size,n.text);
        block(0);
        WRITE("}\n");
        space();
    }
}
int main(int argc,char **argv) {
    if(argc!=3 || strcmp(argv[1],"emit-c")) return 2;
    path=argv[2];
    FILE *input=fopen(path,"rb");
    if(!input) { perror(path); return 1; }
    if(fseek(input,0,SEEK_END)) { perror(path); return 1; }
    long size=ftell(input);
    if(size<0 || size>INT_MAX || fseek(input,0,SEEK_SET)) {
        fputs("無法取得初代來源長度\n",stderr); return 1;
    }
    char *data=malloc((size_t)size+1);
    if(!data || fread(data,1,(size_t)size,input)!=(size_t)size || fclose(input)) {
        fputs("無法讀取初代來源\n",stderr); return 1;
    }
    data[size]=0;
    source=data;
    cursor=memchr(data,0,(size_t)size);
    if(cursor) reject("來源含有 NUL");
    phase=DECLARE; program();
    if(!known((Name){"main",4})) reject("缺少 main");
    phase=VERIFY; program();
    phase=EMIT;
    puts("#include \"seed_runtime.h\"");
    for(size_t i=0;i<count;i++)
        printf("static int64_t v_%.*s(SeedMachine *, unsigned);\n",functions[i].size,functions[i].text);
    program();
    puts("int64_t voiles_seed_entry(SeedMachine *s) { return v_main(s,0); }");
    free(functions);
    free(data);
    return fflush(stdout)!=0 || ferror(stdout);
}
