// SPDX-License-Identifier: GPL-3.0
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>
#include <emmintrin.h>

namespace stream_video {

// In an avcC track the sample entry defines framing. A length of e.g. 279
// starts with 00 00 01 too. Guessing Annex B from that prefix drops slices.
inline bool prepare(uint8_t* src, size_t size, unsigned lengthBytes,
                    std::vector<uint8_t>& scratch, const uint8_t*& out, int& bytes) {
    // Caller reserves room for a trailing access unit delimiter.
    static const uint8_t start[] = {0,0,0,1};
    static const uint8_t aud[] = {0,0,0,1,9,0xf0};
    out = nullptr;
    bytes = 0;
    if (!src || size < 2 || lengthBytes > 4) return false;
    if (lengthBytes == 0) {
        if (size < 4 || src[0] || src[1] ||
            !(src[2] == 1 || (src[2] == 0 && src[3] == 1))) return false;
    } else {
        scratch.clear();
        for (size_t pos = 0; pos < size;) {
            if (lengthBytes > size - pos) return false;
            unsigned n = 0;
            for (unsigned j = 0; j < lengthBytes; ++j) n = (n << 8) | src[pos++];
            if (!n || n > size - pos) return false;
            if (lengthBytes == 4) {
                std::memcpy(src + pos - 4, start, 4);
            } else {
                if (scratch.size() + 4 + n > 16 * 1024 * 1024) return false;
                scratch.insert(scratch.end(), start, start + 4);
                scratch.insert(scratch.end(), src + pos, src + pos + n);
            }
            pos += n;
        }
        if (lengthBytes != 4) {
            size = scratch.size();
            scratch.resize(size + sizeof aud);
            src = scratch.data();
        }
    }
    std::memcpy(src + size, aud, sizeof aud);
    out = src;
    bytes = int(size + sizeof aud);
    return true;
}

// Bilinear scaling for non-native sizes. Reuse the two horizontal scanlines
// across destination rows. A 1080p source passes through without resampling.
struct Rows {
    struct Tap { int a, b, t; };
    static Tap tap(int i, int in, int out) {
        int u = std::clamp(int((2LL*i+1)*in*128/out)-128, 0, (in-1)*256);
        return {u>>8, std::min((u>>8)+1,in-1), u&255};
    }
    int fromW=0, toW=0, cached[2]{-1,-1};
    Tap x[1920];
    uint8_t rows[2][1920], tmp[1920];

    void reset(int in, int out) {
        cached[0]=cached[1]=-1;
        if (in==fromW && out==toW) return;
        fromW=in; toW=out;
        if (in!=out) for (int i=0;i<out;i++) x[i]=tap(i,in,out);
    }
    const uint8_t* line(const uint8_t* plane, int stride, int y) {
        const auto* p=plane+size_t(y)*stride;
        if(fromW==toW) return p;
        int slot=y&1;
        if (cached[slot]!=y) {
            for(int i=0;i<toW;++i) {
                const auto& t=x[i];
                rows[slot][i]=uint8_t((p[t.a]*(256-t.t)+p[t.b]*t.t+128)>>8);
            }
            cached[slot]=y;
        }
        return rows[slot];
    }
    const uint8_t* get(const uint8_t* p,int stride,int j,int inH,int outH) {
        if(inH==outH) return line(p,stride,j);
        auto t=tap(j,inH,outH);
        auto* a=line(p,stride,t.a);
        if(!t.t) return a;
        auto* b=line(p,stride,t.b);
        for(int i=0;i<toW;i++) tmp[i]=uint8_t((a[i]*(256-t.t)+b[i]*t.t+128)>>8);
        return tmp;
    }
};

struct Converter {
    Rows luma,blue,red;
    // Eight luma samples share four chroma pairs. Compute in signed Q6,
    // saturating before packing to the game's 0xFFRRGGBB framebuffer.
    static void rgb(const uint8_t* y,const uint8_t* u,const uint8_t* v,
                    uint32_t* dst,int width,bool hd,bool full) {
        auto k=[](int x){return _mm_set1_epi16((short)x);};
        auto mul=[](__m128i a,__m128i b){return _mm_mullo_epi16(a,b);};
        auto pack=[](__m128i a,__m128i b){
            auto c=_mm_srai_epi16(_mm_adds_epi16(a,b),6);
            return _mm_packus_epi16(c,c);
        };
        auto chroma=[&](const uint8_t* p) {
            int val;
            std::memcpy(&val,p,4);
            auto c=_mm_unpacklo_epi8(_mm_cvtsi32_si128(val),k(0));
            c=_mm_sub_epi16(c,k(128));
            return _mm_unpacklo_epi16(c,c);
        };
        const auto rv=k(hd?(full?101:115):(full?90:102));
        const auto gu=k(hd?(full?-12:-14):(full?-22:-25));
        const auto gv=k(hd?(full?-30:-34):(full?-46:-52));
        const auto bu=k(hd?(full?119:135):(full?113:129));
        for(int i=0;i<width;i+=8) {
            auto yy=_mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i*)(y+i)),k(0));
            auto l=_mm_sub_epi16(yy,k(full?0:16));
            // 74.5/64 approximates 255/219 without clipping near white.
            auto scaled=full?_mm_slli_epi16(l,6):_mm_add_epi16(mul(l,k(74)),_mm_srai_epi16(l,1));
            auto base=_mm_add_epi16(scaled,k(32));
            auto cb=chroma(u+i/2),cr=chroma(v+i/2);
            auto r=pack(base,mul(cr,rv)),b=pack(base,mul(cb,bu));
            auto g=pack(base,_mm_add_epi16(mul(cb,gu),mul(cr,gv)));
            auto bg=_mm_unpacklo_epi8(b,g),ra=_mm_unpacklo_epi8(r,k(-1));
            _mm_storeu_si128((__m128i*)(dst+i),_mm_unpacklo_epi16(bg,ra));
            _mm_storeu_si128((__m128i*)(dst+i+4),_mm_unpackhi_epi16(bg,ra));
        }
    }
    bool convert(const uint8_t* y,const uint8_t* u,const uint8_t* v,
                 int w,int h,int sy,int sc,uint32_t* dst,bool hd,bool full) {
        if(!dst || !y || !u || !v || w<2 || h<2 || w>8192 || h>8192 ||
           (w&1) || (h&1) || sy<w || sc<w/2) return false;
        int dw=std::clamp((1080*w/h+4)&~7,8,1920);
        int dh=std::clamp((1920*h/w+1)&~1,2,1080);
        if(dw!=1920 || dh!=1080) std::fill_n(dst,1920*1080,0xff000000u);
        dst+=((1080-dh)/2)*1920+(1920-dw)/2;
        luma.reset(w,dw);blue.reset(w/2,dw/2);red.reset(w/2,dw/2);
        for(int j=0;j<dh;j+=2) {
            auto* cb=blue.get(u,sc,j/2,h/2,dh/2);
            auto* cr=red.get(v,sc,j/2,h/2,dh/2);
            for(int i=j;i<j+2;++i)
                rgb(luma.get(y,sy,i,h,dh),cb,cr,dst+i*1920,dw,hd,full);
        }
        return true;
    }
};
} // namespace stream_video
