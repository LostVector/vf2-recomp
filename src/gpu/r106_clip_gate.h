#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <vector>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace r106_clip {
using clock=std::chrono::steady_clock;
inline int64_t ns(clock::time_point t){
    return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
}
struct interval {uint64_t tick; int64_t begin,end;};
inline thread_local std::atomic<uint32_t> *phase=nullptr;
inline thread_local bool tracing=false;
inline thread_local std::vector<interval> records;

class dispatch_scope {
public:
    explicit dispatch_scope(uint64_t tick):tick(tick),active(phase||tracing){
        if(!active)return;
        if(tracing)begin=ns(clock::now());

    }
    dispatch_scope(const dispatch_scope &)=delete;
    dispatch_scope &operator=(const dispatch_scope &)=delete;
    ~dispatch_scope(){finish();}
    void finish(){
        if(!active)return;
        if(tracing)records.push_back({tick,begin,ns(clock::now())});
        if(phase){
            phase->fetch_add(1,std::memory_order_release);
            syscall(SYS_futex,phase,FUTEX_WAKE_PRIVATE,1,nullptr,nullptr,0);
        }
        active=false;
    }
private:
    uint64_t tick;
    bool active;
    int64_t begin=0;
};
}
