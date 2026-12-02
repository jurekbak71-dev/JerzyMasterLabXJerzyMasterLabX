#include "ModuleLoader.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <numbers>
#include <string_view>
#include <vector>

namespace {
using Audio=std::vector<float>;
using Settings=std::vector<std::pair<uint32_t,double>>;
constexpr double ceiling=-1.;
constexpr double pi=std::numbers::pi;
constexpr int radius=36, phases=8;

float measuredPeak(const Audio& audio) {
 float peak=0.f;
 for(const auto x:audio)peak=std::max(peak,std::abs(x));
 for(int phase=1;phase<phases;++phase){
  std::array<double,2*radius+1> kernel{};
  double norm=0.;
  for(int tap=-radius;tap<=radius;++tap){
   const double offset=tap-double(phase)/phases;
   const double window=.5+.5*std::cos(pi*offset/(radius+1));
   const double value=std::sin(pi*offset)/(pi*offset)*window;
   kernel[size_t(tap+radius)]=value;norm+=value;
  }
  for(size_t i=radius;i+radius<audio.size();++i){
   double sample=0.;
   for(size_t k=0;k<kernel.size();++k)sample+=audio[i-radius+k]*kernel[k];
   peak=std::max(peak,float(std::abs(sample/norm)));
  }
 }
 return peak;
}
double rmsDb(const Audio& audio,size_t begin,size_t end) {
 double power=0.;
 for(size_t i=begin;i<end;++i)power+=double(audio[i])*audio[i];
 return 10.*std::log10(power/double(end-begin));
}
Audio probe(uint32_t rate,int type,int phase) {
 Audio input(7200);
 uint32_t rng=0x44dda12bu;
 for(size_t i=128;i+1600<input.size();++i){
  const auto n=double(i-128);
  const auto a=2.*pi*n;
  const auto p=phase*.393;
  switch(type){
   case 0:input[i]=float(.92*std::sin(a*.46+p));break;
   case 1:input[i]=float(.84*std::sin(a*.48+p)+.35*std::sin(a*.39-p));break;
   case 2:input[i]=(uint32_t(i)/19)%2?-.96f:.96f;break;
   case 3:input[i]=(uint32_t(i)+uint32_t(phase))%151==0?.97f:0.f;break;
   case 4:
    rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;
    input[i]=float(double(rng)/2147483648.-1.)*(uint32_t(i)%700<170?.97f:.12f);break;
   case 5:input[i]=(i&1u)?.94f:-.94f;break;
   case 6:input[i]=float(.71*std::sin(a*2000./rate)+.46*std::cos(a*.368+p));break;
   default:input[i]=float(.80*std::sin(a*.251+p))*((i%603)<103?1.f:.05f);break;
  }
 }
 return input;
}
}

