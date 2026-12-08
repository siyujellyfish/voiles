#include <errno.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
extern char **environ;

static const char *os_path(Text *s,const char *site) {
    if (memchr(s->data,0,s->size)) fail(site,"運算失敗");
    return (const char *)s->data;
}
static Text *join_text_path(Text *base,Text *tail,const char *site) {
    if (!base->size || (tail->size && tail->data[0]=='/')) return retain(tail);
    Builder builder={0};
    append(&builder,base->data,base->size,site);
    if (base->data[base->size-1]!='/') append(&builder,"/",1,site);
    append(&builder,tail->data,tail->size,site);
    Text *out=finish(&builder,site);
    drop_builder(&builder);
    return out;
}
static int64_t file_size(Text *path,const char *site) {
    struct stat info;
    if (stat(os_path(path,site),&info) || info.st_size<0) fail(site,"運算失敗");
    return info.st_size;
}
static int64_t file_byte(Text *path,int64_t index,const char *site) {
    FILE *f=fopen(os_path(path,site),"rb");
    if (!f) fail(site,"運算失敗");
    int byte=index<0 || fseeko(f,index,SEEK_SET) ? EOF : fgetc(f);
    fclose(f);
    if (byte==EOF) fail(site,"運算失敗");
    return byte;
}
static int64_t write_data(Text *path,const unsigned char *data,size_t len,const char *site) {
    FILE *f=fopen(os_path(path,site),"wb");
    if (!f) fail(site,"運算失敗");
    size_t written=fwrite(data,1,len,f);
    if (fclose(f) || written!=len) fail(site,"運算失敗");
    return 0;
}
static int64_t write_list(Text *path,const int64_t *values,size_t len,const char *site) {
    unsigned char *data=resize(NULL,len ? len : 1,site);
    for (size_t i=0;i<len;++i) {
        if (values[i]<0 || values[i]>255) { free(data); fail(site,"運算失敗"); }
        data[i]=(unsigned char)values[i];
    }
    int64_t result=write_data(path,data,len,site);
    free(data);
    return result;
}
static int64_t run_process(Text *const *args,size_t count,const char *site) {
    char **argv=resize(NULL,(count+1)*sizeof *argv,site);
    for (size_t i=0;i<count;++i) argv[i]=(char *)os_path(args[i],site);
    argv[count]=NULL;
    posix_spawnattr_t attr;
    if (posix_spawnattr_init(&attr)) fail(site,"運算失敗");
    sigset_t defaults;
    sigemptyset(&defaults);
    sigaddset(&defaults,SIGPIPE);
    pid_t child;
    int error=posix_spawnattr_setsigdefault(&attr,&defaults);
    if (!error) error=posix_spawnattr_setflags(&attr,POSIX_SPAWN_SETSIGDEF);
    if (!error) error=posix_spawnp(&child,argv[0],NULL,&attr,argv,environ);
    posix_spawnattr_destroy(&attr);
    free(argv);
    if (error) fail(site,"運算失敗");
    int status;
    while (waitpid(child,&status,0)<0) if (errno!=EINTR) fail(site,"運算失敗");
    if (!WIFEXITED(status)) fail(site,"運算失敗");
    return WEXITSTATUS(status);
}
