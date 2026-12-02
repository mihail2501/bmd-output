#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace bmd {
// Vertical 2:1 Lanczos3 reduction directly onto the field's sample lattice.
// A retained row y is centred at source row y: top=0,2,...; bottom=1,3,... .
// This gives the fields their one-source-row spatial separation without an
// intermediate resize or an alternating whole-image displacement.
// h(d)=sinc(d/2)*sinc(d/6), |d|<6. At integer centres the even nonzero
// offsets vanish, leaving d=0,+/-1,+/-3,+/-5. Normalised Q18 coefficients
// sum to exactly 1 to preserve constant Y/U/V, including clamped boundaries.
inline void lanczos_vlpf_row(std::uint8_t* dst,const std::uint8_t* src,
                             std::ptrdiff_t stride,int height,int y,std::size_t bytes) {
    constexpr int scale=1<<18,weight0=131448,weight1=79910,weight3=-17758,weight5=3196;
    static_assert(weight0+2*(weight1+weight3+weight5)==scale);
    const auto row=[&](int offset){return src+std::ptrdiff_t(std::clamp(y+offset,0,height-1))*stride;};
    const auto* current=row(0);
    const auto* above1=row(-1);const auto* below1=row(1);
    const auto* above3=row(-3);const auto* below3=row(3);
    const auto* above5=row(-5);const auto* below5=row(5);
    // Packed UYVY has the same vertical grid for Y/U/V. Each byte column is
    // filtered independently; chroma never crosses between temporal samples.
    for(std::size_t x=0;x<bytes;++x){
        const int value=weight0*current[x]+weight1*(int(above1[x])+below1[x])
                       +weight3*(int(above3[x])+below3[x])+weight5*(int(above5[x])+below5[x]);
        dst[x]=std::uint8_t((std::clamp(value,0,255*scale)+scale/2)/scale);
    }
}
}
