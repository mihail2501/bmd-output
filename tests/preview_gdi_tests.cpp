#include <windows.h>
#include "preview_win.hpp"
#include <iostream>
#include <stdexcept>

int main(){try{
    HDC dc=CreateCompatibleDC(nullptr);if(!dc)throw std::runtime_error("Cannot create test DC");
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=8;info.bmiHeader.biHeight=-8;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;void* pixels=nullptr;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);if(!bitmap)throw std::runtime_error("Cannot create test bitmap");
    auto old=SelectObject(dc,bitmap);
    bmd::PreviewFrame frame;frame.width=4;frame.height=2;frame.sar=1;
    std::vector<unsigned char> green(4*2*4);for(std::size_t i=0;i<green.size();i+=4){green[i+1]=255;green[i+3]=255;}
    PreviewSurface surface;RECT client{0,0,8,8};
    if(!surface.paint(dc,client,frame,green,true,0))throw std::runtime_error("Buffered presentation failed");GdiFlush();
    auto* rgb=static_cast<unsigned char*>(pixels);
    for(int y=0;y<8;++y)for(int x=0;x<8;++x){auto at=(y*8+x)*4;int expected=y>=2&&y<6?255:0;if(rgb[at]!=0||rgb[at+1]!=expected||rgb[at+2]!=0)throw std::runtime_error("Composed image/bars incorrect");}
    if(!surface.paint(dc,client,frame,green,false,0))throw std::runtime_error("Stretch presentation failed");GdiFlush();
    for(int y=0;y<8;++y)if(rgb[y*8*4+1]!=255)throw std::runtime_error("Old letterbox bars retained");
    // Distinct adjacent pixels must become solid integer-sized blocks, without
    // HALFTONE blending. Both equal and unequal integral axes are intentional.
    std::vector<unsigned char> pattern(4*2*4);
    for(int y=0;y<2;++y)for(int x=0;x<4;++x){auto at=(y*4+x)*4;pattern[at]=17+x*47;pattern[at+1]=31+y*151;pattern[at+2]=215-x*41;pattern[at+3]=255;}
    if(!surface.paint(dc,client,frame,pattern,false,0))throw std::runtime_error("Integer zoom failed");GdiFlush();
    for(int y=0;y<8;++y)for(int x=0;x<8;++x)for(int c=0;c<3;++c)
        if(rgb[(y*8+x)*4+c]!=pattern[((y/4)*4+x/2)*4+c])throw std::runtime_error("Integer zoom interpolated a source pixel");
    RECT same{0,0,4,2};if(!surface.paint(dc,same,frame,pattern,false,0))throw std::runtime_error("1:1 paint failed");GdiFlush();
    for(int y=0;y<2;++y)for(int x=0;x<4;++x)for(int c=0;c<3;++c)
        if(rgb[(y*8+x)*4+c]!=pattern[(y*4+x)*4+c])throw std::runtime_error("1:1 changed a source pixel");
    frame.width=2;frame.height=2;pattern.resize(16);
    RECT triple{0,0,6,6};if(!surface.paint(dc,triple,frame,pattern,false,0))throw std::runtime_error("3:1 paint failed");GdiFlush();
    for(int y=0;y<6;++y)for(int x=0;x<6;++x)for(int c=0;c<3;++c)
        if(rgb[(y*8+x)*4+c]!=pattern[((y/3)*2+x/3)*4+c])throw std::runtime_error("3:1 interpolated a source pixel");
    surface.reset();SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
    std::cout<<"PASS: offscreen composition, bars, stretch, pixel-exact 1:1, 2x4 and 3:1 zoom\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
