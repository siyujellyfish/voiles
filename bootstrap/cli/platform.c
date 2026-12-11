#define _XOPEN_SOURCE 700
#include <string.h>
#include <unistd.h>
#include "seed_runtime.h"

typedef struct { int argc; char **argv; } Command;
extern int64_t voiles_seed_entry(SeedMachine *);

static const char help[]=
    "用法：voiles <檔案.voil>（單檔靜態檢查）\n"
    "      voiles check <入口.voil>（模組靜態檢查）\n"
    "      voiles run <入口.voil> [-- 程式引數…]（執行並顯示 main 回傳值）\n"
    "      voiles test [專案目錄]（執行 test.voil）\n"
    "      voiles build <入口.voil> -o <執行檔>\n"
    "      voiles pack <入口.voil> -o <獨立執行檔>\n"
    "      voiles --help | --version";

static int execute(Command *cmd,int single) {
    char *self=realpath("/proc/self/exe",NULL);
    if(!self) { perror("voiles"); return 1; }
    char *slash=strrchr(self,'/');
    *slash=0;
    size_t length=strlen(self)+sizeof "/compiler";
    char *path=malloc(length);
    if(!path) { free(self); perror("malloc"); return 1; }
    snprintf(path,length,"%s/compiler",self);
    char *args[]={path,"check-single",cmd->argv[1],NULL};
    if(setenv("VOILES_PUBLIC_CLI","1",1)<0) { perror("setenv"); free(path); free(self); return 1; }
    execv(path,single?args:cmd->argv);
    perror(path); free(path); free(self); return 1;
}

static int64_t platform(void *context,const char *op,const char *arg) {
    Command *cmd=context;
    if(!strcmp(op,"cli_count")) return cmd->argc-1;
    if(!strcmp(op,"cli_first")) return cmd->argc>1 && !strcmp(cmd->argv[1],arg);
    if(!strcmp(op,"cli_third")) return cmd->argc>3 && !strcmp(cmd->argv[3],arg);
    if(!strcmp(op,"cli_option")) return cmd->argc>1 && !strncmp(cmd->argv[1],"--",2);
    if(!strcmp(op,"cli_extension")) {
        int slot=!strcmp(arg,"single")?1:2;
        if(cmd->argc<=slot) return 0;
        const char *base=strrchr(cmd->argv[slot],'/');
        base=base?base+1:cmd->argv[slot];
        const char *ext=strrchr(base,'.');
        return ext && ext!=base && !strcmp(ext,".voil");
    }
    if(!strcmp(op,"cli_action")) {
        if(!strcmp(arg,"help")) { puts(help); return 0; }
        if(!strcmp(arg,"usage")) { fprintf(stderr,"%s\n",help); return 2; }
        if(!strcmp(arg,"arity")) { fputs("用法錯誤：請提供唯一的 .voil 檔案路徑\n",stderr); return 1; }
        if(!strcmp(arg,"entry-extension")) { fputs("用法錯誤：入口必須使用 .voil 副檔名\n",stderr); return 2; }
        if(!strcmp(arg,"single-extension")) { fputs("用法錯誤：來源檔案必須使用 .voil 副檔名\n",stderr); return 1; }
        if(!strcmp(arg,"execute") || !strcmp(arg,"single")) return execute(cmd,!strcmp(arg,"single"));
    }
    fputs("未知的 CLI 宿主操作\n",stderr); exit(1);
}
int main(int argc,char **argv) {
    Command cmd={argc,argv};
    SeedMachine machine={.context=&cmd,.host=platform};
    return (int)voiles_seed_entry(&machine);
}
