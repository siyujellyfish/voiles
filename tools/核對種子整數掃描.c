/* UTF-8：同一數字核心比較初代與重建單元的真實幅值及診斷。 */
#include <assert.h>
#define main seed_unused_main
#include "seed.c"
#undef main

static void check_public(const char *input,uint64_t limit,uint64_t expected,size_t used) {
    source=cursor=input;
    uint64_t actual=public_integer_magnitude(limit);
    assert(actual==expected && (size_t)(cursor-source)==used);
    printf("public,%" PRIu64 ",%zu\n",actual,used);
}
static void check_seed(const char *input,uint64_t expected,size_t used) {
    source=cursor=input;
    uint64_t actual=unsigned_literal();
    assert(actual==expected && (size_t)(cursor-source)==used);
    printf("seed,%" PRIu64 ",%zu\n",actual,used);
}
int main(int argc,char **argv) {
    file="integer-scan";
    if(argc==2) {
        if(!strcmp(argv[1],"missing")) {
            single_source_io=1; source=cursor="0x___g";
            (void)public_integer_magnitude(INT64_MAX);
        } else if(!strcmp(argv[1],"overflow")) {
            single_source_io=1; source=cursor="9223372036854775808";
            (void)public_integer_magnitude(INT64_MAX);
        } else if(!strcmp(argv[1],"minimum-overflow")) {
            source=cursor="9223372036854775809";
            (void)public_integer_magnitude((uint64_t)INT64_MAX+1);
        } else if(!strcmp(argv[1],"seed-leading")) {
            source=cursor="01"; (void)unsigned_literal();
        } else if(!strcmp(argv[1],"seed-overflow")) {
            source=cursor="9223372036854775808"; (void)unsigned_literal();
        } else if(!strcmp(argv[1],"boundary-missing")) {
            static char input[16388];
            input[0]='0'; input[1]='x';
            memset(input+2,'_',16385); input[16387]=0;
            single_source_io=1; source=cursor=input;
            (void)public_integer_magnitude(INT64_MAX);
        } else return 2;
        return 99;
    }
    assert(argc==1);
    check_public("0;",INT64_MAX,0,1);
    check_public("0b101_010+",INT64_MAX,42,9);
    check_public("0o52;",INT64_MAX,42,4);
    check_public("0x2A!",INT64_MAX,42,4);
    check_public("0b102",INT64_MAX,2,4);
    check_public("9_223_372_036_854_775_807)",INT64_MAX,INT64_MAX,25);
    check_public("9223372036854775808)",(uint64_t)INT64_MAX+1,(uint64_t)INT64_MAX+1,19);
    check_public("0x8000000000000000",(uint64_t)INT64_MAX+1,(uint64_t)INT64_MAX+1,18);
    static char wide[16391];
    wide[0]='0'; wide[1]='x';
    memset(wide+2,'_',16385);
    memcpy(wide+16387,"2a!",4);
    check_public(wide,INT64_MAX,42,16389);
    check_seed("42tail",42,2);
    check_seed("0;",0,1);
    check_seed("9223372036854775807;",INT64_MAX,19);
    SeedToken rows[]={{0,2,3},{2,3,5},{3,4,3},{4,4,9}};
    tokens=rows; token_count=sizeof rows/sizeof *rows;
    check_seed("42+7",42,2);
    tokens=NULL; token_count=0;
    puts("整數幅值分段通過");
    return 0;
}
