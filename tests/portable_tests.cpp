#include "portable.hpp"
#include "logo_paths.hpp"
#include "audio_paths.hpp"
#include "profile_settings.hpp"
#ifdef _WIN32
#include "profiles_win.hpp"
#endif
#include <iostream>
using J=bmd::Json;
int main(){namespace fs=std::filesystem;auto dir=fs::current_path()/"portable-test-data";try{
 fs::create_directories(dir);auto p=dir/"settings.json";
 J doc={{"format","bmd-settings"},{"version",1},{"ffmpeg_folder",u8"библиотеки/库"},{"nested",J{{"skip",true}}}};
 bmd::write_json(p,doc);if(bmd::read_json(p)!=doc)throw std::runtime_error("Unicode settings roundtrip failed");
 auto doc2=doc;doc2["debug"]=true;bmd::write_json(p,doc2);if(bmd::read_json(p)!=doc2||fs::exists(p.string()+".tmp"))throw std::runtime_error("Atomic replacement failed");
 {std::ofstream f(p);f<<"{broken";}bool caught=false;try{bmd::read_json(p);}catch(...){caught=true;}if(!caught)throw std::runtime_error("Corrupt settings accepted");
 J list={{"format","bmd-playlist"},{"version",1},{"items",J::array({J{{"file",u8"电影.mkv"},{"controls",J::object()},{"skip",true}}})}};bmd::validate_playlist(list);list["items"][0]["skip"]="yes";caught=false;try{bmd::validate_playlist(list);}catch(...){caught=true;}if(!caught)throw std::runtime_error("Malformed playlist accepted");
 const auto logo_key=std::to_string(IDC_ITEM_LOGO_FILE);auto root=fs::absolute(dir)/"program",playlist=fs::absolute(dir)/"lists";
 J item={{"file","video.mkv"},{"controls",{{logo_key,u8"icons/标志.png"},{std::to_string(IDC_ITEM_LOGO),true}}}};
 auto resolved=bmd::resolve_logo_path(item,root);
 if(fs::u8path(resolved["controls"][logo_key].get<std::string>())!=(root/fs::u8path(u8"icons/标志.png")).lexically_normal())throw std::runtime_error("Relative logo does not resolve against EXE folder");
 auto exported=bmd::rebase_logo_path(item,root,playlist),imported=bmd::resolve_logo_path(exported,playlist);
 if(imported!=resolved||item["controls"][logo_key]!=u8"icons/标志.png")throw std::runtime_error("Playlist logo rebasing changes its asset or mutates live settings");
 if(bmd::portable_logo_path(root/fs::u8path(u8"icons/标志.png"),root)!=u8"icons/标志.png")throw std::runtime_error("Logo inside program folder is not portable");
 if(fs::u8path(bmd::portable_logo_path(playlist/"outside.png",root)).is_relative())throw std::runtime_error("External logo path incorrectly anchored to EXE");
 doc2["items"]=J::array({item});bmd::write_json(p,doc2);if(bmd::read_json(p)["items"][0]!=item)throw std::runtime_error("Logo settings roundtrip failed");
 item["controls"][std::to_string(IDC_ITEM_AUDIO_EXTERNAL)]=true;item["controls"][std::to_string(IDC_ITEM_AUDIO_FILE)]=u8"audio/声音.wav";
 item["audio_index"]=2;item["audio_internal_index"]=-1;item["audio_external_index"]=2;
 auto all_resolved=bmd::resolve_item_paths(item,root),all_exported=bmd::rebase_item_paths(item,root,playlist);
 if(bmd::resolve_item_paths(all_exported,playlist)!=all_resolved||item["controls"][std::to_string(IDC_ITEM_AUDIO_FILE)]!=u8"audio/声音.wav")throw std::runtime_error("External audio export/import rebases wrong file or mutates settings");
 doc2["items"]=J::array({item});bmd::write_json(p,doc2);if(bmd::read_json(p)["items"][0]!=item)throw std::runtime_error("External audio/track settings roundtrip failed");
 for(const auto* name:{L"",L"..",L"../DeckLink",L"test\\card",L"COM1.backup",L"lpt\u00b9",L"AUX .name",L"trailing."})
  if(bmd::valid_profile_filename(name))throw std::runtime_error("Accepted an invalid profile filename");
 for(const auto* name:{L"Intensity Pro",L"DeckLink 1.2",L"\u0428\u0430\u0442\u0442\u043b",L"\u91c7\u96c6\u5361"})
  if(!bmd::valid_profile_filename(name))throw std::runtime_error("Rejected a valid profile filename");
 auto fresh=bmd::fresh_profile_settings(doc2);
 bmd::validate_profile_settings(fresh);
 if(!fresh["items"].empty()||!fresh["choose_device"].get<bool>()||fresh.contains("device_id")||
    fresh["ffmpeg_folder"]!=doc2["ffmpeg_folder"]||fresh.contains("debug"))
  throw std::runtime_error("A new profile does not start with a blank playlist and the Default FFmpeg folder");
 bmd::validate_profile_settings(doc2);
 auto invalid=fresh;invalid["repeat"]="invalid";
 caught=false;try{bmd::validate_profile_settings(invalid);}catch(...){caught=true;}
 if(!caught)throw std::runtime_error("Invalid profile was accepted");
#ifdef _WIN32
 {
  bmd::win::Profiles profiles(dir);
  if(profiles.settings(L"default")!=p||fs::exists(profiles.directory()))
   throw std::runtime_error("Default profile path changed");
  auto primary=profiles.try_lock(L"Default");
  if(!primary||profiles.try_lock(L"DEFAULT")||!profiles.in_use(L"Default"))
   throw std::runtime_error("Default permits more than one owner");
  auto secondary=profiles.create(L"Intensity Pro",fresh);
  if(!profiles.in_use(L"intensity pro")||profiles.resolve(L"INTENSITY PRO")!=L"Intensity Pro"||
     bmd::win::read_profile_settings(secondary.settings)!=fresh||bmd::win::read_profile_settings(p)!=doc2)
   throw std::runtime_error("Named profile is not isolated from Default");
  caught=false;try{profiles.create(L"intensity pro",doc2);}catch(...){caught=true;}
  if(!caught)throw std::runtime_error("Existing profile may be overwritten");
  caught=false;try{profiles.remove(L"intensity pro");}catch(...){caught=true;}
  if(!caught||bmd::win::read_profile_settings(secondary.settings)!=fresh)
   throw std::runtime_error("Remove allows deletion of a locked profile");
  primary.reset();
  if(profiles.in_use(L"Default")||!profiles.try_lock(L"Default"))
   throw std::runtime_error("A remaining lock file prevented reopening Default");
  caught=false;try{profiles.remove(L"default");}catch(...){caught=true;}
  if(!caught||bmd::win::read_profile_settings(p)!=doc2)
   throw std::runtime_error("Remove allows deletion of Default");
  const auto spare=profiles.create(L"Spare",doc2).settings;
  profiles.remove(L"spare");
  if(fs::exists(spare)||profiles.names()!=std::vector<std::wstring>{L"Intensity Pro"})
   throw std::runtime_error("Remove didn't delete the named profile or touched another profile");
  auto restored=profiles.create(L"Spare",fresh);
  if(bmd::win::read_profile_settings(restored.settings)!=fresh)
   throw std::runtime_error("Cannot recreate a profile after Remove");
  if(!profiles.is_storage_file(p)||!profiles.is_storage_file(secondary.settings)||
     profiles.is_storage_file(profiles.directory()/L"show.bmdplaylist"))
   throw std::runtime_error("Playlist export does not protect profile files");
 }
#endif
 fs::remove_all(dir);std::cout<<"PASS: portable settings, atomic replacement, corruption, playlist validation, logo assets and Unicode/rebasing\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
