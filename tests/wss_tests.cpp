#include "wss.hpp"
#include "item_options.hpp"
#include "output_spec.hpp"
#include <algorithm>
#include <iostream>
#include <vector>
using J=nlohmann::json;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>static void rejects(F f){bool caught=false;try{f();}catch(const std::exception&){caught=true;}check(caught,"Invalid WSS options accepted");}
// Independent slicer: recover the 5 MHz elements from the 13.5 MHz Y samples,
// then recognise the published preamble and all fourteen Manchester bits.
static unsigned slice(const bmd::WssLine& line){
    std::string chips;
    for(int n=0;n<137;++n){int x=int(std::lround((11+(n+.5)*.2)*13.5-132));chips+=line[2*x+1]>94?'1':'0';}
    check(chips.substr(0,29)=="11111000111000111000111000111","Run-in / phase mismatch");
    check(chips.substr(29,24)=="000111100011110000011111","Start code mismatch");
    unsigned word=0;
    for(int n=0;n<14;++n){auto bit=chips.substr(53+6*n,6);check(bit=="000111"||bit=="111000","Bi-phase code corrupt");if(bit=="111000")word|=1U<<n;}
    return word;
}
int main(){try{
    check(bmd::wss_supported(720,576,1,25,true)&&bmd::wss_supported(720,576,1000,25000,true),"PAL rate aliases rejected");
    for(auto values:{std::array<int,5>{720,576,1,50,1},{720,576,1,25,0},{720,480,1001,30000,1},{720,486,1001,30000,1},{1920,1080,1,25,1},{720,576,0,25,1}})
        check(!bmd::wss_supported(values[0],values[1],values[2],values[3],values[4]),"Non-PAL WSS enabled");
    const unsigned formats[]={8,1,2,11,4,13,14,7};int cases=0;
    for(int aspect=0;aspect<8;++aspect)for(int open=0;open<3;++open)for(unsigned flags=0;flags<128;++flags){
        bmd::WssSettings s;s.aspect=aspect;s.open_subtitles=open;s.film=flags&1;s.colour_plus=flags&2;s.helper=flags&4;s.teletext=flags&8;s.surround=flags&16;s.copyright_asserted=flags&32;s.copy_restricted=flags&64;
        if(s.helper&&!bmd::wss_helper_allowed(aspect)){rejects([&]{bmd::wss_word(s);});continue;}
        unsigned expected=formats[aspect]|((flags&1)?16:0)|((flags&2)?32:0)|((flags&4)?64:0)|((flags&8)?256:0)|((flags&16)?2048:0)|((flags&32)?4096:0)|((flags&64)?8192:0)|(open==1?512:open==2?1024:0);
        check(bmd::wss_word(s)==expected,"Field values / bit order / parity mismatch");
        auto line=bmd::wss_line(s);check(slice(line)==expected,"Raster did not decode to settings");
        for(int x=0;x<720;++x){check(line[2*x]==128,"WSS has non-neutral chroma");check(line[2*x+1]>=16&&line[2*x+1]<=172,"WSS amplitude outside 0..500 mV");if(x<15||x>388)check(line[2*x+1]==16,"Guard region is not black");}
        check(line[2*16+1]>16&&line[2*17+1]<172&&line[2*16+1]<94&&line[2*17+1]>94,"First half-amplitude edge is not at x=16.5");++cases;
    }
    bmd::WssSettings bad;bad.aspect=8;rejects([&]{bmd::wss_line(bad);});bad.aspect=-1;rejects([&]{bmd::wss_detail(bad);});bad.aspect=0;bad.open_subtitles=3;rejects([&]{bmd::wss_word(bad);});
    bmd::MediaSpec spec;J item={{"controls",{{"1500",true},{"1502",7},{"1504",true},{"1506",true},{"1510",true},{"1512",2},{"1514",true},{"1516",true},{"1518",true}}}};
    bmd::apply_item_options(spec,item.dump());check(spec.wss.enabled&&bmd::wss_word(spec.wss)==0x3d37,"GUI controls do not reach WSS");
    check(spec.resize=="lanczos"&&spec.sar_num==16&&spec.sar_den==15,"WSS changed image settings");
    auto invalid=item;invalid["controls"]["1502"]=99;rejects([&]{bmd::apply_item_options(spec,invalid.dump());});
    invalid=item;invalid["controls"]["1512"]=3;rejects([&]{bmd::apply_item_options(spec,invalid.dump());});
    invalid=item;invalid["controls"]["1508"]=true;rejects([&]{bmd::apply_item_options(spec,invalid.dump());});
    spec.width=1920;spec.height=1080;bmd::apply_item_options(spec,invalid.dump());check(!spec.wss.enabled,"Inactive WSS reads stale controls on HD output");
    spec.width=720;spec.height=576;spec.scan=bmd::Scan::Progressive;bmd::apply_item_options(spec,invalid.dump());check(!spec.wss.enabled,"WSS active on progressive output");
    invalid["controls"]["1500"]=false;spec.scan=bmd::Scan::TFF;bmd::apply_item_options(spec,invalid.dump());check(!spec.wss.enabled,"Disabled WSS reads stale selections");
    bmd::Options options;options.settings_json=item.dump();options.aspect="16:9";auto output=bmd::output_spec(720,576,1,25,bmd::Scan::TFF,options);check(output.wss.enabled&&output.sar_num==64&&output.sar_den==45,"Shared output settings lost WSS or changed DAR");
    std::vector<std::uint8_t> pixels(720*576*2,55),before=pixels;bmd::write_wss_line(pixels.data(),bmd::wss_line(output.wss));check(std::equal(pixels.begin()+1440,pixels.end(),before.begin()+1440),"WSS modified rows after y=0");
    std::cout<<"PASS: "<<cases<<" WSS field combinations decoded from 13.5 MHz raster; mode gating / parity / levels / first-row-only / options\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
