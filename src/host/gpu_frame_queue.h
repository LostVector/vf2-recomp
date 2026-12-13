// A single GL context may prepare the next frame while the previous one runs.
// Waiting on its fence before admitting another keeps at most two frames'
// command storage live. All entry points run on the context-owning thread.
//
// VF2_R15_PROBE=1 adds diagnostics only: per-call wait accounting, per-frame
// GPU busy time from the fence, and input-to-GPU/swap latency.
#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <vector>
#include <algorithm>

class gpu_frame_queue {
    EGLDisplay display=EGL_NO_DISPLAY;
    struct fence_slot {
        EGLSyncKHR fence=EGL_NO_SYNC_KHR;
        uint64_t frame=0;
        int64_t flush_ns=0,submit_ns=0,input_ns=0;
    };
    fence_slot slots[1];
    int latest=-1;
    PFNEGLCREATESYNCKHRPROC create=nullptr;
    PFNEGLDESTROYSYNCKHRPROC destroy=nullptr;
    PFNEGLCLIENTWAITSYNCKHRPROC wait=nullptr;
    PFNEGLGETSYNCATTRIBKHRPROC status=nullptr;
    double wait_ms=0;
    unsigned long long completed=0;
    // R15 probe: diagnostics only.
    const bool probe=std::getenv("VF2_R15_PROBE")!=nullptr;
    struct site_stat {double wait_ms=0;unsigned long long calls=0,waits=0;};
    site_stat sites[8];
    struct lat_record {
        uint64_t frame=0;int64_t input_ns=0,signal_ns=0,swap_ns=0;
        bool signal_known=false,signal_exact=false;
    };
    std::vector<lat_record> lat;
    std::vector<double> busy_ms;
    static int64_t probe_now(){timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);return int64_t(t.tv_sec)*1000000000+t.tv_nsec;}
    lat_record *find(uint64_t frame){
        for(auto at=lat.rbegin();at!=lat.rend();++at)if(at->frame==frame)return &*at;
        return nullptr;
    }
    void observe_signal(lat_record &r,int64_t ns,bool exact){
        if(!r.signal_known){r.signal_ns=ns;r.signal_known=true;r.signal_exact=exact;}
    }
    static bool extension(const char *list,const char *name){
        if(!list)return false;
        const size_t n=std::strlen(name);
        for(const char *at=list;(at=std::strstr(at,name));at+=n)
            if((at==list||at[-1]==' ')&&(at[n]==0||at[n]==' '))return true;
        return false;
    }
