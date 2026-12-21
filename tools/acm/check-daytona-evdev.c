#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned tick, next, count;
static struct row {unsigned tick, code, value;} rows[128];
static int fake = 199;

__attribute__((constructor)) static void setup(void) {
    FILE *f = fopen(getenv("PANEL_EVENTS"), "r");
    if (!f) _exit(48);
    while (count < 128 && fscanf(f,"%u %u %u",
        &rows[count].tick,&rows[count].code,&rows[count].value)==3) ++count;
    fclose(f);
}

int open(const char *path, int flags, ...) {
    if (!strcmp(path, "/dev/input/event1")) return fake;
    if (!strncmp(path, "/dev/input/event", 16)) {errno=ENOENT;return -1;}
    int (*real)(const char *, int, ...) = dlsym(RTLD_NEXT, "open");
    int mode=0;
    if (flags & O_CREAT) {
        va_list ap; va_start(ap, flags); mode=va_arg(ap,int); va_end(ap);
    }
    return real(path,flags,mode);
}
int close(int fd) {
    if (fd==fake) return 0;
    int (*real)(int) = dlsym(RTLD_NEXT,"close");
    return real(fd);
}
ssize_t read(int fd, void *buf, size_t len) {
    if (fd!=fake) {
        ssize_t (*real)(int,void *,size_t) = dlsym(RTLD_NEXT,"read");
        return real(fd,buf,len);
    }
    if (next<count && rows[next].tick==tick+1 && len==sizeof(struct input_event)) {
        struct row row=rows[next++];
        struct input_event ev={.type=EV_KEY,.code=row.code,.value=row.value};
        memcpy(buf,&ev,len);
        fprintf(stderr,"panel event %u %u %u\n",row.tick,row.code,row.value);
        return len;
    }
    ++tick;
    errno=EAGAIN;
    return -1;
}
typedef void *ptr;
ptr eglGetDisplay(ptr x) { return (void *)1; }
unsigned eglInitialize(ptr d,int *a,int *b) { *a=1;*b=4;return 1; }
unsigned eglBindAPI(unsigned a) { return 1; }
unsigned eglChooseConfig(ptr d,const int *a,ptr *out,int cap,int *n){ *out=(void *)1;*n=1;return 1; }
ptr eglCreateContext(ptr d,ptr c,ptr s,const int *a){return (void *)1;}
ptr eglCreatePbufferSurface(ptr d,ptr c,const int *a){return (void *)1;}
ptr eglCreateWindowSurface(ptr d,ptr c,ptr s,const int *a){return (void *)1;}
unsigned eglMakeCurrent(ptr d,ptr a,ptr b,ptr c){return 1;}
unsigned eglQuerySurface(ptr d,ptr s,int name,int *v){*v=name==0x3057?496:384;return 1;}
unsigned eglSwapInterval(ptr d,int v){return 1;}
unsigned eglTerminate(ptr d){return 1;}
unsigned eglDestroySurface(ptr d,ptr s){return 1;}
unsigned eglDestroyContext(ptr d,ptr c){return 1;}
const unsigned char *glGetString(unsigned name) { return (const unsigned char *)(name==0x1f03?"":"selector fixture"); }
void glGetIntegerv(unsigned name,int *v){ *v=name==0x0d33?8192:16; }
void glGetShaderiv(unsigned s,unsigned name,int *v){ *v=1; }
void glGetProgramiv(unsigned p,unsigned name,int *v){ *v=1; }
int glGetUniformLocation(unsigned p,const char *name){ return 0; }
unsigned glCreateShader(unsigned kind){return 1;}
unsigned glCreateProgram(void){return 1;}
unsigned glCheckFramebufferStatus(unsigned target){return 0x8cd5;}
unsigned glGetError(void){return 0;}
void glGetShaderPrecisionFormat(unsigned a,unsigned b,int *r,int *p){r[0]=r[1]=127;*p=23;}
static unsigned next_gl=2;
static void gen(int count,unsigned *names){while(count-->0)*names++=next_gl++;}
void glGenTextures(int n,unsigned *p){gen(n,p);}
void glGenBuffers(int n,unsigned *p){gen(n,p);}
void glGenFramebuffers(int n,unsigned *p){gen(n,p);}
void glGenRenderbuffers(int n,unsigned *p){gen(n,p);}
void glActiveTexture() {}
void glAttachShader() {}
void glBindAttribLocation() {}
void glBindBuffer() {}
void glBindFramebuffer() {}
void glBindRenderbuffer() {}
void glBindTexture() {}
void glBlendFunc() {}
void glBufferData() {}
void glClear() {}
void glClearColor() {}
void glClearDepthf() {}
void glCompileShader() {}
void glDeleteBuffers() {}
void glDeleteFramebuffers() {}
void glDeleteProgram() {}
void glDeleteRenderbuffers() {}
void glDeleteShader() {}
void glDeleteTextures() {}
void glDepthFunc() {}
void glDepthMask() {}
void glDisable() {}
void glDisableVertexAttribArray() {}
void glDrawArrays() {}
void glDrawElements() {}
void glEnable() {}
void glEnableVertexAttribArray() {}
void glFinish() {}
void glFlush() {}
void glFramebufferRenderbuffer() {}
void glFramebufferTexture2D() {}
void glGetProgramInfoLog() {}
void glGetShaderInfoLog() {}
void glLinkProgram() {}
void glPixelStorei() {}
void glReadPixels() {}
void glRenderbufferStorage() {}
void glScissor() {}
void glShaderSource() {}
void glTexImage2D() {}
void glTexParameteri() {}
void glTexSubImage2D() {}
void glUniform1f() {}
void glUniform1i() {}
void glUniform2f() {}
void glUniform4f() {}
void glUniform4fv() {}
void glUseProgram() {}
void glVertexAttribPointer() {}
void glViewport() {}