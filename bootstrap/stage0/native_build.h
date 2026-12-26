/* Linux 種子命令；編譯及連結皆在目的檔所在檔案系統的獨立目錄完成。 */
#define VOILES_SEED_NATIVE_BUILD
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
extern char **environ;
#include <sys/wait.h>
#include <unistd.h>
#ifdef VOILES_DIAGNOSTIC
#include "platform_unit.h"
#endif

static char *join_path(const char *base,const char *tail) {
    size_t a=strlen(base), b=strlen(tail);
    if(a>SIZE_MAX-b-2) return NULL;
    char *path=malloc(a+b+2);
    if(path) snprintf(path,a+b+2,"%s/%s",base,tail);
    return path;
}
static char *parent_dir(char *path) {
    char *slash=strrchr(path,'/');
    if(!slash) return ".";
    if(slash==path) return "/";
    *slash=0;
    return path;
}
/* 連結器的啟動錯誤、非零退出和訊號終止須分別回報。
   產碼與執行仍由各自的子程序負責語言診斷。 */
static int invoke(char *const args[],int output,int linking) {
    pid_t pid;
    if(linking) {
        int cause=posix_spawnp(&pid,args[0],NULL,NULL,args,environ);
        if(cause) {
            fprintf(stderr,"無法啟動 %s：%s (os error %d)\n",args[0],strerror(cause),cause);
            return 1;
        }
    } else {
        pid=fork();
        if(pid==-1) {perror("fork"); return 1;}
    }
    if(pid==0) {
        if(output>=0 && dup2(output,STDOUT_FILENO)==-1) {perror("dup2");_exit(1);}
        /* 只有產碼子程序使用編譯期診斷。系統編譯器與使用者程式不繼承此設定。 */
        if(output>=0 && setenv("VOILES_PROGRAM_DIAGNOSTICS","1",1)<0) { perror("setenv"); _exit(1); }
        execvp(args[0],args);
        perror(args[0]); _exit(1);
    }
#ifdef VOILES_DIAGNOSTIC
    ChildWait child={.pid=pid};
    int cause=(int)run_segments((SegmentRun){.frame=&child,.step=wait_segment});
    if(cause) { errno=cause; perror("waitpid"); return 1; }
    int status=child.status;
#else
    int status;
    while(waitpid(pid,&status,0)==-1) if(errno!=EINTR) {perror("waitpid");return 1;}
#endif
    if(WIFEXITED(status) && WEXITSTATUS(status)==0) return 0;
    if(linking) {
        if(WIFSIGNALED(status)) fprintf(stderr,"原生建置失敗（signal: %d）\n",WTERMSIG(status));
        else fprintf(stderr,"原生建置失敗（exit status: %d）\n",WEXITSTATUS(status));
    }
    return 1;
}
typedef enum { BUILD, PACK, RUN, TEST } NativeMode;

typedef struct {
    char *input,*output,**arguments;
    size_t count;
    NativeMode mode;
    char *self,*dir,*source_path,*exe;
} NativeBuild;

