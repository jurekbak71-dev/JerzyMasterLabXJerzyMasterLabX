#include "ModuleLoader.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <string>

namespace {
constexpr uint32_t frequencyId=1,gainId=2,qId=3,modeId=49;
constexpr uint32_t firstTypeId=50,characterId=66;

bool set(const MlpModuleApi& api,MlpInstance* instance,uint32_t id,double value){
 return api.set_parameter(instance,id,value)==MLP_OK;
}

double ratioAt(const MlpModuleApi& api,MlpInstance* instance,double hz,bool antiPhase,double amplitude=.1){
 constexpr uint32_t blockSize=128;
 std::array<float,blockSize> left{},right{};
 float* audio[]{left.data(),right.data()};
 MlpProcessContext context{sizeof(context),blockSize,2,0,audio};
 double inputEnergy=0,outputEnergy=0;
 for(int block=0;block<120;++block){
  for(uint32_t i=0;i<blockSize;++i){
   const double phase=2*std::numbers::pi*hz*double(block*blockSize+i)/48000.;
   const float sample=float(amplitude*std::sin(phase));left[i]=sample;right[i]=antiPhase?-sample:sample;
  }
  const auto original=left;
  if(api.process(instance,&context)!=MLP_OK)return -1;
  if(block>=60)for(uint32_t i=0;i<blockSize;++i){
   inputEnergy+=double(original[i])*original[i];outputEnergy+=double(left[i])*left[i];
  }
 }
 return inputEnergy>0?std::sqrt(outputEnergy/inputEnergy):-1;
}
}

