#include "rate_policy.hpp"
#include "item_options.hpp"
#include <iostream>
#include <stdexcept>
using namespace bmd;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(){try{
    const SourceCadence rates[]={{24000,1001},{24,1},{25,1},{30000,1001},{30,1},{50,1},{60000,1001},{60,1}};
    const std::int64_t nums[]={25,30000,30},dens[]={1,1001,1};
    int matched=0;
    for(int i=0;i<8;++i)for(int j=0;j<3;++j){
        MediaSpec s;s.timescale=nums[j];s.duration=dens[j];
        std::string expected;
        if(i==0&&j==1)expected="23";
        if(i==1&&j==0)expected="222222222223";
        if(i==1&&j==2)expected="23";
        if(i==2&&j==2)expected="23232";
        check(telecine_pattern(s,rates[i])==expected,"Common-rate policy differs from agreed table");
        check(interlace_choice_enabled(s,rates[i])==expected.empty(),"Interlace control enabled on wrong path");
        if(!expected.empty()){
            ++matched;auto vfr=rates[i];vfr.vfr=true;check(telecine_pattern(s,vfr).empty(),"VFR selects fixed telecine");
            s.scan=Scan::Progressive;check(!interlace_choice_enabled(s,rates[i]),"Progressive output enables interlace selector");
            check(telecine_pattern(s,rates[i]).empty(),"Progressive output selects telecine");
        }
    }
    check(matched==4,"Missing telecine pair");
    {MediaSpec image;image.still=true;image.timescale=30;image.duration=1;
     check(telecine_pattern(image,{25,1}).empty()&&interlace_choice_enabled(image,{25,1}),"Still image's nominal FPS disables interlace controls");
     image.deinterlace="off";check(!interlace_choice_enabled(image,{30,1,false,true}),"Still interlaced field preservation enables assembly");
     image.input_scan="prog";check(interlace_choice_enabled(image,{30,1,false,true}),"Progressive still override disables assembly");}

    MediaSpec s;s.timescale=30000;s.duration=1001;
    check(telecine_pattern(s,{23976,1000}).empty(),"Rounded 23.976 treated as exact 24000/1001");
    check(telecine_pattern(s,{48000,2002})=="23","Equivalent rational rate not recognized");
    check(telecine_pattern(s,{}).empty(),"Unknown rate selects telecine");
    s.timescale=30;s.duration=1;
    check(telecine_pattern(s,{25,2,false,true})=="23232","send_field effective source rate not used");
    check(telecine_pattern(s,{25,1,false,true}).empty(),"25i mistaken for 25p film");
    s.deinterlace="off";check(telecine_pattern(s,{25,1,false,true}).empty(),"Woven input without deinterlace selects telecine");
    check(!interlace_choice_enabled(s,{25,1,false,true}),"Off interlaced frame preservation enables field assembly");
    auto preserve=video_rate_plan(s,{30000,1001,false,true,false});
    check(preserve.preserve_interlaced&&!preserve.top_first&&preserve.input_num==30000&&preserve.input_den==1001,"Off loses source frame rate/order");
    s.input_scan="prog";check(telecine_pattern(s,{25,1,false,true})=="23232","Explicit source scan override ignored");
    check(!video_rate_plan(s,{25,1,false,true}).preserve_interlaced,"Progressive override still preserves interlaced frames");
    s.input_scan="auto";
    for(int choice=0;choice<int(deinterlace_choices.size());++choice){
        MediaSpec m;apply_item_options(m,nlohmann::json{{"controls",{{std::to_string(IDC_ITEM_DEINTERLACE_FILTER),choice}}}}.dump());
        check(m.deinterlace==deinterlace_choices[choice].value,"Deinterlace GUI/engine selection differs");
        auto c=effective_cadence({30000,1001,false,true},m);
        if(m.deinterlace=="off")check(c.interlaced&&exact_rate(c.num,c.den,30000,1001),"Off changes input cadence");
        else if(is_ivtc(m.deinterlace))check(!c.interlaced&&exact_rate(c.num,c.den,24000,1001),"IVTC does not produce 4/5 rate");
        else if(field_rate_deinterlace(m.deinterlace))check(!c.interlaced&&exact_rate(c.num,c.den,60000,1001),"Field-rate deinterlacer loses motion phases");
        else check(!c.interlaced&&exact_rate(c.num,c.den,30000,1001),"Keep field changes frame rate");
        m.input_scan="prog";c=effective_cadence({30000,1001,false,true},m);
        check(!c.interlaced&&exact_rate(c.num,c.den,30000,1001),"Progressive override is processed as fields");
    }
    s.input_scan="bff";s.deinterlace="bob";preserve=video_rate_plan(s,{25,1,false,false});
    check(preserve.source_interlaced&&!preserve.top_first&&preserve.input_num==50,"BFF override ignored by Bob");
    s.input_scan="auto";s.deinterlace="ivtc";
    check(telecine_pattern(s,{30000,1001,false,true}).empty(),"23.976 IVTC selects 24-to-60 cadence");
    s.timescale=30000;s.duration=1001;check(telecine_pattern(s,{30000,1001,false,true})=="23","IVTC effective rate not used for output telecine");
    s.deinterlace="ivtc-bwdif";check(telecine_pattern(s,{30000,1001,false,true})=="23","IVTC + BWDIF doubles rate or loses output telecine");
    check(deinterlace_value(5)=="ivtc"&&deinterlace_value(6)=="ivtc-bwdif"&&deinterlace_value(7)=="separatefields"&&deinterlace_value(11)=="off","IVTC + BWDIF must immediately follow IVTC");
    auto chain=deinterlace_chain(s,true);
    check(chain.find("fieldmatch=")<chain.find("bwdif=mode=send_frame:parity=auto:deint=interlaced")&&chain.find("bwdif=")<chain.find("decimate="),"Repair must occur before decimation and before clearing flags");
    for(int choice=0;choice<5;++choice){
        MediaSpec m;apply_item_options(m,nlohmann::json{{"controls",{{std::to_string(IDC_ITEM_INTERLACE_FILTER),choice}}}}.dump());
        check(int(m.interlace_filter)==choice,"Interlace menu/engine mapping differs");
    }
    check(int(InterlaceFilter::LinearAlt)==3&&int(InterlaceFilter::Lanczos)==4,"Previous interlace selections moved");
    check(packed_interlace(InterlaceFilter::Lanczos)&&!packed_interlace(InterlaceFilter::Simple),"Wrong field assembly path");
    check(std::string(interlace_name(InterlaceFilter::Lanczos))=="Lanczos VLPF","Wrong Lanczos UI name");
    MediaSpec psf;psf.deinterlace="weave-psf";
    check(deinterlace_value(11)=="off"&&deinterlace_value(12)=="weave-psf","PsF changes previous saved selections");
    for(auto fps:{SourceCadence{25,1,false,true},SourceCadence{30000,1001,false,true}}){
        auto e=effective_cadence(fps,psf);check(!e.interlaced&&e.num==fps.num&&e.den==fps.den,"PsF changes source frame rate");
        check(!video_rate_plan(psf,fps).preserve_interlaced,"PsF retains field scaling");
    }
    psf.scan=Scan::TFF;psf.timescale=30;psf.duration=1;
    check(telecine_pattern(psf,{25,1,false,true})=="23232","PsF rate not available to normal cadence selection");
    check(!half_height_deinterlace(psf.deinterlace)&&!field_rate_deinterlace(psf.deinterlace),"PsF changes raster height or doubles FPS");
    psf.input_scan="prog";check(deinterlace_chain(psf,true).empty(),"Explicit Progressive does not bypass PsF");
    std::cout<<"PASS: all 24 common-rate pairs, exact fractions, VFR, scan/deinterlace and selector policy\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
