#include "../machine/parallel.h"
#include "r116_split.h"
#include "r116_fast.h"
// Indexed Model 2 tiles packed into small GLES2 texture pages. A one-pixel border
// reproduces each tile's independent repeat/clamp filtering behaviour.
#pragma once
#include "gpu3d.h"
#include "gles2_atlas_decode.h"
#include "gles2_atlas_edges.h"
#include <GLES2/gl2.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cstdlib>
#include <cstdio>
#include <deque>
#include <utility>
#include <unordered_map>
#include <vector>
#include "daytona-wide-atlas-span.h"

namespace vf2_batch {
struct tile {unsigned x,y,w,h,page,side;float transform[4]{};};
struct tile_hash {size_t operator()(uint64_t key)const noexcept{return uint32_t(key)^(uint32_t(key>>32)*0x9e3779b9u);}};
class tile_atlas {
    struct shelf {unsigned y,height,x;};
    struct backing {GLuint name=0;bool claimed=false;};
    struct page {
        backing texture[2];
        unsigned side,width=0,height=0,next_y=0;
        std::vector<shelf> shelves;
        bool repeat=false;
        bool span=false;
        unsigned mip_levels=1;
        bool chain_alpha=false;
    };
    // Mesh draw keys use the high 16 bits for the mesh group.
    static constexpr unsigned luma_bit=1u<<15;
    static size_t atlas_limit(){
        static const size_t value=[]{
            if(const char *text=std::getenv("VF2_ATLAS_LIMIT_MB")){
                const long mb=std::strtol(text,nullptr,10);
                if(mb>0)return size_t(mb)*1024*1024;
            }
            return size_t(12)*1024*1024;
        }();
        return value;
    }
    const size_t limit=atlas_limit();
    static GLenum format(bool luma){return luma?GL_LUMINANCE:GL_LUMINANCE_ALPHA;}
    bool luma_image(unsigned id)const{return fixed_luma&&(id&luma_bit);}
    unsigned logical_page(unsigned id)const{return fixed_luma?id&~luma_bit:id;}
    const backing &image(unsigned id)const{return pages[logical_page(id)].texture[luma_image(id)];}
    std::vector<page> pages;
    struct page_stamp {unsigned index;uint32_t revision;};
    struct cached_tile {
        tile placed;
        uint32_t generation;
        std::vector<uint32_t> source;
        std::vector<page_stamp> dependencies;
        const uint32_t *page_source=nullptr;
        unsigned uniform_axes=0;
    };
    // The records stay at stable addresses when another tile is inserted.
    // The slot keeps the immutable placement and its generation inline so a
    // steady-state lookup costs one cache line instead of chasing the record.
    struct index_slot { uint64_t key=0; cached_tile *entry=nullptr; tile placed{}; uint32_t generation=0; };
    std::deque<cached_tile> entries;
    std::vector<index_slot> lookup_slots;

    static auto &slot_for(auto &slots,uint64_t key){
        uint32_t hash=uint32_t(tile_hash{}(key));
        hash^=hash>>16;
        hash*=0x7feb352du;
        hash^=hash>>15;
        const size_t mask=slots.size()-1;
        size_t at=hash&mask;
        while(slots[at].entry&&slots[at].key!=key)at=(at+1)&mask;
        return slots[at];
    }

    cached_tile *find_entry(uint64_t key){
        return lookup_slots.empty()?nullptr:slot_for(lookup_slots,key).entry;
    }

    cached_tile &insert_entry(uint64_t key,cached_tile entry){
        // Keep at least half the slots free for short probe chains.
        if(entries.size()*2>=lookup_slots.size()){
            std::vector<index_slot> larger(lookup_slots.empty()?64:lookup_slots.size()*2);
            for(const auto &slot:lookup_slots)
                if(slot.entry)slot_for(larger,slot.key)=slot;
            lookup_slots.swap(larger);
        }
        auto &record=entries.emplace_back(std::move(entry));
        auto &row=slot_for(lookup_slots,key);
        row.key=key;row.entry=&record;row.placed=record.placed;row.generation=record.generation;
        return record;
    }

    size_t allocated=0;
    struct upload {unsigned page,x,y,w,h;std::vector<uint8_t> bytes;unsigned level=0;};
    struct mip_chain {
        tile placed;
        std::array<uint32_t,2> generations;
        std::vector<std::vector<uint32_t>> sources;
    };
    std::unordered_map<uint64_t,mip_chain,tile_hash> mip_chains;
    std::vector<upload> uploads;
    std::vector<GLuint> retired;
    bool deferred=false;
    const bool parallel_tiles=std::getenv("DAYTONA_R120_PARALLEL_TILES")!=nullptr;
    struct decode_job {
        std::vector<uint32_t> words;
        size_t upload_index=0;
        unsigned x=0,y=0,w=0,h=0;
        bool repeat=false,wrap_x=false,wrap_y=false;
    };
    std::vector<decode_job> decode_jobs;
    size_t decode_count=0;
    bool staged_decode=false;
    uint64_t decoded_tiles=0,parallel_batches=0;