int main(int argc,char** argv){
 if(argc!=2)return 1;
 std::string error;ml::ModuleLibrary library;
 if(!library.open(std::filesystem::path(argv[1]),std::filesystem::path(argv[1]).parent_path(),error)){
  std::cerr<<"Spectral EQ module load failed: "<<error<<'\n';return 2;
 }
 auto* instance=library.create(error);if(!instance){std::cerr<<error<<'\n';return 3;}
 const auto& api=*library.api();const auto* descriptor=api.get_descriptor();
 if(std::string(descriptor->name)!="Spectral EQ"||descriptor->parameter_count!=66||
    api.prepare(instance,48000,128,2)!=MLP_OK)return 4;
 for(uint32_t band=0;band<16;++band){
  const auto* p=descriptor->parameters+band*3;
  if(p[0].id!=band*3+1||p[1].id!=band*3+2||p[2].id!=band*3+3)return 5;
 }
 if(descriptor->parameters[48].id!=modeId)return 6;
 for(uint32_t band=0;band<16;++band){
  const auto& type=descriptor->parameters[firstTypeId-1+band];
  if(type.id!=firstTypeId+band||!(type.flags&MLP_PARAMETER_ENUM)||
     type.minimum!=0.||type.maximum!=5.)return 23;
 }
 if(descriptor->parameters[modeId-1].maximum!=2.||descriptor->parameters[characterId-1].maximum!=1.)return 24;
 for(uint32_t i=0;i<descriptor->parameter_count;++i)
  if(!set(api,instance,descriptor->parameters[i].id,descriptor->parameters[i].neutral_value))return 7;
 api.reset(instance);
 const double neutral=ratioAt(api,instance,997,false);
 if(!std::isfinite(neutral)||std::abs(neutral-1.)>1e-4){std::cerr<<"Neutral response changed signal: "<<neutral<<'\n';return 8;}
 if(!set(api,instance,frequencyId,1000)||!set(api,instance,gainId,6)||!set(api,instance,qId,1))return 9;
 api.reset(instance);const double boosted=ratioAt(api,instance,1000,false);
 if(!std::isfinite(boosted)||boosted<1.9||boosted>2.1){std::cerr<<"Bell response mismatch: "<<boosted<<'\n';return 10;}
 // Legacy filter choices: Bell, shelves, 12 dB/oct low/high pass, and notch.
 if(!set(api,instance,gainId,0)||!set(api,instance,firstTypeId,4)||!set(api,instance,frequencyId,1000))return 25;
 api.reset(instance);const double lowPassLow=ratioAt(api,instance,100,false),lowPassHigh=ratioAt(api,instance,10000,false);
 if(lowPassLow<.85||lowPassHigh>.2){std::cerr<<"Low-pass response mismatch: "<<lowPassLow<<", "<<lowPassHigh<<'\n';return 26;}
 if(!set(api,instance,firstTypeId,1)||!set(api,instance,gainId,6))return 34;
 api.reset(instance);const double lowShelfLow=ratioAt(api,instance,100,false),lowShelfHigh=ratioAt(api,instance,10000,false);
 if(lowShelfLow<1.6||lowShelfHigh<.85||lowShelfHigh>1.15){std::cerr<<"Low-shelf response mismatch: "<<lowShelfLow<<", "<<lowShelfHigh<<'\n';return 35;}
 if(!set(api,instance,firstTypeId,2))return 36;
 api.reset(instance);const double highShelfLow=ratioAt(api,instance,100,false),highShelfHigh=ratioAt(api,instance,10000,false);
 if(highShelfLow<.85||highShelfLow>1.15||highShelfHigh<1.6){std::cerr<<"High-shelf response mismatch: "<<highShelfLow<<", "<<highShelfHigh<<'\n';return 37;}
 if(!set(api,instance,gainId,0))return 38;
 if(!set(api,instance,firstTypeId,3))return 27;
 api.reset(instance);const double highPassLow=ratioAt(api,instance,100,false),highPassHigh=ratioAt(api,instance,10000,false);
 if(highPassLow>.2||highPassHigh<.85){std::cerr<<"High-pass response mismatch: "<<highPassLow<<", "<<highPassHigh<<'\n';return 28;}
 if(!set(api,instance,firstTypeId,5))return 29;
 api.reset(instance);const double notchCenter=ratioAt(api,instance,1000,false),notchAway=ratioAt(api,instance,3000,false);
 if(notchCenter>.03||notchAway<.85){std::cerr<<"Notch response mismatch: "<<notchCenter<<", "<<notchAway<<'\n';return 30;}
 if(!set(api,instance,firstTypeId,0)||!set(api,instance,gainId,9)||!set(api,instance,characterId,1))return 31;
 api.reset(instance);const double analogBell=ratioAt(api,instance,1250,false);
 if(!set(api,instance,characterId,0))return 32;
 api.reset(instance);const double digitalBell=ratioAt(api,instance,1250,false);
 if(!(analogBell<digitalBell*.9)){std::cerr<<"Analog proportional-Q mode did not narrow the bell shoulder: "<<analogBell<<" vs "<<digitalBell<<'\n';return 33;}
 if(!set(api,instance,gainId,6)||!set(api,instance,modeId,1))return 11;
 api.reset(instance);const double midGain=ratioAt(api,instance,1000,false);
 if(std::abs(midGain-boosted)>.01){std::cerr<<"Mid mode failed on mono material: "<<midGain<<'\n';return 12;}
 if(!set(api,instance,modeId,2))return 13;
 api.reset(instance);const double sideGain=ratioAt(api,instance,1000,true);
 if(!std::isfinite(sideGain)||sideGain<1.9||sideGain>2.1){std::cerr<<"Side mode did not process anti-phase material: "<<sideGain<<'\n';return 14;}
 if(!set(api,instance,modeId,0))return 15;
 api.reset(instance);const double quietGain=ratioAt(api,instance,1000,false,.01);
 api.reset(instance);const double loudGain=ratioAt(api,instance,1000,false,.5);
 if(!std::isfinite(quietGain)||!std::isfinite(loudGain)||std::abs(quietGain-loudGain)>.02){std::cerr<<"Static Spectral EQ changed gain with signal level: quiet="<<quietGain<<" loud="<<loudGain<<'\n';return 16;}
 uint32_t bytes=0,written=0;if(api.state_size(instance,&bytes)!=MLP_OK)return 17;
 std::array<uint8_t,512> state{};if(bytes>state.size()||api.save_state(instance,state.data(),uint32_t(state.size()),&written)!=MLP_OK||written!=bytes)return 18;
 if(api.load_state(instance,state.data(),4+49*4)!=MLP_OK){std::cerr<<"Legacy 49-parameter EQ state was rejected\n";return 39;}
 double legacyType=-1;if(api.get_parameter(instance,firstTypeId,&legacyType)!=MLP_OK||legacyType!=0.)return 40;
 if(api.load_state(instance,state.data(),written)!=MLP_OK)return 41;
 if(!set(api,instance,gainId,-12)||api.load_state(instance,state.data(),written)!=MLP_OK)return 19;
 double restored=0;if(api.get_parameter(instance,gainId,&restored)!=MLP_OK||std::abs(restored-6)>1e-6)return 20;
 if(api.load_state(instance,state.data(),written-1)==MLP_OK)return 21;
 library.destroy(instance);if(!library.close())return 22;
 std::cout<<"PASS static 16-band Spectral EQ, six filter types, Analog/Digital character, Mid/Side modes, level independence and state validation\n";
 return 0;
}
