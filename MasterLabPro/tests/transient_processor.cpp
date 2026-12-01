#include "ModuleLoader.h"
#include <array>
#include <cmath>
#include <iostream>
#include <numbers>
#include <vector>

namespace {
constexpr int rate=48000,attackAt=9600,releaseAt=14400,length=28800;
double energy(const std::vector<float>& audio,int start,int end){
 double power=0.;
 for(int i=start;i<end;++i){const double x=audio[size_t(i)];power+=x*x;}
 return power;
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
 if(std::string(api.get_descriptor()->name)!="Transient Processor"||api.get_latency_samples(instance)!=0)return finish(4);
 const auto render=[&](int block,int id,double value,double hz){
  if(api.prepare(instance,rate,512,2)!=MLP_OK)return std::vector<float>{};
  for(uint32_t p=0;p<api.get_descriptor()->parameter_count;++p){
   const auto& parameter=api.get_descriptor()->parameters[p];
   if(api.set_parameter(instance,parameter.id,parameter.default_value)!=MLP_OK)return std::vector<float>{};
  }
  if(id&&api.set_parameter(instance,uint32_t(id),value)!=MLP_OK)return std::vector<float>{};
  api.reset(instance);
  std::vector<float> left(length),right(length);
  for(int i=attackAt;i<length;++i){
   const double tail=i<releaseAt?1.:std::exp(-double(i-releaseAt)/2600.);
   left[size_t(i)]=float(.25*tail*std::sin(2.*std::numbers::pi*hz*double(i-attackAt)/rate));
   right[size_t(i)]=left[size_t(i)]*-.5f;
  }
  for(int i=0;i<length;i+=block){
   float* channels[]{left.data()+i,right.data()+i};
   MlpProcessContext context{sizeof(context),uint32_t(std::min(block,length-i)),2,0,channels};
   if(api.process(instance,&context)!=MLP_OK)return std::vector<float>{};
  }
  for(size_t i=0;i<left.size();++i)
   if(!std::isfinite(left[i])||std::abs(right[i]+.5f*left[i])>1.e-6f)return std::vector<float>{};
  return left;
 };
 const auto dry=render(257,0,0.,1000.);
 const auto up=render(127,3,100.,1000.),down=render(64,3,-100.,1000.);
 const auto longTail=render(257,4,100.,1000.),shortTail=render(257,4,-100.,1000.);
 if(dry.empty()||up.empty()||down.empty()||longTail.empty()||shortTail.empty())return finish(5);
 const auto onset=[&](const auto& audio){return energy(audio,attackAt,attackAt+480);};
 const auto tail=[&](const auto& audio){return energy(audio,releaseAt+960,releaseAt+3600);};
 std::cout<<"Attack ±: "<<10.*std::log10(onset(up)/onset(dry))<<" / "<<10.*std::log10(onset(down)/onset(dry))
          <<" dB; sustain ±: "<<10.*std::log10(tail(longTail)/tail(dry))<<" / "<<10.*std::log10(tail(shortTail)/tail(dry))<<" dB\n";
 if(onset(up)<onset(dry)*1.25||onset(down)>onset(dry)*.8)return finish(6);
 if(tail(longTail)<tail(dry)*1.25||tail(shortTail)>tail(dry)*.8)return finish(7);
 if(std::abs(onset(longTail)/onset(dry)-1.)>.2)return finish(8);
 if(up!=render(1,3,100.,1000.)||dry!=render(1,9,1.,1000.))return finish(9);
 const auto lowTest=render(257,5,100.,55.),lowDry=render(257,0,0.,55.);
 if(lowTest.empty()||lowDry.empty()||std::abs(onset(lowTest)/onset(lowDry)-1.)>.1)return finish(10);
 return finish(0);
}
