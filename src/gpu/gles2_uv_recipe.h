#pragma once
#include "projected_stream.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vf2_tiles::uv_recipe {
using point=gpu3d_projected_point;
struct key {
    std::array<int,11> uv;
    std::array<int,4> grid;
    bool operator==(const key &) const = default;
};
struct hash {
    size_t operator()(const key &k)const{
        size_t h=2166136261u;
        for(int v:k.uv)h=(h^size_t(v))*16777619u;
        for(int v:k.grid)h=(h^size_t(v))*16777619u;
        return h;
    }
};
struct cut {uint32_t first,last;double edge;bool vertical,upper;};
struct cell {int16_t x,y;uint32_t first,count;};
struct classification {uint32_t nodes,point_id;double edge;bool vertical,upper,inside;};
struct recipe {std::vector<cut> cuts;std::vector<cell> cells;std::vector<uint32_t> vertices;std::vector<classification> checks;};

inline double distance(const point &p,const cut &c){
    const double coord=c.vertical?p.v:p.u;
    const double plane=c.edge*p.q;
    return c.upper?plane-coord:coord-plane;
}
inline point apply(const point &a,const point &b,const cut &c){
    const double da=distance(a,c),db=distance(b,c),t=da/(da-db);
    return {float(a.x+(b.x-a.x)*t),float(a.y+(b.y-a.y)*t),float(a.q+(b.q-a.q)*t),
            float(a.u+(b.u-a.u)*t),float(a.v+(b.v-a.v)*t)};
}

inline recipe compile(const key &k,const point *p){
    recipe result;
    std::vector<point> points(p,p+k.uv[2]);
    using path=std::vector<uint32_t>;
    const auto clip=[&](const path &input,double edge,bool vertical,bool upper){
        path output;
        if(input.empty())return output;
        uint32_t a=input.back();
        cut op{0,0,edge,vertical,upper};
        double da=distance(points[a],op);
        for(uint32_t id:input){
            // Initial vertices are each within 0.02 original UV units
            // of the key's integer coordinate, with positive q. Their
            // side is invariant except at an exact integer cell boundary.
            if(id>=unsigned(k.uv[2])||k.uv[3+2*id+unsigned(vertical)]==8.0*edge)
                result.checks.push_back({uint32_t(points.size()),id,edge,vertical,upper,distance(points[id],op)>=0});
        }
        for(uint32_t b:input){
            const double db=distance(points[b],op);
            if((da>=0)!=(db>=0)){
                op.first=a;op.last=b;
                output.push_back(uint32_t(points.size()));
                const point crossing=apply(points[a],points[b],op);
                points.push_back(crossing);
                result.cuts.push_back(op);
            }
            if(db>=0)output.push_back(b);
            a=b;da=db;
        }
        return output;
    };
    path whole;
    for(int i=0;i<k.uv[2];++i)whole.push_back(i);
    std::vector<path> columns;
    const auto [x0,x1,y0,y1]=k.grid;
    for(int x=x0;x<=x1;++x){
        if(x0==x1)columns.push_back(whole);
        else columns.push_back(clip(clip(whole,double(x)*k.uv[0],false,false),
                                    double(x+1)*k.uv[0],false,true));
    }
    for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x){
        const auto &column=columns[x-x0];
        auto vertices=y0==y1?column:clip(clip(column,double(y)*k.uv[1],true,false),double(y+1)*k.uv[1],true,true);
        if(vertices.size()>=3){
            result.cells.push_back({int16_t(x),int16_t(y),uint32_t(result.vertices.size()),uint32_t(vertices.size())});
            result.vertices.insert(result.vertices.end(),vertices.begin(),vertices.end());
        }
    }
    return result;
}


// Admit a shape on reuse. Keep admitted plans stable as the other shapes
// continue down the regular path after reaching the per-thread cap.
struct cache_entry {
    recipe plan;
    bool usable=false;
};
struct cache_state {
    struct admission {size_t fingerprint=0;unsigned hits=0;};
    std::unordered_map<key,cache_entry,hash> entries;
    std::array<admission,2048> candidates{};
    std::vector<point> points;
    size_t builds=0,emitted=0,rejected=0,bytes=0;
    ~cache_state(){
        std::fprintf(stderr,"UV split recipes: %zu packets, %zu builds, %zu side changes, %zu retained bytes\n",
                     emitted,builds,rejected,bytes);
    }
};

inline cache_state &local_cache(){
    thread_local cache_state cache;
    return cache;
}