static int native_extension(const NativeBuild *b) {
    const char *ext=strrchr(b->input,'.');
    return ext && !strcmp(ext,".voil");
}
static int native_invalid(void) {
    fputs("入口必須使用 .voil 副檔名\n",stderr);
    return 1;
}
static int native_prepare(NativeBuild *b) {
    b->self=realpath("/proc/self/exe",NULL);
    char *dest=b->output ? strdup(b->output) : NULL;
    const char *temp=getenv("TMPDIR");
    char *parent=b->output ? (dest ? realpath(parent_dir(dest),NULL) : NULL)
                           : realpath(temp && *temp ? temp : "/tmp",NULL);
    char *dir=parent ? join_path(parent,".voiles-seed-XXXXXX") : NULL;
    free(parent);
    free(dest);
    if(!b->self || !dir || !mkdtemp(dir)) {
        perror("種子建置目錄"); free(dir); return 1;
    }
    /* 只有本次成功建立的目錄才能在離開時移除。 */
    b->dir=dir;
    b->source_path=join_path(dir,"program.c");
    b->exe=join_path(dir,"program");
    if(!b->source_path || !b->exe) {perror("malloc");return 1;}
    return 0;
}
static int native_generate(const NativeBuild *b) {
    int fd=open(b->source_path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    if(fd<0) {perror(b->source_path);return 1;}
    char *generate[]={b->self,"emit-c",b->input,NULL};
    int failed=invoke(generate,fd,0);
    if(close(fd)<0 && !failed) {perror(b->source_path);return 1;}
    return failed;
}
static int native_link(NativeBuild *b,char *flag) {
    char *cc[]={"cc","-std=c11","-O2","-I",parent_dir(b->self),"-x","c","-o",b->exe,
                b->source_path,flag,NULL};
    return invoke(cc,-1,1);
}
static int native_publish(const NativeBuild *b) {
    if(link(b->exe,b->output)==0) return 0;
    int cause=errno;
    fprintf(stderr,"無法建立輸出 %s：%s (os error %d)\n",b->output,strerror(cause),cause);
    return 1;
}
static int native_execute(const NativeBuild *b,int test) {
    /* count 取自已驗證的 argc。保留空字串、引數順序和最後的 NULL。 */
    char **command=calloc(b->count+2,sizeof *command);
    if(!command) {perror("calloc");return 1;}
    command[0]=b->exe;
    if(b->count) memcpy(command+1,b->arguments,b->count*sizeof *b->arguments);
    int failed=1;
    if(test && setenv("VOILES_TEST_ENTRY",b->input,1)<0) perror("setenv");
    else failed=invoke(command,-1,0);
    free(command);
    return failed;
}

#ifdef VOILES_NATIVE_DRIVER
#include "seed_machine.h"
extern int64_t voiles_native_build_entry(SeedMachine *);
static int64_t native_driver_host(void *context,const char *op,const char *key) {
    NativeBuild *b=context;
    if(!strcmp(op,"driver_fact")) {
        if(!strcmp(key,"extension")) return native_extension(b);
        if(!strcmp(key,"pack")) return b->mode==PACK;
        if(!strcmp(key,"run")) return b->mode==RUN;
        if(!strcmp(key,"test")) return b->mode==TEST;
        if(!strcmp(key,"output")) return b->output!=NULL;
        abort();
    }
    if(strcmp(op,"driver_step")) abort();
    if(!strcmp(key,"invalid")) return native_invalid();
    if(!strcmp(key,"prepare")) return native_prepare(b);
    if(!strcmp(key,"generate")) return native_generate(b);
    if(!strcmp(key,"static")) return native_link(b,"-static");
    if(!strcmp(key,"runnable")) return native_link(b,"-DVOILES_RUN");
    if(!strcmp(key,"suite")) return native_link(b,"-DVOILES_TEST");
    if(!strcmp(key,"ordinary")) return native_link(b,NULL);
    if(!strcmp(key,"publish")) return native_publish(b);
    if(!strcmp(key,"test_entry")) return native_execute(b,1);
    if(!strcmp(key,"execute")) return native_execute(b,0);
    abort();
}
static int native_driver(NativeBuild *b) {
    SeedMachine machine={.context=b,.host=native_driver_host};
    return (int)voiles_native_build_entry(&machine);
}
#else
static int native_driver(NativeBuild *b) {
    if(!native_extension(b)) return native_invalid();
    if(native_prepare(b) || native_generate(b)) return 1;
    char *flag=b->mode==PACK ? "-static" : b->mode==RUN ? "-DVOILES_RUN" :
               b->mode==TEST ? "-DVOILES_TEST" : NULL;
    if(native_link(b,flag)) return 1;
    if(b->output) return native_publish(b);
    return native_execute(b,b->mode==TEST);
}
#endif

static int native_command(char *input,char *output,NativeMode mode,char **arguments,size_t count) {
    NativeBuild b={.input=input,.output=output,.mode=mode,.arguments=arguments,.count=count};
    int failed=native_driver(&b);
    if(b.exe) unlink(b.exe);
    if(b.source_path) unlink(b.source_path);
    if(b.dir) rmdir(b.dir);
    free(b.source_path);free(b.exe);free(b.dir);free(b.self);
    return failed;
}
