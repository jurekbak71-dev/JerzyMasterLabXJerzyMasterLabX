#include "ModuleLoader.h"

#include <array>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>
#include <vector>

namespace {
constexpr int rate=48000, frames=32768, delay=32;
using Audio=std::vector<float>;
using Settings=std::vector<std::pair<uint32_t,double>>;
Audio tone(double frequency,double amplitude) {
 Audio audio(frames);
 for(int i=0;i<frames;++i) audio[size_t(i)]=float(amplitude*std::sin(2.*std::numbers::pi*frequency*double(i)/rate));
 return audio;
}
double amplitudeAt(const Audio& audio,double frequency) {
 constexpr int window=24000;
 double re=0.,im=0.;
 for(int i=0;i<window;++i){
  const double angle=2.*std::numbers::pi*frequency*i/rate;
  const double x=audio[audio.size()-window+size_t(i)];
  re+=x*std::cos(angle);im+=x*std::sin(angle);
 }
 return std::hypot(re,im)*2./window;
}
double rmsDb(const Audio& audio,size_t start) {
 double power=0.;
 for(size_t i=start;i<audio.size();++i) power+=double(audio[i])*audio[i];
 return 10.*std::log10(power/double(audio.size()-start));
}
double relativeDb(const Audio& audio,double fundamental,double component) {
 return 20.*std::log10(amplitudeAt(audio,component)/amplitudeAt(audio,fundamental));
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
 const auto finish=[&](int result){library.destroy(instance);return result;};
 const auto& descriptor=*api.get_descriptor();
 if(std::string_view(descriptor.name)!="Sound Exciter"||descriptor.parameter_count!=12||
    api.get_latency_samples(instance)!=delay)return finish(4);
 const auto render=[&](const Audio& source,const Settings& settings,int block){
  if(api.prepare(instance,rate,512,2)!=MLP_OK)return Audio{};
  for(uint32_t i=0;i<descriptor.parameter_count;++i){
   const auto& p=descriptor.parameters[i];
   if(api.set_parameter(instance,p.id,p.default_value)!=MLP_OK)return Audio{};
  }
  for(const auto& [id,value]:settings)
   if(api.set_parameter(instance,id,value)!=MLP_OK)return Audio{};
  api.reset(instance);
  Audio left=source,right=source;
  for(size_t i=0;i<left.size();i+=size_t(block)){
   float* channels[]{left.data()+i,right.data()+i};
   MlpProcessContext context{sizeof(context),uint32_t(std::min<size_t>(size_t(block),left.size()-i)),2,0,channels};
   if(api.process(instance,&context)!=MLP_OK)return Audio{};
  }
  if(left!=right)return Audio{};
  for(auto sample:left)if(!std::isfinite(sample))return Audio{};
  return left;
 };
 const auto source=tone(1000.,.25);
 Audio delayed(frames);
 std::copy_n(source.begin(),frames-delay,delayed.begin()+delay);
 const auto initial=render(source,{},256);
 const auto driven=render(source,{{5,24.}},256);
 if(initial.empty()||driven.empty()||initial==delayed||driven==initial||
    relativeDb(initial,1000.,2000.)< -41.||
    amplitudeAt(driven,2000.)<1.10*amplitudeAt(initial,2000.)){
  std::cerr<<"Factory Sound Exciter must add harmonics and respond to Drive without band setup\n";return finish(16);
 }
 std::cout<<"Factory Tape H2 "<<relativeDb(initial,1000.,2000.)
          <<" dBc, Drive 24 dB H2 "<<relativeDb(driven,1000.,2000.)<<" dBc\n";
 const Settings neutral{{1,0.},{2,0.},{3,0.},{4,0.}};
 const Settings tape{{1,0.},{2,100.},{3,0.},{4,0.},{5,18.},{6,19000.},{7,36.},{11,0.}};
 auto bypass=tape;bypass.emplace_back(12,1.);
 auto dry=tape;dry.emplace_back(8,0.);
 if(render(source,neutral,256)!=delayed||render(source,bypass,256)!=delayed||render(source,dry,256)!=delayed){
  std::cerr<<"Neutral, bypass or zero mix failed latency-aligned null\n";return finish(5);
 }
 const auto wet=render(source,tape,256);
 if(wet.empty()||wet!=render(source,tape,127)||wet!=render(source,tape,1))return finish(6);
 const double h2=relativeDb(wet,1000.,2000.),h3=relativeDb(wet,1000.,3000.);
 std::cout<<"1 kHz Tape H2 "<<h2<<" dBc; H3 "<<h3<<" dBc\n";
 if(h2< -45.||h3< -42.||h2> -12.||h3> -10.)return finish(7);
 const auto aliases=render(tone(11000.,.45),{{1,0.},{2,0.},{3,100.},{4,0.},{5,18.},{6,19000.},{7,36.},{11,0.}},256);
 if(aliases.empty())return finish(8);
 const double fold=relativeDb(aliases,11000.,15000.);
 std::cout<<"11 kHz folded H3 "<<fold<<" dBc\n";
 if(fold> -53.)return finish(9);
 std::vector<Audio> voices{wet};
 for(uint32_t voice=1;voice<5;++voice){
  auto setting=tape;setting.emplace_back(10,double(voice));
  auto rendered=render(source,setting,256);
  if(rendered.empty()||std::find(voices.begin(),voices.end(),rendered)!=voices.end())return finish(10);
  voices.push_back(std::move(rendered));
 }
 auto compensated=tape;compensated.emplace_back(11,1.);
 const auto matched=render(source,compensated,256);
 if(matched.empty()||std::abs(rmsDb(matched,24000)-rmsDb(delayed,24000))>.35)return finish(11);
 const Audio silence(frames);
 if(render(silence,tape,256)!=silence)return finish(12);
 uint32_t bytes=0,written=0;
 if(api.state_size(instance,&bytes)!=MLP_OK||!bytes)return finish(13);
 std::vector<uint8_t> state(bytes);
 if(api.save_state(instance,state.data(),bytes,&written)!=MLP_OK||written!=bytes||
    api.set_parameter(instance,2,0.)!=MLP_OK||api.load_state(instance,state.data(),bytes)!=MLP_OK)return finish(14);
 double restored=0.;
 if(api.get_parameter(instance,2,&restored)!=MLP_OK||restored!=100.)return finish(15);
 return finish(0);
}
