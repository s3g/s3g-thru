#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <iostream>
#include <fstream>
int main(int argc,char** argv){
 char folder[]="/tmp/thru-ui-jobs.XXXXXX";assert(mkdtemp(folder));
 auto t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();
 const auto request=[&](const char* group){
  std::array<char,8200> b{};b.fill('!');const std::string key="ui_poll_"+std::string(group);
  const int n=getParamValue(t.get(),key.c_str(),b.data(),8192);assert(n>0&&n<8192&&b[8192]=='!');
  auto doc=s3g_thru_json::parse(std::string(b.data(),n));assert(doc.at("v").number()==1);
  for(const auto& item:doc.at("values").objectValue()){
   assert(item.second.isString());std::array<char,8192> raw{};
   const int length=getParamValue(t.get(),item.first.c_str(),raw.data(),raw.size());
   assert(length>=0&&length<int(raw.size()));assert(item.second.string()==std::string(raw.data(),length));
  }
  std::array<char,40> shortBuffer{};shortBuffer.fill('!');
  assert(getParamValue(t.get(),key.c_str(),shortBuffer.data(),16)<0);
  assert(shortBuffer[0]==0&&shortBuffer[16]=='!');return doc;
 };
 auto fixture=s3g_thru_json::Value::object();
 for(int mode=0;mode<8;++mode){
  t->setPerformanceMode(mode);
  for(const char* group:{"fast","status","sources","bank","path","projects","slice","custom"}){
   const auto beat=t->sequenceBeat;const auto offsets=t->sequenceBeatOffsets;const auto dirty=t->persistentStateDirty;
   const auto doc=request(group);assert(t->sequenceBeat==beat&&t->sequenceBeatOffsets==offsets&&t->persistentStateDirty==dirty);
   if(mode==4)fixture[group]=doc;
  }
 }
 assert(t->materialMode);
 setParam(t.get(),"record_lane","2");
 fixture["materialEditor"]=s3g_thru_json::Value::array();
 for(int chunk=0,count=1;chunk<count;++chunk){
  const std::string key="ui_editor_chunk:"+std::to_string(chunk);
  std::array<char,8192> buffer{};
  const int n=getParamValue(t.get(),key.c_str(),buffer.data(),buffer.size());
  assert(n>0&&n<int(buffer.size()));
  const auto doc=s3g_thru_json::parse(std::string(buffer.data(),n));
  count=int(doc.at("chunks").number());
  assert(count>0&&count<=16);
  assert(!doc.at("values").find("material_order")&&!doc.at("values").find("material_fill"));
  fixture["materialEditor"].push(doc);
 }
 assert(request("fast").at("values").at("material_folder_result").string()=="0,-1,0,0,");
 // A full user CC profile still fits the host's 8192-byte reply.
 t->selectCustomProfile(1);const auto* param=midiParameterForKey("locus");assert(param);
 for(int i=0;i<128;++i){auto& binding=t->currentCustomProfile()->bindings[i];binding.enabled=1;binding.channel=i/8+1;binding.cc=i;binding.target=param->id;}
 fixture["customFull"]=request("custom");assert(!fixture.at("customFull").at("values").at("midi_custom_entries").string().empty());
 assert(s3g_thru_json::parse(fixture.at("customFull").at("values").at("midi_custom_entries").string()).arrayValue().size()==128);
 if(argc>1)std::ofstream(argv[1])<<s3g_thru_json::stringify(fixture);
 t.reset();std::filesystem::remove_all(folder);
 std::cout<<"UI poll jobs: 8 modes, BANK scalar/detail, path, project, slice, 128 MIDI bindings, exact scalar parity, no clock/save writes and guarded packet bounds PASS\n";
}
