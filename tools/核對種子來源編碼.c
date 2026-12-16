/* UTF-8：獨立同核心比較來源巡覽、錯誤恢復與行列。 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int voiles_check_encoding(const char *,const char *,size_t);
int main(void) {
    const size_t sizes[]={0,2047,2048,2049,8192,16385};
    const unsigned char tail[]={0xc2,0xa2,0xe4,0xb8,0xad,0xf0,0x9f,0x98,0x80};
    const unsigned char invalid[]={0xef,0xbf,0xbd,0xc0,0xaf,0xe2,0x82,'\r','\n',0xed,0xa0,0x80,0xf0,0x9f};
    char *data=malloc(16385+64);
    assert(data);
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
