#include "../src/ModuleLoader.h"
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <new>

namespace {
constexpr uint32_t dynamicEqBandCount=8,dynamicEqParametersPerBand=8,dynamicEqParameterCount=64;
bool auditAllocations=false;
std::size_t allocations=0;
void check(bool ok,const char* message){if(!ok){std::cerr<<message<<'\n';std::exit(1);}}
bool set(const MlpModuleApi& api,MlpInstance* instance,uint32_t id,double value){return api.set_parameter(instance,id,value)==MLP_OK;}
double ratioAt(const MlpModuleApi& api,MlpInstance* instance,double rate,double hz,float amplitude){
 constexpr uint32_t block=128;std::array<float,block> left{},right{};float* audio[]{left.data(),right.data()};
 MlpProcessContext context{sizeof(context),block,2,0,audio};double input=0,output=0;
 for(int b=0;b<180;++b){for(uint32_t i=0;i<block;++i){const double phase=2*std::numbers::pi*hz*double(b*block+i)/rate;left[i]=right[i]=float(amplitude*std::sin(phase));}const auto before=left;if(api.process(instance,&context)!=MLP_OK)return -1.;if(b>90)for(uint32_t i=0;i<block;++i){input+=double(before[i])*before[i];output+=double(left[i])*left[i];}}
 return input>0?std::sqrt(output/input):0.;
}
void configureBand(const MlpModuleApi& api,MlpInstance* instance,uint32_t band,double hz,double gain,double threshold,double range,bool enabled=true){
 const uint32_t id=band*dynamicEqParametersPerBand;
 for(uint32_t other=0;other<dynamicEqBandCount;++other)if(other!=band)check(set(api,instance,other*dynamicEqParametersPerBand+8,0.),"inactive band setup failed");
 check(set(api,instance,id+1,hz)&&set(api,instance,id+2,gain)&&set(api,instance,id+3,2.)&&set(api,instance,id+4,threshold)&&set(api,instance,id+5,range)&&set(api,instance,id+6,2.)&&set(api,instance,id+7,60.)&&set(api,instance,id+8,enabled?1.:0.),"band parameter setup failed");
}
}

void* operator new(std::size_t size){if(auditAllocations)++allocations;if(auto* p=std::malloc(size?size:1))return p;throw std::bad_alloc();}
void* operator new[](std::size_t size){return ::operator new(size);}
void* operator new(std::size_t size,const std::nothrow_t&)noexcept{try{return ::operator new(size);}catch(...){return nullptr;}}
void* operator new[](std::size_t size,const std::nothrow_t&)noexcept{try{return ::operator new[](size);}catch(...){return nullptr;}}
void operator delete(void* p)noexcept{std::free(p);}void operator delete[](void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}void operator delete[](void* p,std::size_t)noexcept{std::free(p);}
void operator delete(void* p,const std::nothrow_t&)noexcept{::operator delete(p);}void operator delete[](void* p,const std::nothrow_t&)noexcept{::operator delete[](p);}