    void decode_queued(size_t i){
        const auto &job=decode_jobs[i];
        auto &output=uploads[job.upload_index].bytes;
        const size_t stride=size_t(job.repeat?job.w:job.w+2)*2;
        auto *interior=output.data()+(job.repeat?0:stride+2);
        auto &mask=atlas_scratch().opaque;
        r116_decode(interior,stride,job.words.data(),job.x,job.y,job.w,job.h,2,true,false,mask);
        r116_edges(interior,stride,job.w,job.h,job.wrap_x,job.wrap_y,mask);
        if(!job.repeat)r116_border(output.data(),job.w,job.h,2,job.wrap_x,job.wrap_y);
    }

    void finish_decode(){
        if(!decode_count)return;
        const bool parallel=decode_count>=16&&row_pool::get().threads()>1;
        const bool trace=r116_split::enabled;
        const auto before=trace?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
        if(parallel){
            ++parallel_batches;
            row_pool::get().run(int(decode_count),[this](int begin,int end){
                for(int i=begin;i<end;++i)decode_queued(size_t(i));
            },1,true);
        }else{
            for(size_t i=0;i<decode_count;++i)decode_queued(i);
        }
        if(trace){
            const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-before);
            std::fprintf(stderr,"R120DECODE %u %zu %d %lld\n",r116_split::tick,decode_count,int(parallel),(long long)elapsed.count());
        }
        decoded_tiles+=decode_count;
        decode_count=0;

        // Keep the snapshots needed to decode a burst within one MiB across frames.
        size_t stored=0;
        for(auto &job:decode_jobs){
            const auto bytes=job.words.capacity()*sizeof(uint32_t);
            if(bytes>1024*1024-stored)std::vector<uint32_t>().swap(job.words);
            else stored+=bytes;
        }
    }
    const bool fast_atlas=std::getenv("DAYTONA_R116_FAST_ATLAS")!=nullptr;
    std::vector<std::vector<uint8_t>> free_uploads;
    size_t free_upload_bytes=0;
    std::vector<uint8_t> take_upload(size_t size){
        auto it=std::find_if(free_uploads.begin(),free_uploads.end(),
                            [&](const auto &buffer){return buffer.capacity()>=size;});
        std::vector<uint8_t> result;
        if(it!=free_uploads.end()){
            free_upload_bytes-=it->capacity();
            result=std::move(*it);
            *it=std::move(free_uploads.back());
            free_uploads.pop_back();
        }
        result.resize(size);
        return result;
    }
    void recycle_upload(std::vector<uint8_t> &buffer){
        const auto length=buffer.capacity();
        if(free_uploads.size()<64&&free_upload_bytes+length<=1024*1024){
            free_upload_bytes+=length;
            free_uploads.emplace_back(std::move(buffer));
        }
    }
    const bool snapshot_decode=std::getenv("VF2_ATLAS_SNAPSHOT_DECODE")!=nullptr;
    static bool create_texture(page &p,bool luma){
        auto &texture=p.texture[luma].name;
        glActiveTexture(GL_TEXTURE0);glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_2D,texture);
        const GLenum min_filter=p.mip_levels>1?GL_LINEAR_MIPMAP_LINEAR:GL_LINEAR;
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,min_filter);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,p.repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,p.repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
        for(unsigned level=0;level<p.mip_levels;++level)
            glTexImage2D(GL_TEXTURE_2D,level,format(luma),std::max(1u,p.width>>level),
                         std::max(1u,p.height>>level),0,format(luma),GL_UNSIGNED_BYTE,nullptr);
        if(glGetError()!=GL_NO_ERROR){glDeleteTextures(1,&texture);texture=0;return false;}
        return true;
    }

    bool claim_backing(page &p,bool luma){
        auto &back=p.texture[luma];
        if(back.claimed)return true;
        const size_t bytes=size_t(p.width)*p.height*(luma?1:2);
        if(allocated+bytes>limit || (!deferred&&!create_texture(p,luma))){++claim_failures;return false;}
        allocated+=bytes;
        peak_bytes=std::max(peak_bytes,allocated);
        back.claimed=true;
        return true;
    }

    static void prepare_transparent_edges(std::vector<uint8_t> &data,unsigned w,unsigned h,bool wrapx,bool wrapy){
        static const bool row_copy=std::getenv("VF2_ATLAS_TILE_EDGES")!=nullptr;
        if(row_copy){
            // Alpha is immutable. Only opaque texels contribute a colour,
            // and the fill never changes those texels.
            fill_transparent_edges(data.data(),w,h,wrapx,wrapy);
        }else{
            auto original=data;
            for(unsigned v=0;v<h;v++)for(unsigned u=0;u<w;u++)if(!original[(size_t(v)*w+u)*2+1]){
                const int offsets[4][2]={{1,0},{-1,0},{0,1},{0,-1}};
                for(auto &offset:offsets){
                    int a=int(u)+offset[0],b=int(v)+offset[1];
                    a=wrapx?(a+int(w))%w:std::clamp(a,0,int(w)-1);
                    b=wrapy?(b+int(h))%h:std::clamp(b,0,int(h)-1);
                    size_t at=(size_t(b)*w+a)*2;
                    if(original[at+1]){data[(size_t(v)*w+u)*2]=original[at];break;}
                }
            }
        }
    }

    static bool separate_span_pages(){
        static const bool flag=std::getenv("DAYTONA_ATLAS_SPAN_INDEPENDENT")!=nullptr;
        return flag;
    }

    const bool fixed_luma=std::getenv("VF2_FIXED_ATLAS_LUMA")!=nullptr;
    const bool page_cache=std::getenv("VF2_ATLAS_PAGE_CACHE")!=nullptr;
    const bool record_uniform_axes=std::getenv("VF2_ATLAS_UNIFORM_AXES")!=nullptr;
    struct tile_request {
        unsigned w,h,x,y,sheet;
        bool transparent;
        uint64_t key;
    };
    template<class Material>
    static tile_request describe(const Material &p,int level,bool micro,bool repeat,unsigned span=0){
        const unsigned w=micro?128:p.texw>>level,h=micro?128:p.texh>>level;
        const unsigned x=micro?p.utexx:((uint32_t(p.texx)-2048)>>level)&2047;
        const unsigned y=micro?p.utexy:((uint32_t(p.texy)-1024)>>level)&1023;
        const unsigned sheet=p.sheet^(micro?1:(level&1));
        const bool transparent=p.renderer&1;
        const uint64_t key=x|(uint64_t(y)<<11)|(uint64_t(w)<<21)|(uint64_t(h)<<33)|(uint64_t(sheet)<<45)|
            (uint64_t(bool(p.wrapx))<<46)|(uint64_t(bool(p.wrapy))<<47)|(uint64_t(transparent)<<48)|(uint64_t(repeat)<<49)|(uint64_t(span)<<50);
        return {w,h,x,y,sheet,transparent,key};
    }
