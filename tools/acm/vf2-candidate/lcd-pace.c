#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <limits.h>
#include <linux/input.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

enum {frame_capacity=6000,trace_capacity=16000,edge_capacity=8500};
struct transition { unsigned tid,kind,yoffset,line_before,line_after; int result; uint64_t start,end; };
struct frame { uint64_t clear_start,clear_end,clear_cpu,swap_start,swap_end; int pace_period,pace_error,pace_correction; };
static struct frame frames[frame_capacity],pending;
static struct transition events[trace_capacity],edges[edge_capacity];
static uint64_t polls[frame_capacity];
static unsigned present_count,edge_count,poll_count,expected_presents;
static _Atomic unsigned event_count;
static atomic_bool stop;
static int monitor_started,monitor_error,monitor_affinity,monitor_priority;
static const volatile uint32_t *dsi_regs;
static _Atomic unsigned dsi_total;
static unsigned dsi_front;
static atomic_int lcd_period_ns=17386300;
static atomic_int pan_phase_ns=INT_MAX;
static int pace_period_ns=17386300,pace_error_ns=INT_MAX,pace_correction_ns;
static pthread_t monitor;
static int first_evdev=-1,trace_input;
static _Thread_local unsigned fbo,tid;
static int (*next_ioctl)(int,unsigned long,...);
static unsigned scanline(void);

