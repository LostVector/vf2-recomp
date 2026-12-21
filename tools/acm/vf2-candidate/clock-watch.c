#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sched.h>
#include <sys/resource.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/klog.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const char *cap="/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq";
static const char *cooling="/sys/class/thermal/thermal_zone0/cdev0/cur_state";
static const char *rail="/sys/class/regulator/regulator.3/microvolts";
static volatile sig_atomic_t interrupted;
static char kernel[1024*1024];
static int last_temp, last_cooling, requested, reg_limit, xrun_limit, registers, xruns;
static void signal_seen(int signal){interrupted=signal;}
static double clock_seconds(clockid_t clock){
    struct timespec ts={0};
    clock_gettime(clock,&ts);
    return ts.tv_sec+ts.tv_nsec/1e9;
}
static int read_number(const char *path){
    FILE *f=fopen(path,"r");
    int value=-1;
    if(f){if(fscanf(f,"%d",&value)!=1)value=-1;fclose(f);}
    return value;
}
static int change_cap(const char *value){
    const size_t len=strlen(value);
    int fd=open(cap,O_WRONLY);
    if(fd<0)return -1;
    ssize_t wrote=write(fd,value,len);
    close(fd);
    return wrote==(ssize_t)len?0:-1;
}
static int sample(FILE *log,const char *phase){
    int temp=read_number("/sys/class/thermal/thermal_zone0/temp");
    if(temp>=0&&temp<1000)temp*=1000;
    last_temp=temp;
    int state=read_number(cooling);
    int mhz[4],maximum=read_number(cap),uv=read_number(rail);
    for(unsigned i=0;i<4;i++){
        char path[112];
        snprintf(path,sizeof path,"/sys/devices/system/cpu/cpu%u/cpufreq/scaling_cur_freq",i);
        mhz[i]=read_number(path);
    }
    int after=read_number(cooling);
    last_cooling=after;
    fprintf(log,"%.3f,%s,%d,%d,%d,%d,%d,%d,%d,%d\n",clock_seconds(CLOCK_MONOTONIC),
            phase,temp/1000,maximum,mhz[0],mhz[1],mhz[2],mhz[3],uv,after);
    if(temp<0||state<0||after<0||after>3||maximum<=0)return 1;
    for(unsigned i=0;i<4;i++)if(mhz[i]<=0)return 1;
    if(state!=after)return 12;
    const int limits[]={1344000,1200000,1008000,648000};
    int target=!strcmp(phase,"active")?requested:1200000;
    if(limits[after]<target)target=limits[after];
    if(maximum>target||(!after&&strcmp(phase,"active")&&maximum!=target))return 3;
    for(unsigned i=0;i<4;i++)if(mhz[i]>maximum)return 3;
    return 0;
}
static int settled_sample(FILE *log,const char *phase){
    for(unsigned i=0;i<3;i++){
        int result=sample(log,phase);
        if(result==0)return 0;
        if(i==2)return result;
        const struct timespec paused={0,20000000};
        nanosleep(&paused,NULL);
    }
    return 1;
}
static int inspect_kernel(FILE *log,double *floor,int advisory){
    const int tail_capacity=32768;
    int size=klogctl(3,kernel,tail_capacity);
    if(size==tail_capacity){
        kernel[size]=0;
        int level;
        double first_stamp;
        char *first_complete=strchr(kernel,'\n');
        if(!first_complete||sscanf(first_complete+1,"<%d>[%lf]",&level,&first_stamp)!=2||
           first_stamp>*floor){
            size=klogctl(3,kernel,sizeof kernel-1);
        }
    }
    if(size<=0)return -1;
    kernel[size]=0;
    double last=*floor;
    for(char *line=strtok(kernel,"\n");line;line=strtok(NULL,"\n")){
        int level,offset=0;
        double stamp;
        if(sscanf(line,"<%d>[%lf]%n",&level,&stamp,&offset)!=2||stamp<=*floor)continue;
        if(stamp>last)last=stamp;
        const char *text=line+offset;
        if(strstr(text,"wait for reg load finish time out")){
            ++registers;
            fprintf(log,"known display %d/%d: %s\n",registers,reg_limit,line);
            if(!advisory&&reg_limit>=0&&registers>reg_limit)return 2;
            continue;
        }
        if(strstr(text,"SNDRV_PCM_STATE_XRUN")){
            ++xruns;
            fprintf(log,"known XRUN %d/%d: %s\n",xruns,xrun_limit,line);
            if(!advisory&&xrun_limit>=0&&xruns>xrun_limit)return 3;
            continue;
        }
        const char *faults[]={"panic","Oops:","BUG:","Unable to handle","undefined instruction",
            "segfault","alignment fault","alignment error","bus error","watchdog","RCU stall",
            "soft lockup","hard lockup","voltage transition failed","I/O error"};
        const char *subsystems[]={"mmc","nand","usb","regulator","axp","cpufreq","thermal"};
        const char *error_words[]={"error","fail","timeout","time out","fault","disconnect","reset"};
        int bad=level<=3&&strstr(text,"set vol to ")==NULL;
        for(unsigned i=0;i<sizeof faults/sizeof faults[0];i++)
            bad|=strcasestr(text,faults[i])!=NULL;
        for(unsigned i=0;i<sizeof subsystems/sizeof subsystems[0];i++){
            if(!strcasestr(text,subsystems[i]))continue;
            for(unsigned j=0;j<sizeof error_words/sizeof error_words[0];j++)
                bad|=strcasestr(text,error_words[j])!=NULL;
        }
        if(strstr(text,"[ddrfreq] ERR:unsupported, please enable in sysconfig")){
            fprintf(log,"DDR frequency change unsupported: %s\n",line);
            continue;
        }
        if(bad){
            fprintf(log,"kernel error: %s\n",line);
            if(!advisory)return 1;
            continue;
        }
        fprintf(log,"kernel: %s\n",line);
    }
    *floor=last;
    return 0;
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"verify"))return settled_sample(stdout,"restored");
    if(argc!=9)return 2;
    if(getenv("VF2_WATCH_ISOLATE")){
        cpu_set_t cpus;
        CPU_ZERO(&cpus);
        CPU_SET(3,&cpus);
        if(sched_setaffinity(0,sizeof cpus,&cpus)||setpriority(PRIO_PROCESS,0,19)){
            perror("watchdog CPU isolation");
            return 2;
        }
    }
    requested=atoi(argv[6]);
    reg_limit=atoi(argv[7]);
    xrun_limit=atoi(argv[8]);
    if(requested!=1200000&&requested!=1344000)return 2;
    const int interactive=getenv("VF2_WATCH_SESSION")!=NULL;
    const double delay=atof(argv[5]);
    const char *lease=argv[2],*done=argv[3],*pidfile=argv[4];
    FILE *log=fopen(argv[1],"wx");
    if(!log)return 3;
    setvbuf(log,NULL,_IOLBF,0);
    signal(SIGHUP,signal_seen);
    signal(SIGTERM,signal_seen);
    signal(SIGQUIT,signal_seen);
    signal(SIGINT,signal_seen);
    fprintf(log,"uptime_s,phase,temp_c,policy_max_khz,cpu0_khz,cpu1_khz,cpu2_khz,cpu3_khz,dcdc3_uv,cooling_state\n");
    int error=settled_sample(log,"before"),started=0, complete=0, hottest=-1;
    if(interactive&&error){
        fprintf(log,"Initial OPP snapshot unavailable or unsettled: %d\n",error);
        error=0;
    }
    double mismatch_since=-1;
    const double mismatch_window=5.0;
    int degraded=0;
    int boost_pending=requested==1344000, boosted=0, ready=0;
    double last_rise=0;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC,&next);
    double begin=clock_seconds(CLOCK_MONOTONIC), floor=begin, active_start=0;
    for(;;){
        if(error)break;
        if(interrupted){error=5;break;}
        if(access(done,F_OK)==0){
            if(!started)error=10;
            else if(inspect_kernel(log,&floor,interactive)!=0&&!interactive)error=8;
            break;
        }
        struct stat hb;
        if(stat(lease,&hb)||clock_seconds(CLOCK_REALTIME)-(hb.st_mtim.tv_sec+hb.st_mtim.tv_nsec/1e9)>5.0){error=6;break;}
        double now=clock_seconds(CLOCK_MONOTONIC);
        if(!interactive&&now-begin>1840){error=7;break;}
        if(!started&&now-begin>=delay){
            if(!interactive&&klogctl(3,kernel,sizeof kernel-1)<=0){error=8;break;}
            floor=clock_seconds(CLOCK_MONOTONIC)-0.010;
            started=1;
            active_start=clock_seconds(CLOCK_MONOTONIC);
        }
        if(!interactive&&!started&&delay>0)error=settled_sample(log,"before");
        if(started){
            if(boost_pending&&read_number(cooling)==0){
                if(change_cap("1344000\n")==0)boosted=1;
                else if(!interactive){error=9;break;}
                else fprintf(log,"Boost unavailable; retaining kernel policy\n");
                boost_pending=0;
            }
            const int reading=settled_sample(log,"active");
            if(!interactive)error=reading;
            else if(reading==3||reading==4){
                if(mismatch_since<0)mismatch_since=now;
                if(now-mismatch_since>=mismatch_window){
                    if(!degraded){
                        boost_pending=0;
                        requested=1200000;
                        degraded=1;
                        mismatch_since=now;
                        fprintf(log,"Sustained OPP mismatch (%d); requesting stock cap\n",reading);
                        if(change_cap("1200000\n"))
                            fputs("Stock cap request failed; verifying next sample\n",log);
                    }else error=reading;
                }
            }else{
                mismatch_since=-1;
                if(reading)fprintf(log,"OPP snapshot unavailable or unsettled: %d\n",reading);
            }

            if(!error&&!ready){fputs("READY\n",log);ready=1;}
            if(!error){
                double audit_begin=clock_seconds(CLOCK_MONOTONIC);
                const int audit=inspect_kernel(log,&floor,interactive);
                if(audit!=0){
                    if(interactive)fprintf(log,"Kernel audit read unavailable: %d\n",audit);
                    else error=8;
                }
                fprintf(log,"AUDIT %.6f %.3f ms\n",audit_begin,
                        (clock_seconds(CLOCK_MONOTONIC)-audit_begin)*1000);
            }
            if(!error){
                if(last_temp>hottest){hottest=last_temp;last_rise=now;}
                if(!interactive&&requested==1344000&&now-last_rise>=300&&last_temp==hottest){
                    fprintf(log,"END plateau %.3f %d\n",last_rise-active_start,hottest);
                    complete=1;
                    break;
                }
                if(!interactive&&now-active_start>=1800){
                    fprintf(log,"END duration %.3f %d\n",now-active_start,hottest);
                    complete=1;
                    break;
                }
            }
        }
        if(!error){
            ++next.tv_sec;
            clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&next,NULL);
        }
    }
    const double active_seconds=started?clock_seconds(CLOCK_MONOTONIC)-active_start:0;
    if((boosted&&change_cap("1200000\n"))||settled_sample(log,"restored"))error=11;
    fprintf(log,"COUNTS %d %d %.3f\n",registers,xruns,active_seconds);
    if(error||complete){
        int pid=read_number(pidfile);
        if(pid>1)kill(pid,SIGTERM);
    }
    fprintf(log,"RESULT %d\n",error);
    fclose(log);
    return error;
}
