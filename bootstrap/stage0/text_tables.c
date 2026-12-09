/* Convert the project's Unicode range data to the same C layout as native_c.rs.
   This build step reads data only and requires no Rust toolchain. */
#include <stdio.h>
#include <string.h>

int main(void) {
    char line[256], property[40];
    const char *tables[]={"GCB","EP","INCB"};
    unsigned index=0, start, end;
    int open=0;
    puts("enum {Other,Start,LV,LVT,CR,LF,Control,L,V,T,Extend,ZWJ,SpacingMark,Prepend,"
         "Consonant,Linker,Extended_Pictographic,Regional_Indicator};\n"
         "typedef struct {uint32_t first,last; unsigned prop;} Range;");
    while(fgets(line,sizeof line,stdin)) {
        if(!strncmp(line,"//",2) || line[0]=='\n') continue;
        if(!open) {
            if(index>=3 || sscanf(line,"const %39[A-Z]:",property)!=1 ||
               strcmp(property,tables[index])) return 1;
            printf("static const Range %s[]={\n",tables[index]);
            open=1;
        } else if(!strncmp(line,"];",2)) {
            puts("};");
            ++index;
            open=0;
        } else {
            int consumed=0;
            if(sscanf(line," (%x,%x,\"%39[A-Za-z_]\"),%n",&start,&end,property,&consumed)!=3 ||
               !consumed || start>end || end>0x10ffff) return 1;
            printf("{%u,%u,%s},\n",start,end,property);
        }
    }
    return index!=3 || open || ferror(stdin) || fflush(stdout)!=0;
}