static uint64_t time_ns(clockid_t clock){
    struct timespec t;
    if(clock_gettime(clock,&t))abort();
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static unsigned thread_id(void){
    if(!tid)tid=(unsigned)syscall(SYS_gettid);
    return tid;
}

int ioctl(int fd,unsigned long request,...){
    if(!next_ioctl)next_ioctl=dlsym(RTLD_NEXT,"ioctl");
    va_list args;
    va_start(args,request);
    void *arg=va_arg(args,void*);
    va_end(args);
    if(request!=FBIOPAN_DISPLAY&&request!=FBIO_WAITFORVSYNC)return next_ioctl(fd,request,arg);
    const uint64_t start=time_ns(CLOCK_MONOTONIC);
    const unsigned total=atomic_load_explicit(&dsi_total,memory_order_acquire);
    const unsigned before=total?scanline():0;
    const int result=next_ioctl(fd,request,arg);
    const int error=errno;
    const uint64_t end=time_ns(CLOCK_MONOTONIC);
    const unsigned after=total?scanline():0;
    if(request==FBIOPAN_DISPLAY&&result==0&&total==868){
        const int period=atomic_load_explicit(&lcd_period_ns,memory_order_relaxed);
        int phase=(int)((int64_t)after*period/868)-period/2-109355;
        if(phase < -period/2)phase+=period;
        if(phase > period/2)phase-=period;
        atomic_store_explicit(&pan_phase_ns,phase,memory_order_relaxed);
    }
    const unsigned index=atomic_fetch_add_explicit(&event_count,1,memory_order_relaxed);
    if(index<trace_capacity)events[index]=(struct transition){
        thread_id(),request==FBIOPAN_DISPLAY?1:2,
        request==FBIOPAN_DISPLAY&&arg?((const struct fb_var_screeninfo*)arg)->yoffset:0,before,after,result,start,end};
    errno=error;
    return result;
}

void glBindFramebuffer(unsigned target,unsigned framebuffer){
    static void (*fn)(unsigned,unsigned);
    if(!fn)fn=dlsym(RTLD_NEXT,"glBindFramebuffer");
    fn(target,framebuffer);
    if(target==0x8d40)fbo=framebuffer;
}
void glClear(unsigned flags){
    static void (*fn)(unsigned);
    if(!fn)fn=dlsym(RTLD_NEXT,"glClear");
    if(fbo||!(flags&0x4000)){fn(flags);return;}
    const uint64_t start=time_ns(CLOCK_MONOTONIC),cpu=time_ns(CLOCK_THREAD_CPUTIME_ID);
    fn(flags);
    const uint64_t end=time_ns(CLOCK_MONOTONIC),spent=time_ns(CLOCK_THREAD_CPUTIME_ID)-cpu;
    if(end-start>pending.clear_end-pending.clear_start){
        pending.clear_start=start;
        pending.clear_end=end;
        pending.clear_cpu=spent;
    }
}

__attribute__((constructor)) static void configure_trace(void){
    trace_input=getenv("R270_PRESENT_CSV")!=NULL;
}

ssize_t read(int fd,void *buf,size_t bytes){
    static ssize_t (*fn)(int,void *,size_t);
    if(!fn)fn=dlsym(RTLD_NEXT,"read");
    ssize_t result=fn(fd,buf,bytes);
    int error=errno;
    if(trace_input&&bytes==sizeof(struct input_event)&&((result<0&&error==EAGAIN)||result>0)){
        if(first_evdev<0){
            char path[48],target[96];
            snprintf(path,sizeof(path),"/proc/self/fd/%d",fd);
            const int n=readlink(path,target,sizeof(target)-1);
            if(n>0){
                target[n]=0;
                if(!strncmp(target,"/dev/input/event",16))first_evdev=fd;
            }
        }
        if(fd==first_evdev){
            if(poll_count<frame_capacity)polls[poll_count++]=time_ns(CLOCK_MONOTONIC);
            if(result>0){result=-1;error=EAGAIN;}
        }
    }
    errno=error;
    return result;
}

static unsigned scanline(void){
    unsigned line=(dsi_regs[0x2e0/4]&8191)+dsi_front;
    if(line>=dsi_total)line-=dsi_total;
    return line;
}

static int open_scanline(void){
    const int mem=open("/dev/mem",O_RDONLY|O_SYNC|O_CLOEXEC);
    if(mem<0)return errno;
    void *dsi=mmap(NULL,4096,PROT_READ,MAP_SHARED,mem,0x01ca0000);
    const int error=errno;
    close(mem);
    if(dsi==MAP_FAILED)return error;
    dsi_regs=dsi;
    const uint32_t s0=dsi_regs[0x018/4],s1=dsi_regs[0x01c/4];
    const unsigned active=s1&0xfff;
    const unsigned back=((s0>>16)&0xfff)+(s0&0xfff);
    const unsigned total=(s1>>16)&0x1fff;
    if(active!=800||total!=868||total<active+back)return EINVAL;
    dsi_front=total-active-back;
    atomic_store_explicit(&dsi_total,total,memory_order_release);
    return 0;
}

static void *monitor_vblank(void *unused){
    (void)unused;
    cpu_set_t mask;
    CPU_ZERO(&mask);
    CPU_SET(3,&mask);
    monitor_affinity=sched_setaffinity(0,sizeof(mask),&mask);
    monitor_priority=setpriority(PRIO_PROCESS,thread_id(),9);
    unsigned prev=scanline();
    uint64_t previous=time_ns(CLOCK_MONOTONIC);
    uint64_t fit_start=0;
    while(!atomic_load_explicit(&stop,memory_order_relaxed)){
        // Fixed-rate sampling avoids a wait ioctl and does not assume a software pacing phase.
        const uint64_t wake=time_ns(CLOCK_MONOTONIC)+400000;
        const struct timespec until={(time_t)(wake/1000000000),wake%1000000000};
        clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&until,NULL);
        const unsigned line=scanline();
        const uint64_t after=time_ns(CLOCK_MONOTONIC);
        if(prev>line&&prev-line>dsi_total/2){
            const uint64_t nominal=(uint64_t)line*20030;
            const uint64_t last_wrap=after>nominal&&after-nominal>previous?after-nominal:after;
            if(line<=60&&after-previous<=2000000){
                if(!fit_start)fit_start=last_wrap;
                const uint64_t span=last_wrap-fit_start;
                if(span>=1100000000){
                    const int period=atomic_load_explicit(&lcd_period_ns,memory_order_relaxed);
                    const uint64_t frames=(span+period/2)/period;
                    const int measured=(int)(span/frames);
                    if(measured>17370000&&measured<17400000)
                        atomic_store_explicit(&lcd_period_ns,(3*period+measured)/4,memory_order_relaxed);
                    fit_start=last_wrap;
                }
            }
            if(edge_count<edge_capacity)edges[edge_count++]=(struct transition){thread_id(),3,0,prev,line,0,previous,last_wrap};
        }
        prev=line;
        previous=after;
    }
    return NULL;
}

