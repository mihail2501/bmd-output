#include "device_details.hpp"
#include <iostream>
#include <stdexcept>
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(){try{
    using J=nlohmann::json;
    J device={{"name","Intensity Shuttle"},{"index",0},{"id","Intensity Shuttle"},
              {"connections",J::array({"hdmi","component","composite","svideo"})}};
    auto text=bmd::device_details_text(device);
    check(text.find("Device: Intensity Shuttle\r\nDevice index: 0\r\nDevice ID: Intensity Shuttle")!=std::string::npos,"Identity not readable");
    check(text.find("Video output connections (4):\r\n  - HDMI\r\n  - Component\r\n  - Composite\r\n  - S-Video\r\n")!=std::string::npos,"Connections not separated or labelled");
    std::string name;for(int i=0;i<100;++i)name+="Очень длинное имя устройства ";
    device["name"]=name;device["index"]=123456;device["id"]=1234567890123LL;
    device["connections"]=J::array({"sdi","opticalsdi"});
    for(int i=0;i<64;++i)device["connections"].push_back("Unknown connection "+std::to_string(i));
    device["driver_info"]={{"duplex",true},{"formats",J::array({"one","two"})}};
    text=bmd::device_details_text(device);
    check(text.find(name)!=std::string::npos&&text.find("1234567890123")!=std::string::npos,"Long Unicode identity truncated");
    check(text.find("connections (66)")!=std::string::npos&&text.find("  - SDI\r\n  - Optical SDI")!=std::string::npos&&text.find("Unknown connection 63")!=std::string::npos,"Variable connection list truncated");
    check(text.find("Driver info:\r\n  Duplex: Yes\r\n  Formats:\r\n    - one\r\n    - two")!=std::string::npos,"Additional driver properties discarded");
    check(bmd::device_details_text(J::object()).find("Device: Not reported")!=std::string::npos,"Missing identity crashes formatter");
    device["connections"]=J::array();check(bmd::device_details_text(device).find("Not reported by the driver")!=std::string::npos,"Empty connection list crashes formatter");
    std::cout<<"PASS: readable Details; long Unicode identities; 66 known/unknown connections; nested driver properties; missing metadata\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