int main(int argc,char** argv){
 if(argc!=2)return 1;
 ml::ModuleLibrary lib;std::string error;
 const auto path=std::filesystem::absolute(argv[1]);
 if(!lib.open(path,path.parent_path(),error)){std::cerr<<error<<'\n';return 2;}
 auto* instance=lib.create(error);
 if(!instance)return 3;
 const auto& api=*lib.api();
 const auto finish=[&](int result){lib.destroy(instance);return result;};
 const auto& desc=*api.get_descriptor();
 if(std::string_view(desc.name)!="Final Maximizer"||!lib.dynamics())return finish(4);
 uint32_t latency=0;
 const auto render=[&](const Audio& input,uint32_t rate,const Settings& settings,uint32_t block){
  if(api.prepare(instance,rate,512,2)!=MLP_OK)return Audio{};
  latency=api.get_latency_samples(instance);
  if(latency<100||latency>2600)return Audio{};
  for(uint32_t i=0;i<desc.parameter_count;++i){
   const auto& p=desc.parameters[i];
   if(api.set_parameter(instance,p.id,p.default_value)!=MLP_OK)return Audio{};
  }
  for(const auto& [id,value]:settings)if(api.set_parameter(instance,id,value)!=MLP_OK)return Audio{};
  api.reset(instance);
  Audio left=input,right=input;
  for(size_t i=0;i<left.size();i+=block){
   float* channels[]{left.data()+i,right.data()+i};
   MlpProcessContext context{sizeof(context),uint32_t(std::min<size_t>(block,left.size()-i)),2,0,channels};
   if(api.process(instance,&context)!=MLP_OK)return Audio{};
  }
  if(left!=right||std::any_of(left.begin(),left.end(),[](float x){return !std::isfinite(x);}))return Audio{};
  return left;
 };
 Audio quiet(16000);
 for(size_t i=0;i<quiet.size();++i)quiet[i]=float(.08*std::sin(2.*pi*1000.*double(i)/48000.));
 const auto neutral=render(quiet,48000,{},256);
 if(neutral.empty())return finish(5);
 Audio dry(quiet.size());
 std::copy_n(quiet.begin(),quiet.size()-latency,dry.begin()+latency);
 const auto bypass=render(quiet,48000,{{1,18.},{3,100.},{4,100.},{10,1.}},256);
 if(neutral!=dry||bypass!=dry){std::cerr<<"latency-aligned bypass or neutral mismatch\n";return finish(6);}
 const auto loud=render(quiet,48000,{{1,12.}},256);
 const auto dense=render(quiet,48000,{{3,100.}},256);
 if(loud.empty()||dense.empty()||rmsDb(loud,8000,16000)-rmsDb(dry,8000,16000)<11.95||
    rmsDb(dense,8000,16000)-rmsDb(dry,8000,16000)<1.)return finish(7);
 std::cout<<"Input Gain 12 dB produced "<<rmsDb(loud,8000,16000)-rmsDb(dry,8000,16000)
          <<" dB RMS; Density produced "<<rmsDb(dense,8000,16000)-rmsDb(dry,8000,16000)<<" dB RMS\n";
 const auto lifted=render(quiet,48000,{{11,12.}},256);
 if(lifted.empty()||rmsDb(lifted,8000,16000)-rmsDb(dry,8000,16000)<3.){
  std::cerr<<"Upward Compress did not lift quiet audio with Density at 0%\n";return finish(12);
 }
 auto burst=quiet;
 for(size_t i=3500;i<burst.size();++i)burst[i]*=2.f;
 const auto originalBurst=render(burst,48000,{},256);
 const auto emphasized=render(burst,48000,{{12,100.}},256);
 if(originalBurst.empty()||emphasized.empty()||
    rmsDb(emphasized,3500+latency,3740+latency)-rmsDb(originalBurst,3500+latency,3740+latency)<2.||
    std::abs(rmsDb(emphasized,13000,16000)-rmsDb(originalBurst,13000,16000))>.3){
  std::cerr<<"Transient Emphasis did not lift attack independently of steady audio\n";return finish(13);
 }
 std::cout<<"Upward "<<rmsDb(lifted,8000,16000)-rmsDb(dry,8000,16000)
          <<" dB RMS; emphasis "<<rmsDb(emphasized,3500+latency,3740+latency)-rmsDb(originalBurst,3500+latency,3740+latency)<<" dB at onset\n";
 double worst=-100.;
 for(const unsigned rate:{44100u,48000u,96000u,192000u})for(int signal=0;signal<8;++signal)
 for(int mode=0;mode<4;++mode)for(uint32_t quality=1;quality<=3;++quality){
  const auto input=probe(rate,signal,mode);
  const Settings controls{{1,mode==0?6.:18.},{2,ceiling},{3,mode>=2?100.:0.},{4,mode>=2?100.:0.},
                          {5,mode==0?.1:3.},{6,mode==1?15.:120.},{8,mode==1?0.:100.},
                          {11,mode==1||mode==3?12.:0.},{12,mode==1||mode==3?100.:0.},
                          {13,mode==0?.5:mode==1?10.:6.},{14,double(quality)},{15,double(mode%3)}};
  const auto result=render(input,rate,controls,127);
  if(result.empty())return finish(8);
  const double peak=20.*std::log10(measuredPeak(result));
  if(peak>worst){worst=peak;std::cout<<"Worst "<<peak<<" dBTP at "<<rate<<" Hz, signal "<<signal<<", setting "<<mode<<", detector "<<(1u<<quality)<<"x\n";}
 }
 if(worst>ceiling+.05){std::cerr<<"Reconstructed output ceiling exceeded by "<<worst-ceiling<<" dB\n";return finish(9);}
 const auto test=probe(48000,1,1);
 const Settings all{{1,12.},{2,-2.},{3,60.},{4,30.}};
 if(render(test,48000,all,256)!=render(test,48000,all,1))return finish(10);
 if(render(Audio(7200),48000,all,256)!=Audio(7200))return finish(11);
 uint32_t bytes=0,written=0;
 if(desc.parameter_count!=18||api.state_size(instance,&bytes)!=MLP_OK||bytes!=76)return finish(14);
 std::vector<uint8_t> state(bytes);
 if(api.set_parameter(instance,5,1.7)!=MLP_OK||api.set_parameter(instance,11,7.)!=MLP_OK||
    api.set_parameter(instance,12,70.)!=MLP_OK||api.save_state(instance,state.data(),bytes,&written)!=MLP_OK||
    written!=bytes||api.set_parameter(instance,5,2.)!=MLP_OK||api.load_state(instance,state.data(),44)!=MLP_OK)return finish(15);
 double value=0.;
 if(api.get_parameter(instance,5,&value)!=MLP_OK||std::abs(value-1.7)>1.e-5||
    api.get_parameter(instance,11,&value)!=MLP_OK||value!=0.||
    api.get_parameter(instance,12,&value)!=MLP_OK||value!=0.)return finish(16);
 if(api.load_state(instance,state.data(),52)!=MLP_OK||api.get_parameter(instance,11,&value)!=MLP_OK||
    value!=7.||api.get_parameter(instance,13,&value)!=MLP_OK||value!=6.||
    api.get_parameter(instance,17,&value)!=MLP_OK||value!=-14.)return finish(17);
 auto impulse=quiet;
 impulse[3500]=.97f;impulse[12000]=-.94f;
 const auto shortAttack=render(impulse,48000,{{1,16.},{5,3.},{13,.5}},256);
 if(shortAttack.empty()||latency!=570)return finish(18);
 const auto longAttack=render(impulse,48000,{{1,16.},{5,3.},{13,10.}},256);
 if(longAttack.empty()||longAttack==shortAttack||latency!=570)return finish(19);
 const auto punch=render(impulse,48000,{{1,16.},{5,3.},{13,10.},{15,1.}},256);
 const auto aggressive=render(impulse,48000,{{1,16.},{5,3.},{13,10.},{15,2.}},256);
 if(punch.empty()||aggressive.empty()||longAttack==punch||punch==aggressive||longAttack==aggressive)return finish(20);
 const auto nearNyquist=probe(48000,5,0);
 const auto samplePeak=render(nearNyquist,48000,{{1,12.},{14,0.}},256);
 if(samplePeak.empty()||lib.dynamics()(instance,3)!=1||
    std::any_of(samplePeak.begin(),samplePeak.end(),[](float x){return std::abs(x)>.892f;}))return finish(21);
 const auto reconstructed=render(nearNyquist,48000,{{1,12.},{14,3.}},256);
 if(reconstructed.empty()||reconstructed==samplePeak||lib.dynamics()(instance,3)!=8)return finish(22);
 Audio programme(48000*15);
 for(size_t i=0;i<programme.size();++i)programme[i]=float(.13*std::sin(2.*pi*1000.*double(i)/48000.));
 const auto reference=render(programme,48000,{},256);
 const float beforeLUFS=std::bit_cast<float>(uint32_t(lib.dynamics()(instance,2)>>32));
 const auto targeted=render(programme,48000,{{17,-14.},{18,1.}},256);
 const float afterLUFS=std::bit_cast<float>(uint32_t(lib.dynamics()(instance,2)>>32));
 std::cout<<"Fixed PDC at two lookaheads 570; LUFS-S "<<beforeLUFS<<" -> "<<afterLUFS<<'\n';
 if(reference.empty()||targeted.empty()||std::abs(afterLUFS+14.f)>.7f||afterLUFS<beforeLUFS+2.f||
    rmsDb(targeted,640000,720000)<rmsDb(reference,640000,720000)+2.)return finish(23);
 return finish(0);
}
