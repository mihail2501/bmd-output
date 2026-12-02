#pragma once
#include <windows.h>
#include "preview.hpp"
#include "preview_layout.hpp"

// Compose the image and its letterbox bars in memory, then make one visible
// copy. Never clear the visible video area as a separate paint operation.
class PreviewSurface {
public:
    ~PreviewSurface(){reset();}
    PreviewSurface()=default;
    PreviewSurface(const PreviewSurface&)=delete;
    PreviewSurface& operator=(const PreviewSurface&)=delete;
    bool paint(HDC target,const RECT& client,const bmd::PreviewFrame& frame,
               const std::vector<unsigned char>& rgb,bool keep,int aspect) {
        const int width=client.right-client.left,height=client.bottom-client.top;
        if(width<1 || height<1)return true;
        if(!ensure(target,width,height))return false;
        RECT full{0,0,width,height};
        FillRect(dc_,&full,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        if(!rgb.empty()) {
            const auto picture=bmd::preview_picture_rect(width,height,frame.width,frame.height,frame.sar,keep,aspect);
            BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth=frame.width;info.bmiHeader.biHeight=-frame.height;
            info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
            const bool smooth=bmd::preview_smoothing(frame.width,frame.height,picture.width,picture.height);
            SetStretchBltMode(dc_,smooth?HALFTONE:COLORONCOLOR);
            if(smooth)SetBrushOrgEx(dc_,0,0,nullptr);
            const int copied=StretchDIBits(dc_,picture.x,picture.y,picture.width,picture.height,0,0,frame.width,frame.height,
                rgb.data(),&info,DIB_RGB_COLORS,SRCCOPY);
            if(copied==0 || copied==GDI_ERROR)return false;
        }
        return BitBlt(target,client.left,client.top,width,height,dc_,0,0,SRCCOPY)!=FALSE;
    }
    void reset() {
        if(dc_){SelectObject(dc_,old_);DeleteObject(bitmap_);DeleteDC(dc_);}
        dc_=nullptr;bitmap_=nullptr;old_=nullptr;width_=height_=0;
    }
private:
    bool ensure(HDC target,int width,int height) {
        if(dc_&&width==width_&&height==height_)return true;
        HDC dc=CreateCompatibleDC(target);if(!dc)return false;
        HBITMAP bitmap=CreateCompatibleBitmap(target,width,height);
        if(!bitmap){DeleteDC(dc);return false;}
        HGDIOBJ old=SelectObject(dc,bitmap);
        if(!old||old==HGDI_ERROR){DeleteObject(bitmap);DeleteDC(dc);return false;}
        reset();dc_=dc;bitmap_=bitmap;old_=old;width_=width;height_=height;return true;
    }
    HDC dc_=nullptr;
    HBITMAP bitmap_=nullptr;
    HGDIOBJ old_=nullptr;
    int width_=0,height_=0;
};