inline size_t storage_size(const recipe &plan){
    return plan.cuts.capacity()*sizeof(cut)+plan.cells.capacity()*sizeof(cell)+
        plan.vertices.capacity()*sizeof(uint32_t)+plan.checks.capacity()*sizeof(classification);
}

inline bool measure_raw(const gpu3d_projected_poly &p,float left,float top,float right,float bottom,
                        double lower,double upper,key &k){
    if(!std::has_single_bit(p.texw)||!std::has_single_bit(p.texh))return false;
    k.uv[0]=p.texw;k.uv[1]=p.texh;k.uv[2]=p.n;
    const unsigned period[]={8u*p.texw,8u*p.texh};
    const unsigned shift[]={unsigned(std::countr_zero(period[0])),unsigned(std::countr_zero(period[1]))};
    int min_cell[2]={INT16_MAX,INT16_MAX},max_cell[2]={INT16_MIN,INT16_MIN};
    for(unsigned i=0;i<p.n;++i){
        const auto &v=p.points[i];
        if(!(v.x>=left&&v.x<=right&&v.y>=top&&v.y<=bottom&&std::isnormal(v.q)&&
             v.q>0&&v.q>=lower&&v.q<=upper&&std::isfinite(v.q*std::max(p.texw,p.texh))&&
             std::isfinite(v.u)&&std::isfinite(v.v)))return false;
        for(unsigned axis=0;axis<2;++axis){
            const unsigned raw=p.raw_uv[i][axis];
            k.uv[3+2*i+axis]=int(raw);
            const float coord=axis?v.v:v.u;
            // For integral camera UVs, perspective rounding can cross the
            // reference floor only at a vertex on a cell boundary.
            const bool below=!(raw&(period[axis]-1))&&8.0*coord<double(raw)*v.q;
            const int cell=int(raw>>shift[axis])-int(below);
            min_cell[axis]=std::min(min_cell[axis],cell);
            max_cell[axis]=std::max(max_cell[axis],cell);
        }
    }
    const auto [x0,y0]=min_cell;
    const auto [x1,y1]=max_cell;
    if((x0==x1&&y0==y1)||(x1-x0+1)*(y1-y0+1)>256)return false;
    k.grid={x0,x1,y0,y1};
    return true;
}

template<class EmitCell>
bool replay(const key &k,const gpu3d_projected_poly &poly,EmitCell emit_cell){
    constexpr size_t budget=2*1024*1024;
    constexpr size_t maximum_shapes=4096;
    auto &cache=local_cache();
    auto found=cache.entries.find(k);
    if(found==cache.entries.end()){
        if(cache.entries.size()>=maximum_shapes||cache.bytes>=budget)return false;
        size_t fingerprint=hash{}(k);
        fingerprint^=fingerprint>>16;
        fingerprint*=0x7feb352du;
        fingerprint^=fingerprint>>15;
        auto &candidate=cache.candidates[fingerprint%cache.candidates.size()];
        if(candidate.fingerprint!=fingerprint){candidate={fingerprint,1};return false;}
        if(++candidate.hits<12)return false;
        candidate.hits=0;
        auto plan=compile(k,poly.points);
        ++cache.builds;
        const size_t bytes=storage_size(plan);
        found=cache.entries.try_emplace(k).first;
        if(bytes<=16384&&bytes<=budget-cache.bytes){
            cache.bytes+=bytes;
            found->second.plan=std::move(plan);
            found->second.usable=true;
        }
    }
    auto &entry=found->second;
    if(!entry.usable)return false;
    const auto &plan=entry.plan;
    auto &points=cache.points;
    points.assign(poly.points,poly.points+poly.n);
    size_t next_check=0;
    const auto validate=[&]{
        while(next_check<plan.checks.size()&&plan.checks[next_check].nodes==points.size()){
            const auto &c=plan.checks[next_check++];
            if((distance(points[c.point_id],{0,0,c.edge,c.vertical,c.upper})>=0)!=c.inside){
                ++cache.rejected;
                return false;
            }
        }
        return true;
    };
    for(const auto &op:plan.cuts){
        if(!validate())return false;
        const point p=apply(points[op.first],points[op.last],op);
        points.push_back(p);
    }
    if(!validate())return false;
    for(const auto &cell:plan.cells){
        struct vertices {
            const uint32_t *indices;
            size_t count;
            const std::vector<point> &points;
            size_t size()const{return count;}
            const point &operator[](size_t i)const{return points[indices[i]];}
        } view{plan.vertices.data()+cell.first,cell.count,points};
        emit_cell(view,int16_t(cell.x),int16_t(cell.y));
    }
    ++cache.emitted;
    return true;
}
}