public:
    bool records_uniform_axes()const{return record_uniform_axes;}
    template<class Material>
    unsigned current_uniform_axes(const gpu3d_rams &rams,const Material &p,int level)const{
        if(lookup_slots.empty()||p.sheet>1)return 0;
        const auto request=describe(p,level,false,false);
        const auto &slot=slot_for(lookup_slots,request.key);
        if(!slot.entry||slot.generation!=rams.gen[request.sheet])return 0;
        return slot.entry->uniform_axes;
    }
    static size_t capacity_bytes(){return atlas_limit();}
    size_t allocated_bytes()const{return allocated;}
    // Counts atlas page claims that the byte budget refused. A frame that
    // trips this can discard the stale pages and rebuild in one pass.
    uint64_t claim_failures=0;
    uint64_t uploaded=0,clears=0;
    size_t chain_bytes=0,peak_bytes=0,peak_chain_bytes=0;
    uint64_t chain_uploaded=0,chain_uploads=0,chain_claim_failures=0;
    uint64_t page_hits=0,source_checks=0,source_words=0;
    tile_atlas()=default;
    tile_atlas(const tile_atlas &)=delete;
    tile_atlas &operator=(const tile_atlas &)=delete;
    void begin_staged_decode(){staged_decode=parallel_tiles;}
    void finish_staged_decode(){
        finish_decode();
        staged_decode=false;
    }
    ~tile_atlas(){
        if(parallel_tiles&&decoded_tiles)
            std::fprintf(stderr,"R120END tiles %llu batches %llu\n",
                         (unsigned long long)decoded_tiles,(unsigned long long)parallel_batches);
        r116_split::report();
        if(const char *path=std::getenv("VF2_ATLAS_LAYOUT")){
            if(FILE *out=std::fopen(path,"w")){
                std::fprintf(out,"VF2_ATLAS_LAYOUT_V1 %llu\n",(unsigned long long)clears);
                for(const auto &slot:lookup_slots)
                    if(slot.entry)std::fprintf(out,"%016llx %u\n",(unsigned long long)slot.key,logical_page(slot.entry->placed.page));
                if(std::fclose(out))std::perror("close atlas layout");
            }else std::perror("write atlas layout");
        }
        deferred=false;
        clear();
    }
    bool init(){return true;}
    bool add_page(unsigned side,bool repeat=false,bool luma=false,bool span=false,unsigned height=0){
        if(fixed_luma&&pages.size()>=luma_bit)return false;
        page p{};p.side=side;p.width=side;p.height=height?height:side;p.repeat=repeat;p.span=span;
        if(!claim_backing(p,luma))return false;
        pages.push_back(std::move(p));return true;
    }
    void defer_uploads(bool on){deferred=on;}
    // The caller invokes this only after its prior-frame GPU fence completes.
    bool flush(){
        finish_decode();
        for(GLuint texture:retired)glDeleteTextures(1,&texture);retired.clear();
        for(auto &p:pages)for(bool luma:{false,true}){
            const auto &back=p.texture[luma];
            if(back.claimed&&!back.name&&!create_texture(p,luma))return false;
        }
        for(auto &u:uploads){
            glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,image(u.page).name);
            glPixelStorei(GL_UNPACK_ALIGNMENT,1);
            glTexSubImage2D(GL_TEXTURE_2D,u.level,u.x,u.y,u.w,u.h,format(luma_image(u.page)),GL_UNSIGNED_BYTE,u.bytes.data());
            uploaded+=u.bytes.size();
            if(is_chain(u.page)){chain_uploaded+=u.bytes.size();++chain_uploads;}
            else if(fast_atlas)recycle_upload(u.bytes);
        }
        if(!uploads.empty())glPixelStorei(GL_UNPACK_ALIGNMENT,4);
        uploads.clear();return glGetError()==GL_NO_ERROR;
    }
    GLuint handle(unsigned index)const{return image(index).name;}
    bool is_chain(unsigned index)const{return pages[logical_page(index)].mip_levels>1;}
    bool is_alpha_chain(unsigned index)const{return pages[logical_page(index)].chain_alpha;}
    bool is_repeat(unsigned index)const{return pages[logical_page(index)].repeat;}
    template<class Material>
    bool get_chain(const gpu3d_rams &rams,const Material &p,unsigned authored_max,tile &out){
        const auto key=describe(p,0,false,true).key;
        const std::array<uint32_t,2> generations{rams.gen[0],rams.gen[1]};
        auto entry=mip_chains.find(key);
        if(entry!=mip_chains.end()&&entry->second.generations==generations){
            out=entry->second.placed;
            return true;
        }
        const bool transparent=p.renderer&1;
        const bool luma=fixed_luma&&!transparent;
        const unsigned channels=luma?1:2;
        const unsigned levels=std::bit_width(unsigned(std::max(p.texw,p.texh)));
        if(entry==mip_chains.end()){
            size_t bytes=0;
            for(unsigned i=0;i<levels;++i)
                bytes+=size_t(std::max(1,p.texw>>i))*std::max(1,p.texh>>i)*channels;
            if(!deferred||allocated+bytes>limit||pages.size()>=luma_bit){
                ++claim_failures;++chain_claim_failures;
                return false;
            }
            page storage{};
            storage.side=storage.width=p.texw;storage.height=p.texh;
            storage.repeat=true;storage.mip_levels=levels;storage.texture[luma].claimed=true;
            storage.chain_alpha=transparent;
            // The untextured draw's key is zero.
            if(pages.empty())pages.emplace_back();
            const unsigned id=unsigned(pages.size())|(luma?luma_bit:0);
            pages.push_back(std::move(storage));
            allocated+=bytes;chain_bytes+=bytes;
            peak_bytes=std::max(peak_bytes,allocated);
            peak_chain_bytes=std::max(peak_chain_bytes,chain_bytes);
            entry=mip_chains.emplace(key,mip_chain{
                {0,0,p.texw,p.texh,id,p.texw,{1,1,0,0}},generations,
                std::vector<std::vector<uint32_t>>(authored_max+1)}).first;
        }
        auto &chain=entry->second;
        const auto previous_generations=chain.generations;
        chain.generations=generations;
        for(unsigned level=0;level<=authored_max;++level){
            const auto request=describe(p,int(level),false,true);
            const auto [w,h,x,y,sheet,level_transparent,level_key]=request;
            if(!chain.sources[level].empty()&&previous_generations[sheet]==generations[sheet])continue;
            std::vector<uint32_t> words;
            for(unsigned dy=0;dy<((y&1)+h+1)/2;++dy)
                for(unsigned dx=0;dx<((x&3)+w+3)/4;++dx)
                    words.push_back(rams.tex[sheet][atlas_word_address((x&~3u)+dx*4,(y&~1u)+dy*2)]);
            if(words==chain.sources[level])continue;
            std::vector<uint8_t> pixels(size_t(w)*h*channels);
            decode_atlas_snapshot(pixels.data(),words.data(),x,y,w,h,channels,transparent);
            if(transparent)prepare_transparent_edges(pixels,w,h,p.wrapx,p.wrapy);
            chain.sources[level]=std::move(words);
            if(level==authored_max){
                unsigned width=w,height=h;
                const auto *previous=pixels.data();
                for(unsigned tail=level+1;tail<levels;++tail){
                    const unsigned next_width=std::max(1u,width/2),next_height=std::max(1u,height/2);
                    std::vector<uint8_t> next(size_t(next_width)*next_height*channels);
                    for(unsigned row=0;row<next_height;++row)
                        for(unsigned col=0;col<next_width;++col)
                            std::copy_n(previous+(size_t(row*2)*width+col*2)*channels,channels,
                                        next.data()+(size_t(row)*next_width+col)*channels);
                    uploads.push_back({chain.placed.page,0,0,next_width,next_height,std::move(next),tail});
                    previous=uploads.back().bytes.data();width=next_width;height=next_height;
                }
            }
            uploads.push_back({chain.placed.page,0,0,w,h,std::move(pixels),level});
        }
        out=chain.placed;
        return true;
    }
    bool prewarm(const gpu3d_rams &rams,uint64_t key){
        // The key encodes the final mip or microtile, so reconstruct its
        // coordinates as a level-zero material on the recorded sheet.
        struct recipe {
            unsigned texw,texh,texx,texy,sheet,renderer,wrapx,wrapy;
            unsigned utexx=0,utexy=0;
        };
        const recipe p{unsigned((key>>21)&4095),unsigned((key>>33)&4095),
            unsigned(key&2047)+2048,unsigned((key>>11)&1023)+1024,
            unsigned((key>>45)&1),unsigned((key>>48)&1),unsigned((key>>46)&1),unsigned((key>>47)&1)};
        tile placed;
        return get(rams,p,0,false,key&(1ull<<49),placed);
    }
    size_t page_count()const{return pages.size();}
    size_t resident()const{return entries.size();}
    void clear(){
        decode_count=0;
        if(resident()||!mip_chains.empty())clears++;
        lookup_slots.clear();entries.clear();uploads.clear();mip_chains.clear();
        for(auto &p:pages)for(auto &back:p.texture)if(back.name){
            if(deferred)retired.push_back(back.name);else glDeleteTextures(1,&back.name);
        }
        if(!deferred){for(GLuint texture:retired)glDeleteTextures(1,&texture);retired.clear();}
        pages.clear();allocated=0;chain_bytes=0;
    }
    static void map(float transform[4],const tile &t){
        float sx=float(t.w)/t.side,sy=float(t.h)/t.side;
        transform[0]*=sx;transform[1]*=sy;
        transform[2]=transform[2]*sx+float(t.x+1)/t.side;
        transform[3]=transform[3]*sy+float(t.y+1)/t.side;
    }
    template<class Material>
    bool get_pair(const gpu3d_rams &rams,const Material &p,
                  int band,int max_level,bool native_repeat,tile &a,tile &b){
        const int first=std::max(0,band);
        const int second=band<0?0:std::min(band+1,max_level);
        const bool micro=band<0&&p.utex;
        // Preserve the original atlas placements even when rendering this
        // pair from standalone textures.
        const unsigned span=native_repeat?0:daytona_vertical_atlas::selected(p,band);
        const bool independent=span&&separate_span_pages();
        if(!get(rams,p,first,false,false,a,independent?0:span))return false;
        // The top mip pairs with itself; reuse it instead of resolving twice.
        if(second==first&&!micro)b=a;
        else if(!get(rams,p,second,micro,false,b,independent?0:span))return false;
        if(independent){
            if(!get(rams,p,first,false,false,a,span))return false;
            if(second==first&&!micro)b=a;
            else if(!get(rams,p,second,micro,false,b,span))return false;
        }
        // Hot path: cache the trace flag instead of a getenv per pair.
        static const bool repeat_trace_flag=std::getenv("VF2_REPEAT_TRACE")!=nullptr;
        const bool repeat_trace=native_repeat&&repeat_trace_flag;
        if(!native_repeat)return true;
        tile repeat_a,repeat_b;
        if(!get(rams,p,first,false,true,repeat_a))return false;
        if(second==first&&!micro)repeat_b=repeat_a;
        else if(!get(rams,p,second,micro,true,repeat_b))return false;
        a=repeat_a;b=repeat_b;
        if(repeat_trace){
            static std::atomic<int> traced{0};
            if(traced.fetch_add(1)<48)
                std::fprintf(stderr,"REPEATPAIR tex %ux%u band %d first %d second %d a %ux%u p%u/%u tf %.3f,%.3f,%.3f,%.3f b %ux%u p%u/%u\n",
                    unsigned(p.texw),unsigned(p.texh),band,first,second,
                    repeat_a.w,repeat_a.h,repeat_a.page,repeat_a.side,
                    repeat_a.transform[0],repeat_a.transform[1],repeat_a.transform[2],repeat_a.transform[3],
                    repeat_b.w,repeat_b.h,repeat_b.page,repeat_b.side);
        }
        return true;
    }
    template<class Material>
    bool pair_current(const gpu3d_rams &rams,const Material &p,int band,int max_level,bool native_repeat)const{
        if(lookup_slots.empty())return false;
        const int first=std::max(0,band);
        const int second=band<0?0:std::min(band+1,max_level);
        const bool micro=band<0&&p.utex;
        const unsigned span=native_repeat?0:daytona_vertical_atlas::selected(p,band);
        const auto current=[&](int level,bool use_micro,bool repeat){
            const auto request=describe(p,level,use_micro,repeat,span);
            const auto &slot=slot_for(lookup_slots,request.key);
            return slot.entry&&slot.generation==rams.gen[request.sheet];
        };
        if(span&&separate_span_pages()){
            const auto original=[&](int level,bool use_micro){
                const auto request=describe(p,level,use_micro,false,false);
                const auto &slot=slot_for(lookup_slots,request.key);
                return slot.entry&&slot.generation==rams.gen[request.sheet];
            };
            if(!original(first,false)||((first!=second||micro)&&!original(second,micro)))return false;
        }
        if(!current(first,false,false)||((first!=second||micro)&&!current(second,micro,false)))return false;
        return !native_repeat||(current(first,false,true)&&
            ((first==second&&!micro)||current(second,micro,true)));
    }
    template<class Material>
    bool get(const gpu3d_rams &rams,const Material &p,int level,bool micro,bool repeat,tile &out,unsigned span=0){
        const auto [w,h,x,y,sheet,transparent,key]=describe(p,level,micro,repeat,span);
        const unsigned repeats_u=daytona_vertical_atlas::repeat_u(span),repeats_v=daytona_vertical_atlas::repeat_v(span);
        const unsigned atlas_w=repeats_u*w,atlas_h=repeats_v*h;
        const bool luma=fixed_luma&&!transparent;
        const unsigned channels=luma?1:2;
        // The slot carries the placement and generation, so a warm lookup only
        // touches the slot instead of the record it points at.
        cached_tile *found=nullptr;
        index_slot *slot=lookup_slots.empty()?nullptr:&slot_for(lookup_slots,key);
        if(slot)found=slot->entry;
        const uint32_t generation=rams.gen[sheet];
        if(found&&slot->generation==generation){out=slot->placed;return true;}
        const uint32_t *revisions=page_cache?rams.tex_page_gen[sheet]:nullptr;
        if(found&&revisions&&found->page_source==revisions&&!found->dependencies.empty()){
            bool same=true;
            for(const auto &stamp:found->dependencies)if(revisions[stamp.index]!=stamp.revision){same=false;break;}
            if(same){++page_hits;found->generation=generation;if(slot)slot->generation=generation;out=slot?slot->placed:found->placed;return true;}
        }
        // A packed word covers four columns by two rows. Retain all words
        // touched by the tile (including partial edge words), so generation
        // changes can be checked without decoding every pixel again.
        unsigned bw=((x&3)+w+3)/4,bh=((y&1)+h+1)/2;
        r116_split::stage whole(r116_split::whole);
        static const bool row_copy=std::getenv("VF2_ATLAS_TILE_EDGES")!=nullptr;
        const bool accelerated=fast_atlas&&row_copy&&snapshot_decode&&w&&h;
        r116_split::stage gather(r116_split::gather,size_t(bw)*bh*4);
        std::vector<uint32_t> owned_source;
        const bool queue_decode=accelerated&&transparent&&!span&&deferred&&staged_decode;
        if(queue_decode&&decode_count==decode_jobs.size())decode_jobs.emplace_back();
        auto &source=queue_decode?decode_jobs[decode_count].words:
                     accelerated?atlas_scratch().words:owned_source;
        if(accelerated)source.resize(size_t(bw)*bh);
        else source.reserve(size_t(bw)*bh);
        std::vector<page_stamp> dependencies;
        const bool collect=revisions&&(!found||found->dependencies.empty());
        std::bitset<gpu3d_rams::texture_pages> touched;
        if(revisions&&!collect){
            dependencies=found->dependencies;
            for(auto &stamp:dependencies)stamp.revision=revisions[stamp.index];
        }
        if(accelerated){
            for(unsigned v=0;v<bh;++v){
                const unsigned py=(y&~1u)+v*2;
                for(unsigned u=0;u<bw;){
                    const unsigned px=((x&~3u)+u*4)&2047;
                    const unsigned words=std::min(bw-u,(1024-(px&1023))/4);
                    const unsigned address=atlas_word_address(px,py);
                    std::memcpy(source.data()+size_t(v)*bw+u,rams.tex[sheet]+address,size_t(words)*4);
                    if(collect){
                        const auto first=address/gpu3d_rams::texture_page_words;
                        const auto last=(address+words-1)/gpu3d_rams::texture_page_words;
                        for(auto page=first;page<=last;++page)
                            if(!touched.test(page)){
                                touched.set(page);dependencies.push_back({unsigned(page),revisions[page]});
                            }
                    }
                    u+=words;
                }
            }
        }else for(unsigned v=0;v<bh;v++)for(unsigned u=0;u<bw;u++){
            unsigned px=((x&~3u)+u*4)&2047,py=((y&~1u)+v*2)&1023,right=px>=1024?1024:0,xo=(px-right)>>1;
            const unsigned address=(((((py>>1)<<9)^(right<<8))|xo)>>1)&0x7ffff;
            source.push_back(rams.tex[sheet][address]);
            if(collect){
                const unsigned page=address/gpu3d_rams::texture_page_words;
                if(!touched.test(page)){touched.set(page);dependencies.push_back({page,revisions[page]});}
            }
        }
        gather.finish();
        r116_split::stage validate(r116_split::validate);
        ++source_checks;source_words+=source.size();
        if(found&&found->source==source){
            found->dependencies=std::move(dependencies);found->page_source=revisions;
            found->generation=generation;if(slot)slot->generation=generation;out=slot?slot->placed:found->placed;return true;
        }
        validate.finish();
        r116_split::stage planning(r116_split::shelf);
        tile placed{};
        if(found)placed=found->placed;
        else if(repeat){
            // GLES2 GL_REPEAT needs each dimension power-of-two, not a square
            // page; the non-square page holds exactly w x h texels so u/v=1 is
            // the wrap boundary in both axes.
            if(!w||!h||(w&(w-1))||(h&(h-1))||!add_page(w,true,luma,false,h))return false;
            placed={0,0,w,h,unsigned(pages.size()-1),w};
            placed.transform[0]=placed.transform[1]=1.f;
            // Probe only (VF2_REPEAT_TRACE): the standalone page a merged
            // polygon samples, with the level tile it holds.
            static const bool repeat_trace=std::getenv("VF2_REPEAT_TRACE")!=nullptr;
            if(repeat_trace){
                static std::atomic<int> traced{0};
                if(traced.fetch_add(1)<48)
                    std::fprintf(stderr,"REPEATPAGE %ux%u texel %u,%u sheet %u page %u side %u luma %d\n",
                        w,h,x,y,unsigned(sheet),unsigned(pages.size()-1),w,int(luma));
            }
        }else {
        shelf *row=nullptr;
        unsigned index=0;
        // A 520 page holds four bordered 256 tiles. Smaller coordinates retain
        // substantially more interpolation precision than a 2048 atlas.
#ifdef MODEL2_ORIGINAL
        unsigned side=520;
#else
        static const bool large_pages=std::getenv("VF2_ATLAS_LARGE_PAGES")!=nullptr;
        unsigned side=large_pages?1032:520;
#endif
        while(side<atlas_w+2||side<atlas_h+2)side=side*2-8;
        for(;index<pages.size();index++){
            auto &p=pages[index];if(p.side!=side||p.repeat||p.span!=(span&&separate_span_pages()))continue;
            for(auto &s:p.shelves)if(s.height==atlas_h+2&&s.x+atlas_w+2<=side){row=&s;break;}
            if(!row&&p.next_y+atlas_h+2>side)continue;
            if(!claim_backing(p,luma))return false;
            if(!row){
                p.shelves.push_back({p.next_y,atlas_h+2,0});
                p.next_y+=atlas_h+2;
                row=&p.shelves.back();
            }
            break;
        }
        if(!row){
            if(!add_page(side,false,luma,span&&separate_span_pages()))return false;
            index=pages.size()-1;auto &p=pages.back();p.shelves.push_back({0,atlas_h+2,0});p.next_y=atlas_h+2;row=&p.shelves.back();
        }
        placed={row->x,row->y,w,h,index,side};row->x+=atlas_w+2;
        placed.transform[0]=float(w)/side;placed.transform[1]=float(h)/side;
        placed.transform[2]=float(placed.x+1)/side;placed.transform[3]=float(placed.y+1)/side;
        }
        if(luma)placed.page|=luma_bit;
        planning.finish();
        const unsigned upload_w=repeat?w:atlas_w+2,upload_h=repeat?h:atlas_h+2;
        std::vector<uint8_t> bordered;
        unsigned uniform_axes=0;
        if(queue_decode){
            bordered=take_upload(size_t(upload_w)*upload_h*channels);
            auto &job=decode_jobs[decode_count++];
            job.upload_index=uploads.size();
            job.x=x;job.y=y;job.w=w;job.h=h;
            job.repeat=repeat;job.wrap_x=p.wrapx;job.wrap_y=p.wrapy;
        }else if(accelerated){
            const size_t stride=size_t(upload_w)*channels;
            bordered=take_upload(stride*upload_h);
            auto *interior=bordered.data()+(repeat?0:stride+channels);
            auto &scratch=atlas_scratch();
            auto *decoded=interior;
            size_t decoded_stride=stride;
            if(span){
                decoded_stride=size_t(w)*channels;
                scratch.pixels.resize(decoded_stride*h);
                decoded=scratch.pixels.data();
            }
            {
                r116_split::stage decoding(r116_split::decode,size_t(w)*h*channels);
                uniform_axes=r116_decode(decoded,decoded_stride,source.data(),x,y,w,h,channels,transparent,
                     record_uniform_axes&&!transparent&&w<=128&&h<=128,scratch.opaque);
            }
            if(transparent){
                r116_split::stage edge(r116_split::transparent);
                r116_edges(decoded,decoded_stride,w,h,p.wrapx,p.wrapy,scratch.opaque);
            }
            if(span){
                r116_split::stage duplicate(r116_split::span);
                for(unsigned row=0;row<atlas_h;++row)
                    for(unsigned u=0;u<repeats_u;++u)
                        std::memcpy(interior+size_t(row)*stride+u*decoded_stride,
                                    decoded+size_t(row%h)*decoded_stride,decoded_stride);
            }
            if(!repeat){
                r116_split::stage border(r116_split::border, stride*upload_h);
                r116_border(bordered.data(),atlas_w,atlas_h,channels,p.wrapx,p.wrapy);
            }
        }else{
            r116_split::stage decoding(r116_split::decode,size_t(w)*h*channels);
            std::vector<uint8_t> data(size_t(w)*h*channels);
            if(snapshot_decode){
                decode_atlas_snapshot(data.data(),source.data(),x,y,w,h,channels,transparent);
            }else{
                for(unsigned v=0;v<h;v++)for(unsigned u=0;u<w;u++){
                    unsigned px=(x+u)&2047,py=(y+v)&1023,right=px>=1024?1024:0,xo=(px-right)>>1;
                    unsigned shift=((xo&1)<<4)+((~u&1)<<2)+((~v&1)<<3);
                    unsigned index=(rams.tex[sheet][(((((py>>1)<<9)^(right<<8))|xo)>>1)&0x7ffff]>>shift)&15;
                    const size_t at=(size_t(v)*w+u)*channels;
                    data[at]=index<<4;
                    if(!luma)data[at+1]=transparent&&index==15?0:255;
                }
            }
            decoding.finish();
            r116_split::stage uniform(r116_split::uniform);
            if(record_uniform_axes&&!transparent&&w&&h&&w<=128&&h<=128){
                // Bit 0 means each row is constant. Bit 1 means each column is constant.
                uniform_axes=3;
                for(unsigned v=0;v<h&&uniform_axes;++v){
                    const auto *row=data.data()+size_t(v)*w*channels;
                    for(unsigned u=0;u<w&&uniform_axes;++u){
                        const size_t offset=size_t(u)*channels;
                        if(row[offset]!=row[0])uniform_axes&=~1u;
                        if(row[offset]!=data[offset])uniform_axes&=~2u;
                    }
                }
            }
            uniform.finish();
            if(transparent){r116_split::stage edge(r116_split::transparent);prepare_transparent_edges(data,w,h,p.wrapx,p.wrapy);}
            if(span){
                r116_split::stage span_stage(r116_split::span);
                const size_t row_bytes=size_t(w)*channels;
                const size_t row_width=row_bytes*repeats_u;
                std::vector<uint8_t> duplicate(row_width*atlas_h);
                for(unsigned y=0;y<h;++y){
                    const auto *src=data.data()+size_t(y)*row_bytes;
                    auto *dst=duplicate.data()+size_t(y)*row_width;
                    for(unsigned copy=0;copy<repeats_u;++copy)std::copy_n(src,row_bytes,dst+copy*row_bytes);
                }
                const size_t sheet_bytes=row_width*h;
                for(unsigned copy=1;copy<repeats_v;++copy)
                    std::copy_n(duplicate.data(),sheet_bytes,duplicate.data()+copy*sheet_bytes);
                data=std::move(duplicate);
            }
            r116_split::stage border(r116_split::border,size_t(upload_w)*upload_h*channels);
            if(repeat)bordered=std::move(data);
            else bordered.resize(size_t(upload_w)*upload_h*channels);
            if(!repeat&&row_copy)copy_tile_border(bordered.data(),data.data(),atlas_w,atlas_h,channels,p.wrapx,p.wrapy);
            else if(!repeat)for(unsigned v=0;v<atlas_h+2;v++)for(unsigned u=0;u<atlas_w+2;u++){
                int a=int(u)-1,b=int(v)-1;
                a=p.wrapx?(a+int(atlas_w))%atlas_w:std::clamp(a,0,int(atlas_w)-1);
                b=p.wrapy?(b+int(atlas_h))%atlas_h:std::clamp(b,0,int(atlas_h)-1);
                size_t from=(size_t(b)*atlas_w+a)*channels,to=(size_t(v)*(atlas_w+2)+u)*channels;
                bordered[to]=data[from];
                if(!luma)bordered[to+1]=data[from+1];
            }
            border.finish();
        }
        r116_split::stage enqueue(r116_split::enqueue);
        if(deferred)uploads.push_back({placed.page,placed.x,placed.y,upload_w,upload_h,std::move(bordered)});
        else{
            glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,image(placed.page).name);glPixelStorei(GL_UNPACK_ALIGNMENT,1);
            glTexSubImage2D(GL_TEXTURE_2D,0,placed.x,placed.y,upload_w,upload_h,format(luma),GL_UNSIGNED_BYTE,bordered.data());
            glPixelStorei(GL_UNPACK_ALIGNMENT,4);uploaded+=bordered.size();
        }
        if(found){
            found->dependencies=std::move(dependencies);found->page_source=revisions;
            found->uniform_axes=uniform_axes;
            if(accelerated)found->source.assign(source.begin(),source.end());
            else found->source=std::move(source);
            found->generation=generation;if(slot)slot->generation=generation;out=found->placed;return true;
        }
        if(accelerated)owned_source.assign(source.begin(),source.end());
        out=insert_entry(key,{placed,generation,std::move(owned_source),std::move(dependencies),revisions,uniform_axes}).placed;return true;
    }
};
}