public:
    gpu_frame_queue()=default;
    gpu_frame_queue(const gpu_frame_queue&)=delete;
    ~gpu_frame_queue(){for(auto &s:slots)if(s.fence!=EGL_NO_SYNC_KHR)destroy(display,s.fence);}
    int depth()const{return 1;}
    bool open(){
        display=eglGetCurrentDisplay();
        if(display==EGL_NO_DISPLAY||!extension(eglQueryString(display,EGL_EXTENSIONS),"EGL_KHR_fence_sync")||
           !extension(reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS)),"GL_OES_EGL_sync"))return false;
        create=reinterpret_cast<PFNEGLCREATESYNCKHRPROC>(eglGetProcAddress("eglCreateSyncKHR"));
        destroy=reinterpret_cast<PFNEGLDESTROYSYNCKHRPROC>(eglGetProcAddress("eglDestroySyncKHR"));
        wait=reinterpret_cast<PFNEGLCLIENTWAITSYNCKHRPROC>(eglGetProcAddress("eglClientWaitSyncKHR"));
        status=reinterpret_cast<PFNEGLGETSYNCATTRIBKHRPROC>(eglGetProcAddress("eglGetSyncAttribKHR"));
        if(probe)std::fprintf(stderr,"GPU queue: %d slot(s), probe on\n",depth());
        return create&&destroy&&wait;
    }
    // The most recent fence, for the diagnostic stage probes.
    int pending_status(){
        const int at=latest;
        if(at<0||slots[at].fence==EGL_NO_SYNC_KHR||!status)return -1;
        EGLint value=0;if(!status(display,slots[at].fence,EGL_SYNC_STATUS_KHR,&value))return -1;
        const int st=value==EGL_SIGNALED_KHR?1:0;
        if(probe&&st==1){
            if(lat_record *r=find(slots[at].frame))observe_signal(*r,probe_now(),false);
        }
        return st;
    }
    bool drain(int slot,int site=0,uint64_t frame=0){
        if(slot<0||slot>=depth())slot=0;
        EGLSyncKHR &fence=slots[slot].fence;
        if(fence==EGL_NO_SYNC_KHR){
            if(probe){if(site>=0&&site<8)++sites[site].calls;
                std::fprintf(stderr,"R15 drain f=%llu site=%d slot=%d had=0 wait_us=0.0\n",(unsigned long long)frame,site,slot);}
            return true;
        }
        const int64_t start=probe_now();
        EGLint before=-1;
        if(probe&&status)status(display,fence,EGL_SYNC_STATUS_KHR,&before);
        const auto wait_start=std::chrono::steady_clock::now();
        const EGLint result=wait(display,fence,EGL_SYNC_FLUSH_COMMANDS_BIT_KHR,2000000000ull);
        const double waited_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-wait_start).count();
        wait_ms+=waited_ms;
        if(result!=EGL_CONDITION_SATISFIED_KHR){
            std::fprintf(stderr,"GPU fence wait failed: result %x EGL %x\n",result,eglGetError());return false;
        }
        if(!destroy(display,fence))return false;
        fence=EGL_NO_SYNC_KHR;
        ++completed;
        if(probe){
            const int64_t end=probe_now();
            if(lat_record *r=find(slots[slot].frame))observe_signal(*r,end,true);
            if(site>=0&&site<8){site_stat &s=sites[site];++s.calls;++s.waits;s.wait_ms+=waited_ms;}
            const double busy=double(end-slots[slot].flush_ns)/1000.0;
            busy_ms.push_back(busy);
            std::fprintf(stderr,"R15 drain f=%llu site=%d slot=%d had=1 st=%d wait_us=%.1f busy_us=%.1f\n",
                         (unsigned long long)frame,site,slot,int(before),waited_ms*1000.0,busy);
        }
        return true;
    }
    bool end_frame(int slot,uint64_t frame,int64_t input_ns=0){
        if(slot<0||slot>=depth())slot=0;
        if(!drain(slot,5,frame))return false;
        EGLSyncKHR fence=create(display,EGL_SYNC_FENCE_KHR,nullptr);
        if(fence==EGL_NO_SYNC_KHR){std::fprintf(stderr,"GPU fence creation failed: EGL %x\n",eglGetError());return false;}
        slots[slot].fence=fence;
        slots[slot].frame=frame;
        slots[slot].flush_ns=probe_now();
        slots[slot].input_ns=input_ns;
        latest=slot;
        if(probe){
            lat_record r;r.frame=frame;r.input_ns=input_ns;
            lat.push_back(r);
            if(lat.size()>64)lat.erase(lat.begin(),lat.end()-32);
        }
        glFlush();return true;
    }
    void note_swap(uint64_t frame,int64_t ns){
        if(!probe)return;
        if(lat_record *r=find(frame))r->swap_ns=ns;
    }
    void finish(){
        // A clean shutdown drains both slots so the destructor has no live
        // fences and the latency records cover the last frames.
        for(int s=0;s<depth();++s)drain(s,6,slots[s].frame);
    }
    void report(){
        std::fprintf(stderr,"GPU queue: %llu frames completed, %.2f ms/frame fence wait, %d slot(s)\n",completed,completed?wait_ms/completed:0,depth());
        if(!probe)return;
        unsigned long long calls=0,waits=0;double total=0;
        for(int i=0;i<8;++i){
            const site_stat &s=sites[i];
            if(!s.calls)continue;
            calls+=s.calls;waits+=s.waits;total+=s.wait_ms;
            if(i==5&&!s.waits)continue;
            std::fprintf(stderr,"R15 site %d: %llu calls, %llu waits, %.1f ms total, %.3f ms/call\n",i,s.calls,s.waits,s.wait_ms,s.wait_ms/double(s.calls));
        }
        std::fprintf(stderr,"R15 drains: %llu calls, %llu waits, %.1f ms total, %.3f ms/frame\n",calls,waits,total,
                     completed?total/double(completed):0.0);
        const auto stats=[](const char *name,std::vector<double> v){
            if(v.empty()){std::fprintf(stderr,"R15 %s: none\n",name);return;}
            std::sort(v.begin(),v.end());
            auto at=[&](double q){return v[size_t(q*double(v.size()-1))];};
            double sum=0;for(double x:v)sum+=x;
            std::fprintf(stderr,"R15 %s: n=%zu min=%.1f p50=%.1f mean=%.1f p90=%.1f p99=%.1f max=%.1f ms\n",
                         name,v.size(),v.front(),at(0.5),sum/double(v.size()),at(0.9),at(0.99),v.back());
        };
        stats("gpu busy",busy_ms);
        std::vector<double> to_gpu,to_swap,done_after_swap;
        unsigned exact=0,bounded=0;
        for(const auto &r:lat){
            if(!r.input_ns)continue;
            if(r.signal_known){
                to_gpu.push_back(double(r.signal_ns-r.input_ns)/1000.0);
                if(r.signal_exact)++exact;else ++bounded;
            }
            if(r.swap_ns){
                to_swap.push_back(double(r.swap_ns-r.input_ns)/1000.0);
                if(r.signal_known&&r.signal_ns>r.swap_ns)done_after_swap.push_back(double(r.signal_ns-r.swap_ns)/1000.0);
            }
        }
        std::fprintf(stderr,"R15 latency: %zu records, %u signals exact, %u bounded\n",lat.size(),exact,bounded);
        stats("input->gpu done",to_gpu);
        stats("input->swap",to_swap);
        stats("gpu done after swap",done_after_swap);
    }
};
