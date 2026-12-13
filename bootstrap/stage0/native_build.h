/* Linux 種子命令；編譯及連結皆在目的檔所在檔案系統的獨立目錄完成。 */
#define VOILES_SEED_NATIVE_BUILD
#include <errno.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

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
static int invoke(char *const args[],int output) {
    pid_t pid=fork();
    if(pid==-1) {perror("fork"); return 1;}
    if(pid==0) {
        if(output>=0 && dup2(output,STDOUT_FILENO)==-1) {perror("dup2");_exit(1);}
        /* 只有產碼子程序使用編譯期診斷。系統編譯器與使用者程式不繼承此設定。 */
        if(output>=0 && setenv("VOILES_PROGRAM_DIAGNOSTICS","1",1)<0) { perror("setenv"); _exit(1); }
        execvp(args[0],args);
        perror(args[0]); _exit(1);
    }
    int status;
    while(waitpid(pid,&status,0)==-1) if(errno!=EINTR) {perror("waitpid");return 1;}
    return !WIFEXITED(status) || WEXITSTATUS(status)!=0;
}
typedef enum { BUILD, PACK, RUN, TEST } NativeMode;

static int native_command(char *input,char *output,NativeMode mode,char **arguments) {
    const char *ext=strrchr(input,'.');
    if(!ext || strcmp(ext,".voil")) {fputs("入口必須使用 .voil 副檔名\n",stderr);return 1;}
    char *self=realpath("/proc/self/exe",NULL);
    char *dest=output ? strdup(output) : NULL;
    const char *temp=getenv("TMPDIR");
    char *parent=output ? (dest ? realpath(parent_dir(dest),NULL) : NULL)
                        : realpath(temp && *temp ? temp : "/tmp",NULL);
    char *dir=parent ? join_path(parent,".voiles-seed-XXXXXX") : NULL;
    free(parent);
    if(!self || !dir || !mkdtemp(dir)) {
        perror("種子建置目錄"); free(self); free(dest); free(dir); return 1;
    }
    char *source_path=join_path(dir,"program.c");
    char *exe=join_path(dir,"program");
    int failed=1, fd=-1;
    if(!source_path || !exe) {perror("malloc");goto done;}
    fd=open(source_path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    if(fd<0) {perror(source_path);goto done;}
    char *generate[]={self,"emit-c",input,NULL};
    if(invoke(generate,fd)) goto done;
    if(close(fd)<0) {fd=-1;perror(source_path);goto done;}
    fd=-1;
    const char *flag=mode==PACK ? "-static" : mode==RUN ? "-DVOILES_RUN" :
                     mode==TEST ? "-DVOILES_TEST" : NULL;
    char *cc[]={"cc","-std=c11","-O2","-I",parent_dir(self),"-x","c","-o",exe,
                source_path,(char *)flag,NULL};
    if(invoke(cc,-1)) goto done;
    if(output) {
        if(link(exe,output)<0) {
            int cause=errno;
            fprintf(stderr,"無法建立輸出 %s：%s (os error %d)\n",output,strerror(cause),cause);
            goto done;
        }
        failed=0;
    } else {
        size_t count=0;
        while(arguments && arguments[count]) ++count;
        char **command=calloc(count+2,sizeof *command);
        if(!command) {perror("calloc");goto done;}
        command[0]=exe;
        for(size_t i=0;i<count;i++) command[i+1]=arguments[i];
        if(mode==TEST && setenv("VOILES_TEST_ENTRY",input,1)<0) perror("setenv");
        else failed=invoke(command,-1);
        free(command);
    }
done:
    if(fd>=0) close(fd);
    if(exe) unlink(exe);
    if(source_path) unlink(source_path);
    rmdir(dir);
    free(source_path);free(exe);free(dir);free(dest);free(self);
    return failed;
}
