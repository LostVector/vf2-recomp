#pragma once
#include "gles2_atlas_decode.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <vector>

namespace vf2_batch {
struct r116_scratch {
    std::vector<uint32_t> words,opaque;
    std::vector<uint8_t> pixels;
};
inline r116_scratch &atlas_scratch(){
    static thread_local r116_scratch scratch;
    return scratch;
}
constexpr auto r116_pair_lut(bool alpha){
    std::array<uint32_t,256> tiles{};
    for(unsigned key=0;key<tiles.size();++key){
        const unsigned x=key&15,y=key>>4;
        tiles[key]=(x<<4)|(y<<20)|
            ((!alpha||x!=15)?0x0000ff00u:0)|((!alpha||y!=15)?0xff000000u:0);
    }
    return tiles;
}
inline constexpr auto r116_pairs_opaque=r116_pair_lut(false);
inline constexpr auto r116_pairs_alpha=r116_pair_lut(true);

inline unsigned r116_decode(uint8_t *pixels,size_t stride,const uint32_t *words,
                            unsigned x,unsigned y,unsigned w,unsigned h,unsigned channels,
                            bool transparent,bool measure_uniform,std::vector<uint32_t> &opaque)
{
    const unsigned x0=x&3,y0=y&1,blocks=(x0+w+3)/4,mask_stride=(w+31)/32;
    if(transparent)opaque.assign(size_t(mask_stride)*h,0);
    const unsigned x_parity=x0&1;
    const auto &pairs=transparent?r116_pairs_alpha:r116_pairs_opaque;
    unsigned axes=measure_uniform?3:0;
    for(unsigned v=0;v<h;++v){
        auto *dest=pixels+v*stride;
        const auto *row=words+size_t((y0+v)/2)*blocks;
        const unsigned shift_v=(~v&1)<<3;
        unsigned at=0;
        for(unsigned b=0;b<blocks;++b){
            const uint32_t word=row[b];
            const unsigned begin=b?0:x0,end=std::min(4u,w+x0-b*4);
            if(channels==1&&begin==0&&end==4&&x_parity==0){
                if constexpr(std::endian::native==std::endian::little){
                    const auto value=atlas_luma_row(word<<(8-shift_v));
                    std::memcpy(dest+at,&value,4);
                    if(axes){
                        for(unsigned i=0;i<4&&axes;++i){
                            if(dest[at+i]!=dest[0])axes&=~1u;
                            if(dest[at+i]!=pixels[at+i])axes&=~2u;
                        }
                    }
                    at+=4;
                    continue;
                }
            }
            if constexpr(std::endian::native==std::endian::little){
                if(channels==2&&begin==0&&end==4&&x_parity==0){
                    const uint32_t luma=atlas_luma_row(word<<(8-shift_v));
                    const uint32_t a=pairs[((luma>>4)&15)|((luma>>8)&240)];
                    const uint32_t b=pairs[((luma>>20)&15)|((luma>>24)&240)];
                    std::memcpy(dest+2*at,&a,4);
                    std::memcpy(dest+2*at+4,&b,4);
                    if(transparent){
                        const uint32_t visible=((a>>15)&1u)|((a>>30)&2u)|((b>>13)&4u)|((b>>28)&8u);
                        const size_t word_index=size_t(v)*mask_stride+at/32;
                        const unsigned shift=at&31;
                        opaque[word_index]|=visible<<shift;
                        if(shift>28)opaque[word_index+1]|=visible>>(32-shift);
                    }
                    if(axes){
                        for(unsigned i=0;i<4&&axes;++i){
                            const size_t offset=2*(at+i);
                            if(dest[offset]!=dest[0])axes&=~1u;
                            if(dest[offset]!=pixels[offset])axes&=~2u;
                        }
                    }
                    at+=4;
                    continue;
                }
            }
            for(unsigned col=begin;col<end;++col,++at){
                const unsigned shift=((col&2)<<3)+(((col^x_parity)&1)?0:4)+shift_v;
                const unsigned nibble=(word>>shift)&15;
                const size_t offset=size_t(at)*channels;
                dest[offset]=uint8_t(nibble<<4);
                if(channels==2){
                    const bool visible=!transparent||nibble!=15;
                    dest[offset+1]=visible?255:0;
                    if(transparent&&visible)
                        opaque[size_t(v)*mask_stride+at/32]|=uint32_t(1)<<(at&31);
                }
                if(axes){
                    if(dest[offset]!=dest[0])axes&=~1u;
                    if(dest[offset]!=pixels[offset])axes&=~2u;
                }
            }
        }
    }
    return axes;
}
inline void r116_edges(uint8_t *pixels,size_t stride,unsigned w,unsigned h,bool wrap_x,bool wrap_y,
                       const std::vector<uint32_t> &opaque)
{
    const unsigned blocks=(w+31)/32,last=w-1;
    const uint32_t edge_mask=w%32?(uint32_t(1)<<(w%32))-1:~uint32_t(0);
    for(unsigned y=0;y<h;++y){
        const unsigned below=y+1<h?y+1:(wrap_y?0:h-1);
        const unsigned above=y?y-1:(wrap_y?h-1:0);
        auto *row=pixels+size_t(y)*stride;
        const auto *m=opaque.data()+size_t(y)*blocks;
        const auto *lower=opaque.data()+size_t(below)*blocks;
        const auto *upper=opaque.data()+size_t(above)*blocks;
        for(unsigned b=0;b<blocks;++b){
            const uint32_t center=m[b];
            uint32_t right=center>>1;
            uint32_t left=center<<1;
            if(b+1<blocks)right|=(m[b+1]&1u)<<31;
            else if(wrap_x)right|=(m[0]&1u)<<(last&31);
            if(b)left|=m[b-1]>>31;
            else if(wrap_x)left|=(m[last/32]>>(last&31))&1u;
            uint32_t fill=(right|left|lower[b]|upper[b])&~center;
            if(b+1==blocks)fill&=edge_mask;
            while(fill){
                const unsigned bit=std::countr_zero(fill);
                const uint32_t mask=uint32_t(1)<<bit;
                const unsigned col=32*b+bit;
                fill&=fill-1;
                if(right&mask)row[2*col]=row[2*(col<last?col+1:0)];
                else if(left&mask)row[2*col]=row[2*(col?col-1:last)];
                else if(lower[b]&mask)row[2*col]=pixels[size_t(below)*stride+2*col];
                else row[2*col]=pixels[size_t(above)*stride+2*col];
            }
        }
    }
}
inline void r116_border(uint8_t *output,unsigned w,unsigned h,unsigned channels,bool wrap_x,bool wrap_y){
    const size_t row_bytes=size_t(w)*channels,stride=row_bytes+2*channels;
    for(unsigned y=1;y<=h;++y){
        auto *row=output+size_t(y)*stride;
        std::memcpy(row,row+(wrap_x?row_bytes:channels),channels);
        std::memcpy(row+channels+row_bytes,row+(wrap_x?channels:row_bytes),channels);
    }
    const auto *top=output+size_t(wrap_y?h:1)*stride;
    const auto *bottom=output+size_t(wrap_y?1:h)*stride;
    std::memcpy(output,top,stride);
    std::memcpy(output+size_t(h+1)*stride,bottom,stride);
}
}
