#include "ModuleLoader.h"
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <vector>

namespace {
constexpr double rate=48000.;
constexpr int probeLength=48000;
double amplitude(const std::vector<float>& audio,double hz) {
 double re=0.,im=0.;
 for(int i=probeLength/2;i<probeLength;++i){
  const double phase=2.*std::numbers::pi*hz*i/rate;
  re+=audio[size_t(i)]*std::cos(phase);im+=audio[size_t(i)]*std::sin(phase);
 }
 return 4.*std::hypot(re,im)/probeLength;
}
}

int main(int argc,char** argv){
 if(argc!=2)return 1;
 ml::ModuleLibrary library;std::string error;
 const auto path=std::filesystem::absolute(argv[1]);
 if(!library.open(path,path.parent_path(),error)){std::cerr<<error<<'\n';return 2;}
 auto* instance=library.create(error);
 if(!instance)return 3;
 const auto& api=*library.api();
 const auto finish=[&](int code){library.destroy(instance);return code;};
 if(std::string(api.get_descriptor()->name)!="Bass Architect"||api.get_latency_samples(instance)!=0)return finish(4);
 const auto render=[&](int block,int id,double value,bool burst=false){
  if(api.prepare(instance,rate,512,2)!=MLP_OK)return std::vector<float>{};
  for(uint32_t p=0;p<api.get_descriptor()->parameter_count;++p){
   const auto& parameter=api.get_descriptor()->parameters[p];
   if(api.set_parameter(instance,parameter.id,parameter.default_value)!=MLP_OK)return std::vector<float>{};
  }
  if(id&&api.set_parameter(instance,uint32_t(id),value)!=MLP_OK)return std::vector<float>{};
  api.reset(instance);
  std::vector<float> left(probeLength),right(probeLength);
  for(int i=0;i<probeLength;++i){
   const double time=double(i)/rate;
   const float gain=burst&&i<probeLength/2?.003f:.3f;
   left[size_t(i)]=right[size_t(i)]=gain*float(std::sin(2.*std::numbers::pi*60.*time)+.15*std::sin(2.*std::numbers::pi*3000.*time));
  }
  for(int i=0;i<probeLength;i+=block){
   float* channels[]{left.data()+i,right.data()+i};
   MlpProcessContext context{sizeof(context),uint32_t(std::min(block,probeLength-i)),2,0,channels};
   if(api.process(instance,&context)!=MLP_OK)return std::vector<float>{};
  }
  return left;
 };
 const auto dry=render(257,0,0.),sub=render(127,1,6.),harmonics=render(64,3,100.);
 if(dry.empty()||sub.empty()||harmonics.empty())return finish(5);
 const double subRatio=amplitude(sub,60.)/amplitude(dry,60.);
 const double highRatio=amplitude(sub,3000.)/amplitude(dry,3000.);
 if(subRatio<1.2||std::abs(highRatio-1.)>.005)return finish(6);
 const auto second=amplitude(harmonics,120.);
 if(second<.002||std::abs(amplitude(harmonics,60.)/amplitude(dry,60.)-1.)>.005)return finish(7);
 if(harmonics!=render(1,3,100.))return finish(8);
 const auto tight=render(257,4,100.);
 const auto dynamics=render(257,5,100.);
 if(tight.empty()||dynamics.empty()||amplitude(tight,60.)>=amplitude(dry,60.)*.85||
    amplitude(dynamics,60.)>=amplitude(dry,60.)*.9)return finish(9);
 const auto warmth=render(257,6,100.);
 if(warmth.empty()||amplitude(warmth,180.)<.0004)return finish(10);
 if(render(257,9,1.)!=dry)return finish(11);
 uint32_t bytes=0,written=0;
 std::array<uint8_t,256> state{};
 if(api.set_parameter(instance,1,6.)!=MLP_OK||api.state_size(instance,&bytes)!=MLP_OK||
    bytes>state.size()||api.save_state(instance,state.data(),uint32_t(state.size()),&written)!=MLP_OK||
    written!=bytes||api.set_parameter(instance,1,0.)!=MLP_OK||api.load_state(instance,state.data(),bytes)!=MLP_OK)return finish(12);
 double restored=0.;
 if(api.get_parameter(instance,1,&restored)!=MLP_OK||restored!=6.)return finish(13);
 const auto softAttack=render(257,2,-100.,true),hardAttack=render(257,2,100.,true);
 double softEnergy=0.,hardEnergy=0.;
 if(softAttack.empty()||hardAttack.empty())return finish(14);
 for(size_t i=probeLength/2;i<probeLength/2+1440;++i){
  softEnergy+=double(softAttack[i])*softAttack[i];
  hardEnergy+=double(hardAttack[i])*hardAttack[i];
 }
 if(!(hardEnergy>1.3*softEnergy))return finish(15);
 for(double sampleRate:{8000.,44100.,96000.,192000.,768000.}){
  if(api.prepare(instance,sampleRate,128,2)!=MLP_OK)return finish(16);
  std::array<float,128> l{},r{};
  l.front()=std::numeric_limits<float>::quiet_NaN();
  r.front()=std::numeric_limits<float>::infinity();
  float* channels[]{l.data(),r.data()};
  MlpProcessContext context{sizeof(context),128,2,0,channels};
  if(api.process(instance,&context)!=MLP_OK)return finish(17);
  for(size_t i=0;i<l.size();++i)
   if(!std::isfinite(l[i])||!std::isfinite(r[i]))return finish(18);
 }
 std::cout<<"60 Hz gain "<<20.*std::log10(subRatio)<<" dB; 3 kHz gain "
          <<20.*std::log10(highRatio)<<" dB; generated 120 Hz "<<second<<" FS\n";
 return finish(0);
}
