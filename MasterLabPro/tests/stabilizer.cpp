#include "ModuleLoader.h"
#include "masterlabpro_stabilizer.h"
#include <array>
#include <cmath>
#include <complex>
#include <iostream>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

namespace {
struct Harness {
 ml::ModuleLibrary library;
 MlpInstance* instance=nullptr;
 const MlpModuleApi* api=nullptr;
 bool open(const std::filesystem::path& path){
  std::string error;
  if(!library.open(path,path.parent_path(),error)){std::cerr<<error<<'\n';return false;}
  api=library.api();instance=library.create(error);
  return instance!=nullptr;
 }
 ~Harness(){if(instance&&api)api->destroy(instance);}
};
}

int main(int argc,char** argv){
 if(argc!=2)return 1;
 Harness h;if(!h.open(argv[1]))return 2;
 const auto& api=*h.api;
 const auto* descriptor=api.get_descriptor();
 if(!descriptor||descriptor->type_id_hi!=MLP_STABILIZER_TYPE_HI||descriptor->type_id_lo!=MLP_STABILIZER_TYPE_LO||
    descriptor->parameter_count!=MLP_STABILIZER_PARAMETER_COUNT||descriptor->minimum_channels!=2||descriptor->maximum_channels!=2)return 3;
 if(api.prepare(h.instance,48000,128,2)!=MLP_OK||api.get_latency_samples(h.instance)!=0)return 4;
 if(api.set_parameter(h.instance,11,0.)!=MLP_OK||
    api.set_parameter(h.instance,12,0.)!=MLP_OK||
    api.set_parameter(h.instance,13,0.)!=MLP_OK){
  std::cerr<<"Missing tonal profile, correction authority or transient protection\n";
  return 23;
 }
 double defaultAmount=0.;
 if(api.get_parameter(h.instance,1,&defaultAmount)!=MLP_OK||std::abs(defaultAmount-25.)>1e-6)return 4;
 if(api.set_parameter(h.instance,1,0.)!=MLP_OK)return 4;
 api.reset(h.instance);
 std::array<float,128> left{},right{};float* channels[]{left.data(),right.data()};
 MlpProcessContext block{sizeof(block),128,2,0,channels};
 auto runTone=[&](double hz,double amplitude,int blocks,int firstMeasureBlock=0){
  double inputPower=0,outputPower=0;size_t count=0;
  for(int b=0;b<blocks;++b){
   for(size_t i=0;i<left.size();++i){
    const double phase=2*std::numbers::pi*hz*double(b*int(left.size())+int(i))/48000.;
    left[i]=right[i]=float(amplitude*std::sin(phase));
   }
   if(api.process(h.instance,&block)!=MLP_OK)return std::array<double,2>{-1.,-1.};
   if(b>=firstMeasureBlock)for(size_t i=0;i<left.size();++i){
    const auto phase=2*std::numbers::pi*hz*double(b*int(left.size())+int(i))/48000.;
    const auto input=amplitude*std::sin(phase);
    inputPower+=input*input;outputPower+=double(left[i])*left[i];++count;
   }
  }
  return std::array<double,2>{std::sqrt(inputPower/double(count)),std::sqrt(outputPower/double(count))};
 };
 const auto neutral=runTone(997.,.4,32,8);
 if(std::abs(neutral[0]-neutral[1])>1e-6)return 5;
 if(api.set_parameter(h.instance,1,25.)!=MLP_OK)return 5;
 api.reset(h.instance);
 const auto defaultCorrection=runTone(2500.,.35,1000,800);
 if(!(defaultCorrection[1]<defaultCorrection[0]*.995))return 5;
 // Shape must be able to restore a weak band, unlike Cut.  The 1.25 kHz
 // component establishes the tonal mean while the weaker 7 kHz component
 // must receive a positive correction in Shape mode.
 auto runMix=[&](){
  double inputPower=0,outputPower=0,inputHigh=0,outputHigh=0,highNorm=0;size_t count=0;
  for(int b=0;b<1000;++b){
   for(size_t i=0;i<left.size();++i){
    const auto n=double(b*int(left.size())+int(i));
    left[i]=right[i]=float(.30*std::sin(2*std::numbers::pi*1250.*n/48000.)+
                            .025*std::sin(2*std::numbers::pi*7000.*n/48000.));
   }
   if(api.process(h.instance,&block)!=MLP_OK)return std::array<double,2>{-1.,-1.};
   if(b>=800)for(size_t i=0;i<left.size();++i){
    const auto n=double(b*int(left.size())+int(i));
    const auto input=.30*std::sin(2*std::numbers::pi*1250.*n/48000.)+
                     .025*std::sin(2*std::numbers::pi*7000.*n/48000.);
    const auto high=std::sin(2*std::numbers::pi*7000.*n/48000.);
    inputPower+=input*input;outputPower+=double(left[i])*left[i];++count;
    inputHigh+=input*high;outputHigh+=double(left[i])*high;highNorm+=high*high;
   }
  }
  (void)inputPower;(void)outputPower;
  return std::array<double,2>{inputHigh/highNorm,outputHigh/highNorm};
 };
 if(api.set_parameter(h.instance,1,100.)!=MLP_OK||api.set_parameter(h.instance,5,12.)!=MLP_OK||
    api.set_parameter(h.instance,6,0.)!=MLP_OK)return 5;
 api.reset(h.instance);const auto shapeMix=runMix();
 if(api.set_parameter(h.instance,6,1.)!=MLP_OK)return 5;
 api.reset(h.instance);const auto cutMix=runMix();
 if(!(shapeMix[1]>cutMix[1]*1.01))return 5;
 if(api.set_parameter(h.instance,1,0.)!=MLP_OK)return 5;
 api.reset(h.instance);
 const std::array<std::pair<uint32_t,double>,9> tame{{{1,100.},{2,0.},{3,180.},{4,40.},{5,6.},{6,0.},{7,100.},{8,100.},{9,100.}}};
 for(const auto& [id,value]:tame)if(api.set_parameter(h.instance,id,value)!=MLP_OK)return 6;
 api.reset(h.instance);
 const auto stabilized=runTone(2500.,.35,1000,800);
 std::cout<<"2500 Hz RMS input/output: "<<stabilized[0]<<" / "<<stabilized[1]<<'\n';
 if(!(stabilized[1]<stabilized[0]*.99))return 8;
 const auto readResponse=h.library.stabilizerResponse();
 std::array<float,MLP_STABILIZER_RESPONSE_SIZE> response{};
 if(!readResponse||readResponse(h.instance,response.data(),MLP_STABILIZER_RESPONSE_SIZE)!=MLP_OK)return 20;
 const auto z=std::polar(1.,-2.*std::numbers::pi*2500./48000.);
 const auto z2=z*z;
 std::complex<double> transfer{1.};
 for(std::size_t band=0;band<MLP_STABILIZER_BAND_COUNT;++band){
  const auto* c=response.data()+5*band;
  transfer*=(double(c[0])+double(c[1])*z+double(c[2])*z2)/
            (1.+double(c[3])*z+double(c[4])*z2);
 }
 if(std::abs(std::abs(transfer)-stabilized[1]/stabilized[0])>.02)return 21;
 if(api.set_parameter(h.instance,12,1.)!=MLP_OK)return 24;
 api.reset(h.instance);
 const auto cleanAuthority=runTone(2500.,.35,1000,800);
 if(api.set_parameter(h.instance,12,3.)!=MLP_OK)return 25;
 api.reset(h.instance);
 const auto extremeAuthority=runTone(2500.,.35,1000,800);
 if(!(extremeAuthority[1]<cleanAuthority[1]*.98))return 26;
 if(api.set_parameter(h.instance,12,0.)!=MLP_OK)return 27;
 if(api.set_parameter(h.instance,2,12.)!=MLP_OK)return 9;
 api.reset(h.instance);
 const auto insensitive=runTone(2500.,.35,1000,800);
 if(std::abs(insensitive[0]-insensitive[1])>stabilized[0]*.005)return 10;
 if(api.set_parameter(h.instance,2,0.)!=MLP_OK||api.set_parameter(h.instance,10,1.)!=MLP_OK)return 11;
 // The click-free bypass uses a 20 ms ramp; measure after it has settled.
 const auto bypassed=runTone(2500.,.35,128,100);
 if(std::abs(bypassed[0]-bypassed[1])>1e-5)return 12;
 if(readResponse(h.instance,response.data(),MLP_STABILIZER_RESPONSE_SIZE)!=MLP_OK||response.back()<.999f)return 22;
 std::array<uint8_t,4+4*MLP_STABILIZER_PARAMETER_COUNT> state{};uint32_t written=0;
 if(api.save_state(h.instance,state.data(),uint32_t(state.size()),&written)!=MLP_OK||written!=state.size())return 13;
 if(api.set_parameter(h.instance,1,0.)!=MLP_OK||api.load_state(h.instance,state.data(),written)!=MLP_OK)return 14;
 double restored=0;if(api.get_parameter(h.instance,1,&restored)!=MLP_OK||restored!=100.)return 15;
 if(api.set_parameter(h.instance,11,2.)!=MLP_OK||
    api.set_parameter(h.instance,12,3.)!=MLP_OK||
    api.set_parameter(h.instance,13,1.)!=MLP_OK||
    api.load_state(h.instance,state.data(),44)!=MLP_OK)return 28;
 for(uint32_t id:{11u,12u,13u})
  if(api.get_parameter(h.instance,id,&restored)!=MLP_OK||restored!=0.)return 29;
 state[0]^=0xff;if(api.load_state(h.instance,state.data(),written)==MLP_OK)return 16;
 for(const double rate:{8000.,44100.,48000.,96000.,192000.})for(const uint32_t size:{1u,17u,64u,127u,128u}){
  if(api.prepare(h.instance,rate,size,2)!=MLP_OK)return 17;
  std::vector<float> l(size,1e-30f),r(size,-.25f);l[0]=std::numeric_limits<float>::quiet_NaN();r[0]=std::numeric_limits<float>::infinity();
  float* audio[]{l.data(),r.data()};MlpProcessContext ctx{sizeof(ctx),size,2,0,audio};
  if(api.process(h.instance,&ctx)!=MLP_OK)return 18;
  for(uint32_t i=0;i<size;++i)if(!std::isfinite(l[i])||!std::isfinite(r[i]))return 19;
 }
 std::cout<<"PASS Stabilizer neutral/tame/sensitivity/bypass/state/rate guards\n";
 return 0;
}
