#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cwchar>
#include <algorithm>
#include <string>
#include <vector>
struct SubtitleFont {std::wstring family;bool bold=false;};
inline int CALLBACK subtitle_font_enum(const LOGFONTW* lf,const TEXTMETRICW*,DWORD,LPARAM context){
 auto& fonts=*reinterpret_cast<std::vector<SubtitleFont>*>(context);std::wstring name=lf->lfFaceName;if(name.empty()||name[0]==L'@')return 1;
 auto at=std::find_if(fonts.begin(),fonts.end(),[&](const SubtitleFont& f){return _wcsicmp(f.family.c_str(),name.c_str())==0;});
 if(at==fonts.end())fonts.push_back({name,lf->lfWeight>=FW_BOLD});else at->bold|=lf->lfWeight>=FW_BOLD;return 1;
}
inline std::vector<SubtitleFont> subtitle_fonts(const std::wstring& family={}){
 std::vector<SubtitleFont> result;HDC dc=CreateCompatibleDC(nullptr);if(!dc)return result;LOGFONTW lf{};lf.lfCharSet=DEFAULT_CHARSET;
 if(!family.empty())std::wcsncpy(lf.lfFaceName,family.c_str(),LF_FACESIZE-1);
 EnumFontFamiliesExW(dc,&lf,subtitle_font_enum,reinterpret_cast<LPARAM>(&result),0);DeleteDC(dc);
 // Enumerating all families can report only their regular face. Query each
 // family separately so the Bold flag describes installed faces, not synthesis.
 if(family.empty())for(auto& f:result){auto faces=subtitle_fonts(f.family);for(auto& face:faces)f.bold|=face.bold;}
 std::sort(result.begin(),result.end(),[](auto& a,auto& b){return _wcsicmp(a.family.c_str(),b.family.c_str())<0;});return result;
}
inline bool subtitle_real_bold(const std::wstring& family){for(auto& f:subtitle_fonts(family))if(_wcsicmp(f.family.c_str(),family.c_str())==0&&f.bold)return true;return false;}
#endif
