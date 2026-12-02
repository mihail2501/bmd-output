#include "item_options.hpp"
#include "subtitle_choices.hpp"
#include "subtitle_text.hpp"
#include "audio_paths.hpp"
#include "output_spec.hpp"
#include <iostream>
using J=nlohmann::json;
static int checks=0;
static void check(bool b,const char* why){++checks;if(!b)throw std::runtime_error(why);}
template<class F>static void rejects(F f){bool caught=false;try{f();}catch(...){caught=true;}check(caught,"Invalid subtitle options accepted");}
int main(){try{
 bmd::MediaSpec s;J item={{"subtitle1_index",3},{"subtitle2_index",0},{"controls",{
 {std::to_string(IDC_ITEM_SUB1_FONT),u8"字体"},{std::to_string(IDC_ITEM_SUB1_SIZE),"48"},{std::to_string(IDC_ITEM_SUB1_BOLD),true},
 {std::to_string(IDC_ITEM_SUB1_DELAY),"1200"},{std::to_string(IDC_ITEM_SUB2_EXTERNAL),true},{std::to_string(IDC_ITEM_SUB2_FILE),u8"sub/字幕.srt"},
 {std::to_string(IDC_ITEM_SUB2_ENCODING),1},{std::to_string(IDC_ITEM_SUB2_DELAY),"-250"}}}};
 bmd::apply_item_options(s,item.dump());check(s.subtitles[0].stream==3&&s.subtitles[0].file.empty(),"Internal absolute track index lost");check(s.subtitles[0].font==u8"字体"&&s.subtitles[0].bold&&s.subtitles[0].size==48,"Font family/Bold/size lost");check(s.subtitles[0].delay==1.2&&s.subtitles[1].delay==-.25,"Independent delay / units lost");check(s.subtitles[1].file==u8"sub/字幕.srt"&&s.subtitles[1].encoding=="WINDOWS-1251","External subtitle path/encoding lost");
 auto invalid=item;invalid["controls"][std::to_string(IDC_ITEM_SUB2_FILE)]="";rejects([&]{bmd::apply_item_options(s,invalid.dump());});
 for(auto key:{IDC_ITEM_SUB1_SIZE,IDC_ITEM_SUB1_DELAY})for(auto bad:{"-1e9","nan","bad"}){invalid=item;invalid["controls"][std::to_string(key)]=bad;rejects([&]{bmd::apply_item_options(s,invalid.dump());});}
 for(auto bad:{"0","201","1.5"}){invalid=item;invalid["controls"][std::to_string(IDC_ITEM_SUB1_SIZE)]=bad;rejects([&]{bmd::apply_item_options(s,invalid.dump());});}
 invalid=item;invalid["subtitle1_index"]=-3;rejects([&]{bmd::apply_item_options(s,invalid.dump());});
 bmd::apply_item_options(s,J{{"controls",{{std::to_string(IDC_ITEM_SUB1_EXTERNAL),true},{std::to_string(IDC_ITEM_SUB1_FILE),"missing"},{std::to_string(IDC_ITEM_SUB1_SIZE),"invalid"}}}}.dump());check(s.subtitles[0].stream==-2&&s.subtitles[1].stream==-2,"Disabled layer reads inactive options");
 check(bmd::subtitle_vertical_margin==.08,"Agreed vertical margin lost");
 check(bmd::subtitle_bom_utf8(std::string("\xff\xfe",2)+std::string("A\0\x3d\xd8\x00\xde",6))==u8"A😀","UTF-16 LE/surrogate conversion failed");
 check(bmd::subtitle_bom_utf8(std::string("\xfe\xff\0A",4))=="A","UTF-16 BE conversion failed");
 check(bmd::subtitle_bom_utf8(std::string("\xff\xfe\0\0A\0\0\0",8))=="A","UTF-32 LE conversion failed");
 check(bmd::subtitle_bom_utf8(std::string("\0\0\xfe\xff\0\0\0A",8))=="A","UTF-32 BE conversion failed");
 check(bmd::subtitle_bom_utf8("\xef\xbb\xbfHello")=="Hello","UTF-8 BOM lost text");
 rejects([]{bmd::subtitle_bom_utf8(std::string("\xff\xfe\0\xd8",4));});
 rejects([]{bmd::subtitle_bom_utf8(std::string("\xff\xfeX",3));});

 for(auto codec:{"ass","ssa","subrip","srt","hdmv_pgs_subtitle","dvd_subtitle","mov_text"}){
  J stream={{"type","subtitle"},{"index",8},{"codec",codec}};check(bmd::subtitle_supported(stream,0)==(std::string(codec)=="ass"||std::string(codec)=="ssa"||std::string(codec)=="subrip"||std::string(codec)=="srt"),"Primary format set wrong");check(bmd::subtitle_supported(stream,1)==(std::string(codec)=="subrip"||std::string(codec)=="srt"),"Secondary exposes unsupported format");
 }
 namespace fs=std::filesystem;auto root=fs::absolute("subtitle-program"),lists=fs::absolute("subtitle-lists");J paths={{"controls",{{std::to_string(IDC_ITEM_LOGO_FILE),"logo.png"},{std::to_string(IDC_ITEM_AUDIO_FILE),"audio.wav"},{std::to_string(IDC_ITEM_SUB1_FILE),u8"sub/字幕.ass"},{std::to_string(IDC_ITEM_SUB2_FILE),u8"sub/русский.srt"}}}};
 auto original=paths,resolved=bmd::resolve_item_paths(paths,root),exported=bmd::rebase_item_paths(paths,root,lists);check(bmd::resolve_item_paths(exported,lists)==resolved&&paths==original,"Subtitle export/import changes assets or live settings");
 bmd::Options o;o.aspect="16:9";o.settings_json=J{{"controls",{{std::to_string(IDC_ITEM_RESIZE_FILTER),6}}}}.dump();auto output=bmd::output_spec(720,486,1001,30000,bmd::Scan::BFF,o);check(output.sar_num==1&&output.sar_den==1&&output.subtitle_sar_num==6&&output.subtitle_sar_den==5,"None destroyed physical SD subtitle geometry");
 std::cout<<"PASS: "<<checks<<" subtitle options / format / path checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