int main(int argc,char** argv){
 if(argc!=2)return 2;
 std::string error;ml::ModuleLibrary library;
 if(!library.open(std::filesystem::path(argv[1]),std::filesystem::path(argv[1]).parent_path(),error)){std::cerr<<error<<'\n';return 3;}
 const auto* descriptor=library.api()->get_descriptor();
 if(std::string(descriptor->name)!="Dynamic EQ"||descriptor->parameter_count!=dynamicEqParameterCount){std::cerr<<"expected the legacy eight-band Dynamic EQ module, got "<<descriptor->name<<"/"<<descriptor->parameter_count<<'\n';return 10;}
 auto* instance=library.create(error);if(!instance)return 4;const auto& api=*library.api();
 for(double rate:{44100.,48000.,96000.,192000.}){
  check(api.prepare(instance,rate,257,2)==MLP_OK,"prepare failed");
  for(uint32_t band=0;band<dynamicEqBandCount;++band){const uint32_t first=band*8;for(uint32_t field=0;field<8;++field)check(descriptor->parameters[first+field].id==first+field+1,"legacy parameter order changed");}
  for(uint32_t id=1;id<=dynamicEqParameterCount;++id)check(set(api,instance,id,descriptor->parameters[id-1].default_value),"default parameter rejected");
  // A signal below threshold keeps the dynamic gain neutral; static gain remains independent.
  configureBand(api,instance,0,1000.,0.,-24.,-9.);api.reset(instance);
  const double quiet=ratioAt(api,instance,rate,1000.,.001f);
  check(std::abs(quiet-1.)<.01,"dynamic EQ changed a signal below threshold");
  configureBand(api,instance,0,1000.,0.,-30.,-9.);api.reset(instance);
  const double reduced=ratioAt(api,instance,rate,1000.,.3f);
  check(reduced<.45,"negative dynamic range did not reduce a tone above threshold");
  configureBand(api,instance,0,1000.,0.,-30.,6.);api.reset(instance);
  const double boosted=ratioAt(api,instance,rate,1000.,.3f);
  check(boosted>1.6,"positive dynamic range did not boost a tone above threshold");
  configureBand(api,instance,0,1000.,6.,0.,0.);api.reset(instance);
  const double staticBoost=ratioAt(api,instance,rate,1000.,.03f);
  check(staticBoost>1.85&&staticBoost<2.15,"static gain is not independent of dynamic range");
  configureBand(api,instance,0,1000.,0.,-42.,-9.,false);api.reset(instance);
  const double disabled=ratioAt(api,instance,rate,1000.,.3f);
  check(std::abs(disabled-1.)<.01,"disabled dynamic EQ band is not transparent");
  // Every band is a real filter, including the highest band, and the analyzer meter reports its action.
  for(uint32_t band=0;band<dynamicEqBandCount;++band){for(uint32_t b=0;b<dynamicEqBandCount;++b)configureBand(api,instance,b,std::array<double,8>{150,2500,7500,100,400,1200,4500,11000}[b],0.,-42.,-9.,false);check(set(api,instance,band*8+8,1.),"band enable failed");api.reset(instance);const double hz=std::array<double,8>{150,2500,7500,100,400,1200,4500,11000}[band];const double changed=ratioAt(api,instance,rate,hz,.25f);if(changed>=.85)std::cerr<<"band="<<band+1<<" rate="<<rate<<" ratio="<<changed<<'\n';check(changed<.85,"one of the eight Dynamic EQ bands did not process its center frequency");if(band==0){const auto read=library.dynamicEq();check(read!=nullptr,"dynamic activity telemetry export missing");const float action=read(instance,band);check(action< -8.5f&&action>=-9.1f,"live band action telemetry is not aligned with the applied dynamic range");}}
 }
 // The control cadence is sample-based, not host-block based.
 check(api.prepare(instance,48000,1024,2)==MLP_OK,"partition prepare failed");configureBand(api,instance,2,7500.,0.,-30.,-8.);api.reset(instance);
 std::array<float,1024> l1{},r1{},l2{},r2{};for(size_t i=0;i<l1.size();++i)l1[i]=r1[i]=l2[i]=r2[i]=float(.2*std::sin(2*std::numbers::pi*7500.*double(i)/48000.));
 float* a1[]{l1.data(),r1.data()};MlpProcessContext c1{sizeof(c1),1024,2,0,a1};check(api.process(instance,&c1)==MLP_OK,"large partition process failed");
 api.reset(instance);std::size_t offset=0;for(uint32_t n:{1u,31u,32u,33u,127u,257u,243u,300u}){float* a2[]{l2.data()+offset,r2.data()+offset};MlpProcessContext c2{sizeof(c2),n,2,0,a2};check(api.process(instance,&c2)==MLP_OK,"split partition process failed");offset+=n;}check(offset==1024,"split test partition size error");for(size_t i=0;i<l1.size();++i)check(std::abs(l1[i]-l2[i])<1e-6f,"output changed with host block partitioning");
 uint32_t bytes=0,written=0;check(api.state_size(instance,&bytes)==MLP_OK&&bytes==4+4*dynamicEqParameterCount,"module state size mismatch");std::array<uint8_t,512> state{};check(api.save_state(instance,state.data(),uint32_t(state.size()),&written)==MLP_OK&&written==bytes,"save state failed");configureBand(api,instance,2,3333.,4.,-20.,7.);check(api.load_state(instance,state.data(),written)==MLP_OK,"valid state was rejected");double restored=0;check(api.get_parameter(instance,2*8+1,&restored)==MLP_OK&&std::abs(restored-7500.)<1e-5,"state did not restore frequency");state[7]=0xff;check(api.load_state(instance,state.data(),written)==MLP_ERROR_STATE,"invalid state value was accepted");
 api.reset(instance);std::array<float,257> left{},right{};float* audio[]{left.data(),right.data()};MlpProcessContext process{sizeof(process),257,2,0,audio};auditAllocations=true;for(int i=0;i<100;++i)check(api.process(instance,&process)==MLP_OK,"process failed during allocation audit");auditAllocations=false;check(allocations==0,"Dynamic EQ allocated in the audio callback");
 library.destroy(instance);check(library.close(),"library did not close after instance destruction");
 std::cout<<"PASS eight-band DSP behavior, parameter automation ranges, state, live telemetry, arbitrary block sizes, four sample rates and allocation-free processing\n";
}
