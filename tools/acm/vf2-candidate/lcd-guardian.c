#define _GNU_SOURCE
#include <sys/mman.h>
#include <sys/wait.h>
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SAVED 0x033e0320u
#define TRIAL 0x03640320u
#define TIMING 7
static volatile uint32_t *dsi;
static volatile sig_atomic_t stop;
static void finish(int sig){(void)sig;stop=1;}
static int64_t ns(void){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (int64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static unsigned line(void){return dsi[0x2e0/4]&0x1fff;}
static void pause_scan(void){const struct timespec t={0,50000};nanosleep(&t,0);}
static int blank(uint32_t expected,int64_t budget){
    int64_t until=ns()+budget;
    while(ns()<until && dsi[TIMING]==expected){
        unsigned l=line();
        // Raw DSI scan counter; lines 805..809 are beyond active video
        // and remain inside the original as well as the trial total.
        if(l>=805&&l<=809)return 1;
        // Sleep until just before the blank; sub-millisecond sleeps
        // can overshoot the narrow flip window on this kernel.
        if(l<795||l>809)pause_scan();
    }
    return 0;
}
#include <stdlib.h>
#include <sys/stat.h>
#include <errno.h>
static int alive(pid_t pid){
    if(kill(pid,0)<0)return 0;
    char path[60],state=0;
    snprintf(path,sizeof(path),"/proc/%ld/stat",(long)pid);
    FILE *f=fopen(path,"r");
    if(!f)return 0;
    char s[350];
    if(fgets(s,sizeof(s),f)){
        char *end=strrchr(s,')');
        if(end&&end[1]==' ')state=end[2];
    }
    fclose(f);
    return state&&state!='Z'&&state!='X';
}
static const struct {unsigned block,word;uint32_t normal;} registers[]={
 {1,0x000,0x80000000},{1,0x040,0x81000000},{1,0x044,0xf0000004},
 {1,0x048,0x01df031f},{1,0x04c,0},{1,0x050,0},{1,0x054,0},
 {2,0x010,0x92006200},{2,0x040,0x90c0042c},{2,0x118,0x84000000},{2,0x168,0x84008001},
 {0,0x014,0x00003327},{0,0x018,0x00080009},{0,0x01c,SAVED}
};
static volatile uint32_t *mmio[3];
static int check(void){
    unsigned n=0;
    for(unsigned i=0;i<sizeof(registers)/sizeof(registers[0]);++i){
        uint32_t val=mmio[registers[i].block][registers[i].word/4];
        if(val!=registers[i].normal){
            printf("Mismatch block=%u offset=%03x value=%08x expected=%08x\n",
                registers[i].block,registers[i].word,val,registers[i].normal);
            ++n;
        }
    }
    printf("VERIFY %s registers=14 timing=%08x\n",n?"FAIL":"PASS",dsi[TIMING]);
    return n==0;
}
static int map(int writable){
    int fd=open("/dev/mem",(writable?O_RDWR:O_RDONLY)|O_SYNC|O_CLOEXEC);
    if(fd<0)return 0;
    const off_t base[]={0x01ca0000,0x01c0c000,0x01c20000};
    for(unsigned i=0;i<3;i++){
        void *p=mmap(0,4096,PROT_READ|((i==0&&writable)?PROT_WRITE:0),MAP_SHARED,fd,base[i]);
        if(p==MAP_FAILED){close(fd);return 0;}
        mmio[i]=p;
    }
    close(fd);
    dsi=mmio[0];
    return 1;
}
static void protect_from_oom(void){
    // The game forks this guardian. Change only the guardian's score.
    const char score[]="-1000\n";
    const int fd=open("/proc/self/oom_score_adj",O_WRONLY|O_CLOEXEC);
    if(fd<0||write(fd,score,sizeof(score)-1)!=(ssize_t)(sizeof(score)-1))
        fprintf(stderr,"VF2: could not protect lcd-guardian (PID %ld) from the OOM killer\n",(long)getpid());
    if(fd>=0)close(fd);
}
int main(int argc,char **argv){
    const int verify=argc==2&&!strcmp(argv[1],"verify");
    const int session=argc==7&&!strcmp(argv[1],"on-session");
    if(!verify&&!session&&argc!=5)return 2;
    if(!verify)protect_from_oom();
    setvbuf(stdout,0,_IONBF,0);
    signal(SIGPIPE,SIG_IGN);
    signal(SIGHUP,finish);signal(SIGINT,finish);signal(SIGTERM,finish);
    if(!map(!verify)){perror("LCD guardian register map");return 3;}
    if(!check()){fputs("LCD guardian found non-stock display registers\n",stderr);return 3;}
    if(verify)return 0;
    pid_t pid=(pid_t)strtol(argv[session?2:1],0,10);
    int ready=session?-1:(int)strtol(argv[2],0,10);
    struct stat lease;
    if(pid<=1||(!session&&ready<3)||!alive(pid)){
        fputs("LCD guardian has no live game or valid acknowledgement fd\n",stderr);
        return 4;
    }
    if(stat(argv[3],&lease)){perror("LCD guardian lease");return 4;}
    if(!freopen(argv[4],"w",stdout)){perror("LCD guardian receipt");return 5;}
    if(session){
        const int64_t deadline=ns()+30000000000ll;
        const struct timespec interval={0,2000000};
        while(access(argv[5],F_OK)!=0){
            if(stop||!alive(pid))return 0;
            if(ns()>=deadline){
                fputs("LCD guardian timed out waiting for the first swap\n",stderr);
                return 6;
            }
            nanosleep(&interval,NULL);
        }
        if(!check()){
            fputs("LCD guardian found non-stock registers at the first swap\n",stderr);
            return 6;
        }
    }
    if(stop||!blank(SAVED,500000000)||!alive(pid)||stop||dsi[TIMING]!=SAVED){
        fprintf(stderr,"LCD guardian could not switch in stock blank: line=%u timing=%08x stop=%d live=%d\n",
            line(),dsi[TIMING],(int)stop,alive(pid));
        return 6;
    }
    int64_t start=ns(),last=start;
    dsi[TIMING]=TRIAL;
    __sync_synchronize();
    int good=dsi[TIMING]==TRIAL;
    printf("APPLY %08x at %lld pid %ld\n",dsi[TIMING],(long long)start,(long)pid);
    if(session){
        if(good){
            int fd=open(argv[6],O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
            good=fd>=0;
            if(!good)perror("LCD guardian acknowledgement");
            else close(fd);
        }
    }else{
        if(good)good=write(ready,"1",1)==1;
        close(ready);
    }
    const struct timespec poll_interval={0,100000000};
    const char *reason="fault";
    while(good){
        if(stop){reason="signal";break;}
        if(!alive(pid)){reason="game exited";break;}
        if(dsi[TIMING]!=TRIAL){reason="timing changed";break;}
        struct stat changed;
        if(!stat(argv[3],&changed)&&(changed.st_mtim.tv_sec!=lease.st_mtim.tv_sec||
          changed.st_mtim.tv_nsec!=lease.st_mtim.tv_nsec)){
            lease=changed;last=ns();
        }
        if(ns()-last>=30000000000ll){reason="lease timeout";break;}
        nanosleep(&poll_interval,0);
    }
    int vblank=blank(TRIAL,120000000);
    if(dsi[TIMING]==TRIAL)dsi[TIMING]=SAVED;
    __sync_synchronize();
    printf("RESTORE %08x at %lld blank=%d reason=%s\n",dsi[TIMING],(long long)ns(),vblank,reason);
    return check()&&good&&!strcmp(reason,"game exited")?0:7;
}
