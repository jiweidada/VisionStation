#include "Internal.hpp"

namespace sdk {
// Decode a delivered frame only. No access to camera state, transport or live buffers.
void toRgb8(const VscFrame& f,uint8_t* dst,uint64_t capacity) {
    const auto w=f.width,h=f.height;
    require(f.data && w && h && uint64_t(w)*h<=64u*1024*1024,VSC_BAD_FRAME,"Invalid image dimensions");
    require(capacity>=uint64_t(w)*h*3,VSC_BUFFER_TOO_SMALL,"Need width * height * 3 output bytes");
    bool bayer=false;
    unsigned bits=0;
    switch (f.pixelFormat) {
    case ARV_PIXEL_FORMAT_RGB_8_PACKED: bits=24; break;
    case ARV_PIXEL_FORMAT_MONO_8: bits=8; break;
    case ARV_PIXEL_FORMAT_MONO_10: bits=10; break;
    case ARV_PIXEL_FORMAT_MONO_12: bits=12; break;
    case ARV_PIXEL_FORMAT_BAYER_RG_8: bits=8; bayer=true; break;
    case ARV_PIXEL_FORMAT_BAYER_RG_10: bits=10; bayer=true; break;
    case ARV_PIXEL_FORMAT_BAYER_RG_12: bits=12; bayer=true; break;
    default: throw Failure(VSC_UNSUPPORTED,"No RGB converter for this PFNC format");
    }
    require(f.strideBytes>=uint64_t(w)*((bits+7)/8) && uint64_t(h)*f.strideBytes<=f.size,
            VSC_BAD_FRAME,"Invalid row layout");
    if (bits==24) {
        for (uint32_t y=0;y<h;++y)
            std::memcpy(dst+size_t(y)*w*3,f.data+size_t(y)*f.strideBytes,size_t(w)*3);
        return;
    }
    std::vector<uint8_t> grey(size_t(w)*h);
    const unsigned max=(1u<<bits)-1;
    for (uint32_t y=0;y<h;++y) {
        auto* row=f.data+size_t(y)*f.strideBytes;
        auto* out=grey.data()+size_t(y)*w;
        if (bits==8) {std::memcpy(out,row,w); continue;}
        for (uint32_t x=0;x<w;++x,row+=2) {
            unsigned v=f.bigEndian ? row[0]*256u+row[1] : row[1]*256u+row[0];
            if (v>max) throw Failure(VSC_BAD_FRAME,"Pixel exceeds declared bit depth");
            out[x]=uint8_t((v*255+max/2)/max);
        }
    }
    if (!bayer) {
        for (auto val:grey) { *dst++=val; *dst++=val; *dst++=val; }
        return;
    }
    require(w>=2 && h>=2,VSC_BAD_FRAME,"Bayer image must be at least 2x2");
    // RGGB, bilinear interpolation with mirrored borders.
    for (uint32_t y=0;y<h;++y) {
        auto* row=grey.data()+size_t(y)*w;
        auto* up=grey.data()+size_t(y?y-1:1)*w;
        auto* down=grey.data()+size_t(y+1<h?y+1:h-2)*w;
        for (uint32_t x=0;x<w;++x,dst+=3) {
            auto l=x?x-1:1, r=x+1<w?x+1:w-2;
            int lr=row[l]+row[r],ud=up[x]+down[x];
            int channel=(y&1u)?2:0;
            if ((x&1u)==(y&1u)) {
                dst[channel]=row[x];
                dst[1]=uint8_t((lr+ud+2)/4);
                dst[2-channel]=uint8_t((up[l]+up[r]+down[l]+down[r]+2)/4);
            } else {
                dst[1]=row[x];
                dst[channel]=uint8_t((lr+1)/2);
                dst[2-channel]=uint8_t((ud+1)/2);
            }
        }
    }
}
}
