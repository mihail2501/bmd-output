#pragma once
#include <string_view>

namespace bmd {
struct ChromaGrid { int x=1, y=1; };

inline const char* chroma_label(ChromaGrid grid) {
    if(grid.x==1&&grid.y==1)return "4:4:4";
    if(grid.x==2&&grid.y==1)return "4:2:2";
    if(grid.x==2&&grid.y==2)return "4:2:0";
    if(grid.x==1&&grid.y==2)return "4:4:0";
    if(grid.x==4&&grid.y==1)return "4:1:1";
    if(grid.x==4&&grid.y==4)return "4:1:0";
    return "";
}

inline ChromaGrid crop_grid(ChromaGrid source,bool interlaced,std::string_view deinterlace,std::string_view input_scan) {
    if(interlaced&&(deinterlace=="off"||deinterlace=="bob"||deinterlace=="separatefields"||
                    deinterlace=="field-top"||deinterlace=="field-bottom"))return {2,1};
    if(deinterlace=="weave-psf"&&input_scan!="prog")source.y=1;
    return source;
}

inline int round_crop_up(int value,int step) {
    return value>=0?(value+step-1)/step*step:value/step*step;
}
}
