/* UTF-8：獨立同核心比較來源巡覽、錯誤恢復與行列。 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int voiles_check_encoding(const char *,const char *,size_t);
void voiles_position(const char *,const char *,size_t *,size_t *);

/* 以獨立逐位元組計數核對目標位置與段末的 CRLF 預讀。 */
static void check_positions(char *data) {
    const size_t lengths[]={8191,8192,8193,16383,16384,16385};
    const char *tails[]={"\r\nx","\rx\n","\n\rx","\r\r\n","\r"};
    for(size_t i=0;i<sizeof lengths/sizeof *lengths;i++) {
        size_t prefix=lengths[i];
        memset(data,'a',prefix);
        data[2]='\r'; data[3]='\n'; data[5]='\r';
        for(size_t j=0;j<sizeof tails/sizeof *tails;j++) {
            strcpy(data+prefix,tails[j]);
            size_t line=1,column=1;
            for(size_t n=0;n<=prefix+strlen(tails[j]);n++) {
                if(n==0 || n+1>=prefix) {
                    size_t actual_line,actual_column;
                    voiles_position(data,data+n,&actual_line,&actual_column);
                    assert(actual_line==line && actual_column==column);
                }
                if(data[n]=='\n' || (data[n]=='\r' && data[n+1]!='\n')) {
                    ++line;
                    column=1;
                } else ++column;
            }
        }
    }
}
int main(void) {
    const size_t sizes[]={0,2046,2047,2048,2049,4095,4096,4097,8192,16385};
    const unsigned char tail[]={0xc2,0xa2,0xe4,0xb8,0xad,0xf0,0x9f,0x98,0x80};
    const unsigned char invalid[]={0xef,0xbf,0xbd,0xc0,0xaf,0xe2,0x82,'\r','\n',0xed,0xa0,0x80,0xf0,0x9f};
    char *data=malloc(16385+64);
    assert(data);
    check_positions(data);
    for(size_t k=0;k<sizeof sizes/sizeof *sizes;k++) {
        size_t n=sizes[k];
        memset(data,'a',n);
        if(n>3) { data[n-3]='\r'; data[n-2]='\n'; }
        memcpy(data+n,tail,sizeof tail);
        data[n+sizeof tail]=0;
        assert(voiles_check_encoding("encoding-valid",data,n+sizeof tail));
        memcpy(data+n+sizeof tail,invalid,sizeof invalid);
        size_t end=n+sizeof tail+sizeof invalid;
        data[end]=0;
        assert(!voiles_check_encoding("encoding-invalid",data,end));
        printf("%zu,ok\n",n);
    }
    assert(voiles_check_encoding("encoding-empty","",0));
    free(data);
    return 0;
}
