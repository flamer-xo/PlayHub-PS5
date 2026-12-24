// Trofy read-only process shims. GPL-3.0-or-later.
// Lifecycle/TLS/splash ABI adapted from ps5-homebrew-ui by BlackBearReloaded.
// No startup log files, rotating logs, shader cache, temporary files or popen.
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

extern int sceKernelUsleep(uint32_t microseconds);
extern int __real_sceKernelDebugOutText(int channel, const char* text);
extern int __real_sceSystemServiceHideSplashScreen(void);

__attribute__((noreturn)) void catchReturnFromMain(int status) {
    (void)status;
    for (;;) sceKernelUsleep(100000);
}
void hui_glapi_tls_context_init(void) __asm__("_ZTH23_mesa_glapi_tls_Context");
void hui_glapi_tls_context_init(void) {}
// Optional native-title toast. A missing export must never become a null call.
// ABI is the SDK hello_world notify_request_t; no files or permission APIs.
struct TrofyNotifyRequest { char reserved[45]; char message[3075]; };
extern int sceKernelSendNotificationRequest(int,struct TrofyNotifyRequest*,size_t,int)
    __attribute__((weak));
__attribute__((noreturn)) void __assert(const char* function, const char* file,
                                       int line, const char* expression) {
    const char* basename=file?strrchr(file,'/'):NULL;
    basename=basename?basename+1:file?file:"unknown";
    char message[768];
    snprintf(message,sizeof message,
             "Play Hub: falha interna\n%.96s:%d\n%.180s\n%.220s\ncaller=%p",
             basename,line,function?function:"unknown",expression?expression:"unknown",
             __builtin_return_address(0));
    __real_sceKernelDebugOutText(0,message);
    if(sceKernelSendNotificationRequest) {
        struct TrofyNotifyRequest request={0};
        snprintf(request.message,sizeof request.message,"%s",message);
        (void)sceKernelSendNotificationRequest(0,&request,sizeof request,0);
    }
    // Do not continue execution after a failed invariant or disable assertions.
    abort();
}
int mkstemps(char* name, int suffix) { (void)name; (void)suffix; errno=EPERM; return -1; }
int mkstemp(char* name) { (void)name; errno=EPERM; return -1; }
int isatty(int descriptor) { (void)descriptor; errno=ENOTTY; return 0; }
static int splash_released;
void hui_release_splash(void) { splash_released=1; }
int __wrap_sceSystemServiceHideSplashScreen(void) {
    return splash_released ? __real_sceSystemServiceHideSplashScreen() : 0;
}
int __wrap_sceKernelDebugOutText(int channel, const char* text) {
    return __real_sceKernelDebugOutText(channel,text);
}
void openlog(const char* identifier,int option,int facility) {
    (void)identifier; (void)option; (void)facility;
}
FILE* popen(const char* command,const char* mode) {
    (void)command; (void)mode; errno=EPERM; return NULL;
}
int pclose(FILE* stream) { (void)stream; errno=EPERM; return -1; }
// Link-time barriers also apply to the statically linked graphics dependencies.
// A library's optional cache fails normally instead of touching persistent data.
int __wrap_open(const char* path,int flags,...) {
    (void)path; (void)flags; errno=EPERM; return -1;
}
FILE* __wrap_fopen(const char* path,const char* mode) {
    (void)path; (void)mode; errno=EPERM; return NULL;
}
FILE* __wrap_freopen(const char* path,const char* mode,FILE* stream) {
    (void)path; (void)mode; (void)stream; errno=EPERM; return NULL;
}
int __wrap_unlink(const char* path) { (void)path; errno=EPERM; return -1; }
int __wrap_remove(const char* path) { (void)path; errno=EPERM; return -1; }
int __wrap_rename(const char* from,const char* to) { (void)from; (void)to; errno=EPERM; return -1; }
int __wrap_mkdir(const char* path,mode_t mode) { (void)path; (void)mode; errno=EPERM; return -1; }
int __wrap_rmdir(const char* path) { (void)path; errno=EPERM; return -1; }
int __wrap_chmod(const char* path,mode_t mode) { (void)path; (void)mode; errno=EPERM; return -1; }
int __wrap_fchmod(int descriptor,mode_t mode) { (void)descriptor; (void)mode; errno=EPERM; return -1; }
int __wrap_fchown(int descriptor,uid_t uid,gid_t gid) { (void)descriptor; (void)uid; (void)gid; errno=EPERM; return -1; }
int __wrap_chown(const char* path,uid_t uid,gid_t gid) { (void)path; (void)uid; (void)gid; errno=EPERM; return -1; }
int __wrap_truncate(const char* path,off_t length) { (void)path; (void)length; errno=EPERM; return -1; }
int __wrap_ftruncate(int descriptor,off_t length) { (void)descriptor; (void)length; errno=EPERM; return -1; }
// No environment-controlled shader-cache path is visible to this app's code.
char* __wrap_getenv(const char* name) { (void)name; return NULL; }
// No subprocess or file-descriptor escape through optional compiler helpers.
int __wrap_system(const char* command) { (void)command; errno=EPERM; return -1; }
FILE* __wrap_fdopen(int descriptor,const char* mode) {
    (void)descriptor; (void)mode; errno=EPERM; return NULL;
}
ssize_t __wrap_write(int descriptor,const void* data,size_t length) {
    (void)descriptor; (void)data; (void)length; errno=EPERM; return -1;
}
ssize_t __wrap_pwrite(int descriptor,const void* data,size_t length,off_t offset) {
    (void)descriptor; (void)data; (void)length; (void)offset; errno=EPERM; return -1;
}
