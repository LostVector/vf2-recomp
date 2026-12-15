#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace r116_split {
enum part { gather,validate,shelf,decode,uniform,transparent,span,border,enqueue,whole,part_count };
struct cell {uint64_t ns=0,n=0,bytes=0;};
inline std::array<std::array<cell,part_count>,25> samples;
inline unsigned tick=0;
inline bool enabled=false;
inline uint64_t now(){
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);
    return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;
}
inline void note(unsigned frame){
    static const bool active=std::getenv("DAYTONA_R116_SPLIT")!=nullptr;
    tick=frame;
    enabled=active&&frame>=1478&&frame<1503;
}
class stage {
public:
    explicit stage(part phase,uint64_t bytes=0)
        : item(enabled?&samples[tick-1478][phase]:nullptr),start(item?now():0),bytes(bytes){}
    ~stage(){finish();}
    void finish(){
        if(item){item->ns+=now()-start;++item->n;item->bytes+=bytes;item=nullptr;}
    }
private:
    cell *item;
    uint64_t start,bytes;
};
inline void report(){
    if(!std::getenv("DAYTONA_R116_SPLIT"))return;
    for(unsigned f=0;f<samples.size();++f)
        for(unsigned k=0;k<part_count;++k){
            const auto &c=samples[f][k];
            if(c.n)std::fprintf(stderr,"R116SPLIT %u %u %llu %llu %llu\n",f+1478,k,
                (unsigned long long)c.n,(unsigned long long)c.bytes,(unsigned long long)c.ns);
        }
}
}