#include <poll.h>
#include <signal.h>
#include <sys/wait.h>

static void lcd_start_failed(const char *reason){
    fprintf(stderr,"R274 display guardian did not arm: %s\n",reason);
    // The launcher verifies hardware restore before retrying with stock timing.
    _exit(77);
}

static void arm_lcd(void){
    const char *request=getenv("R274_REQUEST"),*ready=getenv("R274_READY");
    if(request||ready){
        if(!request||!ready)lcd_start_failed("missing session handshake path");
        const int fd=open(request,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        if(fd<0){perror("R274 request LCD timing");lcd_start_failed("cannot request timing");}
        close(fd);
        const uint64_t deadline=time_ns(CLOCK_MONOTONIC)+2000000000ull;
        const struct timespec interval={0,2000000};
        do {
            if(access(ready,F_OK)==0)return;
            nanosleep(&interval,NULL);
        } while(time_ns(CLOCK_MONOTONIC)<deadline);
        lcd_start_failed("session did not acknowledge");
    }
    const char *guardian=getenv("R274_GUARDIAN");
    if(!guardian)return;
    const char *lease=getenv("R274_LEASE"),*receipt=getenv("R274_RECEIPT");
    if(!lease||!receipt)lcd_start_failed("missing lease or receipt path");
    int gate[2];
    if(pipe(gate)){perror("R274 acknowledgement pipe");lcd_start_failed("pipe failed");}
    char pid[32],fd[32];
    snprintf(pid,sizeof(pid),"%ld",(long)getpid());
    snprintf(fd,sizeof(fd),"%d",gate[1]);
    pid_t child=fork();
    if(child==0){
        close(gate[0]);
        execl(guardian,guardian,pid,fd,lease,receipt,(char*)0);
        perror("R274 exec guardian");
        _exit(127);
    }
    close(gate[1]);
    if(child<0){perror("R274 fork guardian");lcd_start_failed("fork failed");}
    struct pollfd p={gate[0],POLLIN,0};
    const uint64_t deadline=time_ns(CLOCK_MONOTONIC)+2000000000ull;
    int result;
    do {
        const uint64_t now=time_ns(CLOCK_MONOTONIC);
        const int remaining=now<deadline?(int)((deadline-now+999999)/1000000):0;
        result=poll(&p,1,remaining);
    } while(result<0&&errno==EINTR&&time_ns(CLOCK_MONOTONIC)<deadline);
    char ok=0;
    ssize_t count=0;
    if(result>0)do { count=read(gate[0],&ok,1); } while(count<0&&errno==EINTR);
    if(result<0)perror("R274 poll guardian");
    close(gate[0]);
    if(result>0&&count==1&&ok=='1')return;
    // The independent guardian restores registers and releases its lease when
    // this process exits. The launcher waits for stock verification.
    if(result==0)lcd_start_failed("acknowledgement timed out");
    if(result<0)lcd_start_failed("acknowledgement poll failed");
    if(count==0){
        int status;
        const pid_t waited=waitpid(child,&status,WNOHANG);
        if(waited==child&&WIFEXITED(status))
            fprintf(stderr,"R274 display guardian exit status %d\n",WEXITSTATUS(status));
        lcd_start_failed("guardian closed the acknowledgement pipe");
    }
    lcd_start_failed("invalid acknowledgement");
}

int vf2_display_pace_period_ns(void){
    pace_period_ns=atomic_load_explicit(&lcd_period_ns,memory_order_relaxed);
    pace_error_ns=atomic_exchange_explicit(&pan_phase_ns,INT_MAX,memory_order_relaxed);
    pace_correction_ns=pace_error_ns==INT_MAX?0:-pace_error_ns/16;
    if(pace_correction_ns>200000)pace_correction_ns=200000;
    if(pace_correction_ns< -200000)pace_correction_ns=-200000;
    return pace_period_ns+pace_correction_ns;
}

unsigned eglSwapBuffers(void *display,void *surface){
    static unsigned (*fn)(void *,void *);
    if(!fn)fn=dlsym(RTLD_NEXT,"eglSwapBuffers");
    if(present_count==0)arm_lcd();
    if(present_count==0&&getenv("R270_EDGE_MONITOR")){
        const char *limit=getenv("R270_EXPECTED_PRESENTS");
        expected_presents=limit?(unsigned)strtoul(limit,NULL,10):0;
        monitor_error=open_scanline();
        monitor_started=!monitor_error&&pthread_create(&monitor,NULL,monitor_vblank,NULL)==0;
    }
    if(monitor_error){
        fprintf(stderr,"R276 passive scanline monitor failed: %d\n",monitor_error);
        lcd_start_failed("scanline monitor failed");
    }
    pending.pace_period=pace_period_ns;
    pending.pace_error=pace_error_ns;
    pending.pace_correction=pace_correction_ns;
    pending.swap_start=time_ns(CLOCK_MONOTONIC);
    const unsigned ret=fn(display,surface);
    pending.swap_end=time_ns(CLOCK_MONOTONIC);
    if(ret&&present_count<frame_capacity)frames[present_count++]=pending;
    pending=(struct frame){0};
    if(monitor_started&&expected_presents&&present_count==expected_presents){
        atomic_store_explicit(&stop,1,memory_order_relaxed);
        pthread_join(monitor,NULL);
    }
    return ret;
}

__attribute__((destructor)) static void report(void){
    if(monitor_started&&(!expected_presents||present_count!=expected_presents)){
        atomic_store_explicit(&stop,1,memory_order_relaxed);
        pthread_join(monitor,NULL);
    }
    const char *path=getenv("R270_PRESENT_CSV");
    const char *event_path=getenv("R270_IOCTL_CSV");
    if(!path||!event_path)return;
    FILE *out=fopen(path,"w");
    if(!out)return;
    fputs("present,clear_start_ns,clear_end_ns,clear_cpu_ns,swap_start_ns,swap_end_ns,poll_ns,pace_period_ns,pace_error_ns,pace_correction_ns\n",out);
    for(unsigned i=0;i<present_count;i++){
        const struct frame *r=&frames[i];
        fprintf(out,"%u,%llu,%llu,%llu,%llu,%llu,%llu,%d,%d,%d\n",i+1,(unsigned long long)r->clear_start,
            (unsigned long long)r->clear_end,(unsigned long long)r->clear_cpu,(unsigned long long)r->swap_start,
            (unsigned long long)r->swap_end,(unsigned long long)(i<poll_count?polls[i]:0),r->pace_period,r->pace_error,r->pace_correction);
    }
    fclose(out);
    out=fopen(event_path,"w");
    if(!out)return;
    fputs("tid,kind,yoffset,line_before,line_after,result,start_ns,end_ns\n",out);
    const unsigned count=atomic_load_explicit(&event_count,memory_order_relaxed);
    for(unsigned i=0;i<count+edge_count;i++){
        if(i<count&&i>=trace_capacity)continue;
        const struct transition *r=i<count?&events[i]:&edges[i-count];
        fprintf(out,"%u,%u,%u,%u,%u,%d,%llu,%llu\n",r->tid,r->kind,r->yoffset,r->line_before,r->line_after,r->result,
            (unsigned long long)r->start,(unsigned long long)r->end);
    }
    fclose(out);
    fprintf(stderr,"R270 trace %u presents %u polls %u ioctl %u edges monitor %d %d %d %d\n",
            present_count,poll_count,count,edge_count,monitor_started,monitor_error,monitor_affinity,monitor_priority);
}
