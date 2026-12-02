#include "playlist_output.hpp"
#include "playlist_runtime.hpp"
#include "output_modes.hpp"
#include <iostream>
using J=nlohmann::json;
static int checks=0;
static void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
static J without_output(J item){
    for(const char* name:{"mode","mode_name","mode_spec","connection","aspect"})item.erase(name);
    if(item.contains("controls"))for(int id:{IDC_ITEM_OUTPUT_CONNECTION,IDC_ITEM_OUTPUT_RESOLUTION,IDC_ITEM_OUTPUT_RATE})item["controls"].erase(std::to_string(id));
    return item;
}
int main(){try{
    J defaults={{"file","new.vob"},{"mode",0},{"skip",false},{"audio_index",-1},{"probe",{{"best_video",0},{"seconds",12.0}}},
        {"controls",{{std::to_string(IDC_ITEM_SD_ASPECT),0},{std::to_string(IDC_ITEM_RESIZE_FILTER),0},
                     {std::to_string(IDC_ITEM_DEINTERLACE_FILTER),0},{std::to_string(IDC_ITEM_VIDEO_TRIM),false},
                     {std::to_string(IDC_ITEM_VIDEO_FROM),"00:00:00.000"},{std::to_string(IDC_ITEM_VIDEO_TO),"00:00:00.000"}}}};
    J custom=defaults;custom["file"]="custom.mpg";custom["mode"]=123;custom["mode_name"]="Old mode";custom["mode_spec"]={{"id",123}};custom["aspect"]="auto";custom["connection"]="sdi";custom["skip"]=true;
    custom["source_fps"]=29.97;custom["audio_index"]=2;custom["audio_external_index"]=4;custom["subtitle1_index"]=5;
    auto& c=custom["controls"];
    c[std::to_string(IDC_ITEM_SD_ASPECT)]=1;c[std::to_string(IDC_ITEM_VIDEO_TRIM)]=true;c[std::to_string(IDC_ITEM_VIDEO_FROM)]="132.52";
    c[std::to_string(IDC_ITEM_CROP)]=true;c[std::to_string(IDC_ITEM_CROP_TOP)]="17";c[std::to_string(IDC_ITEM_RESIZE_FILTER)]=6;
    c[std::to_string(IDC_ITEM_DEINTERLACE_FILTER)]=12;c[std::to_string(IDC_ITEM_INTERLACE_FILTER)]=4;
    c[std::to_string(IDC_ITEM_AUDIO_EXTERNAL)]=true;c[std::to_string(IDC_ITEM_AUDIO_FILE)]="audio/track.wav";c[std::to_string(IDC_ITEM_AUDIO_FROM)]=".5";
    c[std::to_string(IDC_ITEM_SUB1_FILE)]="subs.ass";c[std::to_string(IDC_ITEM_LOGO)]=true;c[std::to_string(IDC_ITEM_LOGO_FILE)]="logo.png";
    c[std::to_string(IDC_ITEM_WSS_ENABLE)]=true;c[std::to_string(IDC_ITEM_WSS_ASPECT)]=7;
    J duplicate=custom;duplicate["controls"][std::to_string(IDC_ITEM_SD_ASPECT)]=0;
    J rows=J::array({defaults,custom,duplicate});const J original=rows;
    bmd::PlaylistOutput pal{bmd::output_mode_json(*bmd::virtual_mode(bmd::fourcc("pal "))),"component",{2,0,1}};
    pal.mode["available"]=true;
    check(bmd::playlist_activation(rows,-1)==bmd::PlaylistActivation::None&&bmd::playlist_activation(rows,3)==bmd::PlaylistActivation::None,"Empty-area double click activates a selected row");
    check(bmd::playlist_activation(rows,0)==bmd::PlaylistActivation::Settings,"Unset mode must open Settings");
    check(bmd::playlist_activation(rows,1)==bmd::PlaylistActivation::Play,"Configured mode must start playback");
    check(bmd::apply_playlist_output(rows,pal,true)==1,"Only-unset scope includes configured entries");
    check(rows[1]==original[1]&&rows[2]==original[2],"Only-unset scope changes existing settings");
    check(without_output(rows[0])==without_output(original[0]),"New item defaults or source metadata reset");
    check(rows[0]["aspect"]=="4:3"&&rows[0]["connection"]=="component"&&!rows[0]["mode_spec"].contains("available"),"Wrong canonical output metadata");
    check(bmd::playlist_activation(rows,0)==bmd::PlaylistActivation::Play,"Applied row still opens Settings");
    check(bmd::apply_playlist_output(rows,pal,true)==0,"Repeated only-unset operation touches configured rows");
    bmd::PlaylistRuntime runtime;runtime.reset(3);runtime.play(1);runtime.target(2);
    const auto playing=runtime.current_id(),pending=runtime.id(2);const J playing_snapshot=rows[1];
    check(bmd::apply_playlist_output(rows,pal,false)==2,"All-scope changed count includes identical rows or omits duplicates");
    check(playing_snapshot==original[1]&&runtime.current_id()==playing&&runtime.id(2)==pending,"Mass update changes active snapshot/identities");
    for(int i=0;i<3;++i){
        check(without_output(rows[i])==without_output(original[i]),"Output application overwrites individual filters, tracks, paths, Skip or probe");
        check(rows[i]["mode"]==pal.mode["id"]&&rows[i]["mode_name"]==pal.mode["name"],"Mode labels/spec not copied");
        check(rows[i]["controls"][std::to_string(IDC_ITEM_OUTPUT_RATE)]==1,"Output control indices missing");
    }
    check(rows[1]["aspect"]=="16:9"&&rows[2]["aspect"]=="4:3","Source editor aspect overwrites each target's Filters choice");
    J manual=original[1];bmd::set_playlist_output(manual,pal);check(manual==rows[1],"Mass/manual output paths differ");
    check(bmd::apply_playlist_output(rows,pal,false)==0,"Applying the same output reports nonexistent changes");
    auto hd=pal;hd.mode=bmd::output_mode_json(*bmd::virtual_mode(bmd::fourcc("hp50")));hd.connection="current";hd.indices={0,1,0};
    check(bmd::apply_playlist_output(rows,hd,false)==3,"SD->HD update misses entries");
    for(auto& item:rows)check(item["aspect"]=="auto","HD does not follow manual Output aspect behaviour");
    bmd::apply_playlist_output(rows,pal,false);check(rows[1]["aspect"]=="16:9"&&rows[2]["aspect"]=="4:3","SD aspect lost across HD round-trip");
    const J saved=rows;auto invalid=pal;invalid.mode["available"]=false;bool rejected=false;
    try{bmd::apply_playlist_output(rows,invalid,false);}catch(const std::exception&){rejected=true;}
    check(rejected&&rows==saved,"Unavailable mode accepted or partially applied");
    // A bad destination must not leave the earlier good destination changed.
    J bad=J::array({defaults,custom});bad[1]["controls"]="invalid";const J before=bad;rejected=false;
    try{bmd::apply_playlist_output(bad,pal,false);}catch(const std::exception&){rejected=true;}
    check(rejected&&bad==before,"Failed mass operation commits only part of the playlist");
    auto unavailable=rows;unavailable[1]["mode_spec"]["available"]=false;
    check(bmd::playlist_activation(unavailable,1)==bmd::PlaylistActivation::Play,"Saved unavailable mode silently opens Settings instead of normal playback validation");
    runtime.reset(3);runtime.play(0);runtime.target(2);const auto clicked=runtime.id(2);
    check(runtime.pending({false,false,true},1,false,true)==2,"Explicit double click respects Skip instead of playing the clicked row");
    check(runtime.pending({false,false,true},1,false)==-1,"Normal queued navigation no longer respects Skip");
    runtime.move(2,1);check(runtime.id(runtime.pending({false,true,false},1,false,true))==clicked,"Double-click target lost after reorder during Stop");
    runtime.erase(1);check(runtime.pending({false,false},1,false,true)==1,"Removed double-click target has no safe successor");
    std::cout<<"PASS: "<<checks<<" playlist activation/output checks; scopes, metadata, per-item aspect, defaults, snapshots and atomic updates\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
