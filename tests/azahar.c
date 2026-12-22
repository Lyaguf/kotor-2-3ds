// One scenario per 3DSX launch, with the same driver as the native tests.
#include <3ds.h>
#include <citro3d.h>
#include <stdio.h>
#include <stdlib.h>

#define ROOT "sdmc:/quest-tests/"
int questMain(int argc,char **argv);

// newlib's default temporary directory isn't mounted on 3DS. Keep simultaneously
// open campaign checkpoints distinct; the runner discards the entire test SD.
FILE *__wrap_tmpfile(void) {
    static unsigned serial;
    char path[80];
    snprintf(path,sizeof(path),ROOT "save-%u.bin",serial++);
    return fopen(path,"w+b");
}

_Noreturn void __wrap_abort(void) {
    fprintf(stderr,"Scenario aborted\n");
    exit(EXIT_FAILURE);
}
_Noreturn void __wrap___assert_func(const char *file,int line,const char *function,const char *condition) {
    fprintf(stderr,"%s:%d: %s: %s\n",file,line,function ? function : "",condition);
    __wrap_abort();
}

static void finish(void) {
    fflush(NULL);
    FILE *done=fopen(ROOT "done","w");
    if (done) fclose(done);
}

int main(void) {
    FILE *log=fopen(ROOT "result.log","w");
    if (!log) return EXIT_FAILURE;
    stdout=stderr=log;
    atexit(finish);
    FILE *input=fopen(ROOT "edition.txt","r");
    char edition[16];
    if (!input || fscanf(input,"%15s",edition)!=1) return EXIT_FAILURE;
    fclose(input);
    char path[80];
    snprintf(path,sizeof(path),ROOT "%s.plt",edition);
    gfxInitDefault();
    osSetSpeedupEnable(true);
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return EXIT_FAILURE;
    char *args[]={"quest",path,edition,NULL};
    int result=questMain(3,args);
    fflush(log);
    C3D_Fini();
    gfxExit();
    return result;
}
