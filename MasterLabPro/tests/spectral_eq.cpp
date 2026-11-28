#include "ModuleLoader.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <string>

namespace {
constexpr uint32_t frequencyId=1,gainId=2,qId=3,modeId=49,dynamicAmountId=50,thresholdId=51;

bool set(const MlpModuleApi& api,MlpInstance* instance,uint32_t id,double value){
 return api.set_parameter(instance,id,value)==MLP_OK;
}

double ratioAt(const MlpModuleApi& api,MlpInstance* instance,double hz,bool antiPhase){
 constexpr uint32_t blockSize=128;
 std::array<float,blockSize> left{},right{};
 float* audio[]{left.data(),right.data()};
 MlpProcessContext context{sizeof(context),blockSize,2,0,audio};
 double inputEnergy=0,outputEnergy=0;
 for(int block=0;block<120;++block){
  for(uint32_t i=0;i<blockSize;++i){
   const double phase=2*std::numbers::pi*hz*double(block*blockSize+i)/48000.;
   const float sample=float(.1*std::sin(phase));left[i]=sample;right[i]=antiPhase?-sample:sample;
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
 if(std::string(descriptor->name)!="Spectral EQ"||descriptor->parameter_count!=53||
    api.prepare(instance,48000,128,2)!=MLP_OK)return 4;
 for(uint32_t band=0;band<16;++band){
  const auto* p=descriptor->parameters+band*3;
  if(p[0].id!=band*3+1||p[1].id!=band*3+2||p[2].id!=band*3+3)return 5;
 }
 if(descriptor->parameters[48].id!=modeId)return 6;
 for(uint32_t i=0;i<descriptor->parameter_count;++i)
  if(!set(api,instance,descriptor->parameters[i].id,descriptor->parameters[i].neutral_value))return 7;
 api.reset(instance);
 const double neutral=ratioAt(api,instance,997,false);
 if(!std::isfinite(neutral)||std::abs(neutral-1.)>1e-4){std::cerr<<"Neutral response changed signal: "<<neutral<<'\n';return 8;}
 if(!set(api,instance,frequencyId,1000)||!set(api,instance,gainId,6)||!set(api,instance,qId,1))return 9;
 api.reset(instance);const double boosted=ratioAt(api,instance,1000,false);
 if(!std::isfinite(boosted)||boosted<1.9||boosted>2.1){std::cerr<<"Bell response mismatch: "<<boosted<<'\n';return 10;}
 if(!set(api,instance,modeId,1))return 11;
 api.reset(instance);const double midGain=ratioAt(api,instance,1000,false);
 if(std::abs(midGain-boosted)>.01){std::cerr<<"Mid mode failed on mono material: "<<midGain<<'\n';return 12;}
 if(!set(api,instance,modeId,2))return 13;
 api.reset(instance);const double sideGain=ratioAt(api,instance,1000,true);
 if(!std::isfinite(sideGain)||sideGain<1.9||sideGain>2.1){std::cerr<<"Side mode did not process anti-phase material: "<<sideGain<<'\n';return 14;}
 if(!set(api,instance,modeId,0)||!set(api,instance,dynamicAmountId,100)||!set(api,instance,thresholdId,-30))return 15;
 api.reset(instance);const double dynamicGain=ratioAt(api,instance,1000,false);
 if(!std::isfinite(dynamicGain)||dynamicGain<1.2||dynamicGain>1.6){double actualAmount=0,actualThreshold=0;api.get_parameter(instance,dynamicAmountId,&actualAmount);api.get_parameter(instance,thresholdId,&actualThreshold);std::cerr<<"Dynamic gain did not respond to the detector: "<<dynamicGain<<" amount="<<actualAmount<<" threshold="<<actualThreshold<<'\n';return 16;}
 uint32_t bytes=0,written=0;if(api.state_size(instance,&bytes)!=MLP_OK)return 17;
 std::array<uint8_t,512> state{};if(bytes>state.size()||api.save_state(instance,state.data(),uint32_t(state.size()),&written)!=MLP_OK||written!=bytes)return 18;
 if(!set(api,instance,gainId,-12)||api.load_state(instance,state.data(),written)!=MLP_OK)return 19;
 double restored=0;if(api.get_parameter(instance,gainId,&restored)!=MLP_OK||std::abs(restored-6)>1e-6)return 20;
 if(api.load_state(instance,state.data(),written-1)==MLP_OK)return 21;
 library.destroy(instance);if(!library.close())return 22;
 std::cout<<"PASS 16-band Spectral EQ, neutral response, bell gain, Mid/Side modes, dynamic gain and state validation\n";
 return 0;
}
