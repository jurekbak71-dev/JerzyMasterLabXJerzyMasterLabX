// Offline module probe: input and output are interleaved stereo f32 at 48 kHz.
#include "ModuleLoader.h"
#include <array>
#include <fstream>
#include <iostream>

int main(int argc,char** argv){
 if(argc!=4)return 1;
 const auto module=std::filesystem::absolute(argv[1]);
 ml::ModuleLibrary library;std::string error;
 if(!library.open(module,module.parent_path(),error)){
  std::cerr<<error<<'\n';return 2;
 }
 auto* instance=library.create(error);
 if(!instance)return 3;
 const auto& api=*library.api();
 const auto finish=[&](int result){library.destroy(instance);return result;};
 if(std::string(api.get_descriptor()->name)!="Bass Architect"||api.prepare(instance,48000.,256,2)!=MLP_OK)return finish(4);
 constexpr std::array<double,9> settings{2.,25.,30.,30.,30.,15.,90.,100.,0.};
 for(uint32_t i=0;i<settings.size();++i)
  if(api.set_parameter(instance,i+1,settings[i])!=MLP_OK)return finish(5);
 api.reset(instance);
 std::ifstream input(argv[2],std::ios::binary);
 std::ofstream output(argv[3],std::ios::binary);
 if(!input||!output)return finish(6);
 std::array<float,512> interleaved{};
 std::array<float,256> left{},right{};
 float* channels[]{left.data(),right.data()};
 for(uint64_t total=0;;){
  input.read(reinterpret_cast<char*>(interleaved.data()),std::streamsize(sizeof(interleaved)));
  const auto bytes=input.gcount();
  if(input.bad()||bytes%std::streamsize(2*sizeof(float)))return finish(7);
  if(bytes==0){std::cout<<total<<" processed stereo frames\n";return finish(total>0&&output?0:8);}
  const auto frames=uint32_t(bytes/std::streamsize(2*sizeof(float)));
  for(uint32_t i=0;i<frames;++i){left[i]=interleaved[2*i];right[i]=interleaved[2*i+1];}
  MlpProcessContext block{sizeof(block),frames,2,0,channels};
  if(api.process(instance,&block)!=MLP_OK)return finish(9);
  for(uint32_t i=0;i<frames;++i){interleaved[2*i]=left[i];interleaved[2*i+1]=right[i];}
  output.write(reinterpret_cast<const char*>(interleaved.data()),bytes);
  if(!output)return finish(10);
  total+=frames;
 }
}
