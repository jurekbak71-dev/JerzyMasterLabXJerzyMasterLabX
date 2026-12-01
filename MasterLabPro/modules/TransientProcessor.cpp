#include "../sdk/masterlabpro_transient_processor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <new>
#include <numbers>

namespace {
constexpr uint32_t count=MLP_TRANSIENT_PROCESSOR_PARAMETER_COUNT;
constexpr uint32_t speed=6,mix=7,bypass=8;
constexpr uint32_t stateBytes=4+4*count;
constexpr std::array<double,count> minimum{-100.,-100.,-100.,-100.,-100.,-100.,25.,0.,0.};
constexpr std::array<double,count> maximum{100.,100.,100.,100.,100.,100.,160.,100.,1.};
constexpr std::array<double,count> initial{0.,0.,0.,0.,0.,0.,60.,100.,0.};
constexpr std::array<const char*,count> names{"Low Attack","Low Sustain","Mid Attack","Mid Sustain",
                                             "High Attack","High Sustain","Speed","Mix","Bypass"};
constexpr auto buildParameters(){
 std::array<MlpParameterDescriptor,count> out{};
 for(uint32_t i=0;i<count;++i){
  uint32_t flags=MLP_PARAMETER_AUTOMATABLE;
  if(i==speed)flags|=MLP_PARAMETER_LOGARITHMIC;
  if(i==bypass)flags|=MLP_PARAMETER_INTEGER|MLP_PARAMETER_ENUM;
  out[i]={sizeof(MlpParameterDescriptor),i+1,flags,0,names[i],i==speed?"ms":i==bypass?"":"%",
          minimum[i],maximum[i],initial[i],initial[i],i==bypass?1.:0.,20.};
 }
 return out;
}
constexpr auto parameters=buildParameters();
constexpr MlpModuleDescriptor descriptor{
 sizeof(MlpModuleDescriptor),MLP_ABI_MAJOR,MLP_ABI_MINOR,1,
 MLP_TRANSIENT_PROCESSOR_TYPE_HI,MLP_TRANSIENT_PROCESSOR_TYPE_LO,
 MLP_CAP_STATE|MLP_CAP_STEREO|MLP_CAP_NONLINEAR|MLP_CAP_CONCURRENT_STATE_READ,
 2,2,count,0,"Transient Processor","Stereo-linked three-band attack and sustain processing","Dynamics",parameters.data()
};
static_assert(sizeof(float)==4&&std::atomic<float>::is_always_lock_free);

float clean(float value) noexcept{return std::isfinite(value)?std::clamp(value,-64.f,64.f):0.f;}
float coefficient(double rate,double time) noexcept{return float(-std::expm1(-1./(rate*time)));}

struct Split {
 float low=0.f,midLow=0.f;
 std::array<float,3> tick(float sample,float lowCoefficient,float highCoefficient) noexcept{
  low=std::lerp(low,sample,lowCoefficient);
  midLow=std::lerp(midLow,sample,highCoefficient);
  return {low,midLow-low,sample-midLow};
 }
};
struct Envelope {float fast=0.f,slow=0.f;};
} // namespace

struct MlpInstance {
 std::array<std::atomic<float>,count> targets{};
 std::array<float,count> values{};
 std::array<Split,2> channels{};
 std::array<Envelope,3> bands{};
 double rate=48000.;
 float lowCoefficient=0.f,highCoefficient=0.f,parameterCoefficient=0.f;
 std::array<float,3> fast{};
 float slow=0.f,lastSpeed=-1.f;
 uint32_t maxFrames=0,clock=0;
 MlpInstance() noexcept{
  for(uint32_t i=0;i<count;++i)targets[i].store(float(initial[i]),std::memory_order_relaxed);
 }
};

namespace {
void updateSpeed(MlpInstance& p) noexcept{
 const float value=p.values[speed];
 if(value==p.lastSpeed)return;
 p.lastSpeed=value;
 const double seconds=double(value)*.001;
 p.fast={coefficient(p.rate,seconds*.14),coefficient(p.rate,seconds*.035),coefficient(p.rate,seconds*.025)};
 p.slow=coefficient(p.rate,seconds);
}
const MlpModuleDescriptor* MLP_CALL describe(){return &descriptor;}
MlpResult MLP_CALL create(MlpInstance** out){
 if(!out)return MLP_ERROR_ARGUMENT;
 *out=new(std::nothrow) MlpInstance;
 return *out?MLP_OK:MLP_ERROR_INTERNAL;
}
void MLP_CALL destroy(MlpInstance* p){delete p;}
void MLP_CALL reset(MlpInstance* p){
 if(!p)return;
 p->channels={};p->bands={};p->clock=0;p->lastSpeed=-1.f;
 for(uint32_t i=0;i<count;++i)p->values[i]=p->targets[i].load(std::memory_order_relaxed);
 updateSpeed(*p);
}
MlpResult MLP_CALL prepare(MlpInstance* p,double rate,uint32_t frames,uint32_t channels){
 if(!p||!std::isfinite(rate)||rate<8000.||rate>768000.||!frames||channels!=2)return MLP_ERROR_ARGUMENT;
 p->rate=rate;p->maxFrames=frames;
 p->lowCoefficient=coefficient(rate,1./(2.*std::numbers::pi*170.));
 p->highCoefficient=coefficient(rate,1./(2.*std::numbers::pi*std::min(3400.,rate*.37)));
 p->parameterCoefficient=coefficient(rate,.02);
 reset(p);return MLP_OK;
}
MlpResult MLP_CALL setParameter(MlpInstance* p,uint32_t id,double value){
 if(!p||id<1||id>count||!std::isfinite(value))return MLP_ERROR_ARGUMENT;
 const auto index=id-1;
 p->targets[index].store(float(std::clamp(index==bypass?std::round(value):value,minimum[index],maximum[index])),
                         std::memory_order_relaxed);
 return MLP_OK;
}
MlpResult MLP_CALL getParameter(const MlpInstance* p,uint32_t id,double* value){
 if(!p||!value||id<1||id>count)return MLP_ERROR_ARGUMENT;
 *value=p->targets[id-1].load(std::memory_order_relaxed);return MLP_OK;
}
MlpResult MLP_CALL process(MlpInstance* p,const MlpProcessContext* context){
 if(!p||!context||context->struct_size<sizeof(*context)||context->channels!=2||context->frames>p->maxFrames||
    !context->audio||!context->audio[0]||!context->audio[1]||context->audio[0]==context->audio[1])return MLP_ERROR_ARGUMENT;
 std::array<float,count> targets{};
 for(uint32_t i=0;i<count;++i)targets[i]=p->targets[i].load(std::memory_order_relaxed);
 auto& values=p->values;
 for(uint32_t frame=0;frame<context->frames;++frame){
  for(uint32_t i=0;i<count;++i){
   values[i]=std::lerp(values[i],targets[i],p->parameterCoefficient);
   if(std::abs(values[i]-targets[i])<1.e-5f)values[i]=targets[i];
  }
  if((p->clock++&31u)==0)updateSpeed(*p);
  const float left=clean(context->audio[0][frame]),right=clean(context->audio[1][frame]);
  const auto leftBands=p->channels[0].tick(left,p->lowCoefficient,p->highCoefficient);
  const auto rightBands=p->channels[1].tick(right,p->lowCoefficient,p->highCoefficient);
  float deltaL=0.f,deltaR=0.f;
  for(size_t band=0;band<p->bands.size();++band){
   auto& envelope=p->bands[band];
   const float level=std::max(std::abs(leftBands[band]),std::abs(rightBands[band]));
   envelope.fast=std::lerp(envelope.fast,level,p->fast[band]);
   envelope.slow=std::lerp(envelope.slow,level,p->slow);
   const float contrast=envelope.fast-envelope.slow;
   constexpr float floor=.001f;
   const float attack=std::max(0.f,contrast)/(floor+envelope.fast);
   const float sustain=std::max(0.f,-contrast)/(floor+envelope.slow);
   // The bands only contribute their gain difference. Neutral sums to the
   // exact input even when crossover filters have nonzero state.
   const float change=.009f*values[band*2]*attack+.009f*values[band*2+1]*sustain;
   deltaL+=leftBands[band]*change;
   deltaR+=rightBands[band]*change;
  }
  const float wet=(1.f-values[bypass])*values[mix]*.01f;
  context->audio[0][frame]=clean(left+wet*deltaL);
  context->audio[1][frame]=clean(right+wet*deltaR);
 }
 return MLP_OK;
}
uint32_t MLP_CALL latency(const MlpInstance*){return 0;}
MlpResult MLP_CALL stateSize(const MlpInstance* p,uint32_t* bytes){
 if(!p||!bytes)return MLP_ERROR_ARGUMENT;
 *bytes=stateBytes;return MLP_OK;
}
MlpResult MLP_CALL saveState(const MlpInstance* p,void* destination,uint32_t capacity,uint32_t* written){
 if(!p||!written)return MLP_ERROR_ARGUMENT;
 *written=stateBytes;
 if(!destination||capacity<stateBytes)return MLP_ERROR_CAPACITY;
 auto* dst=static_cast<uint8_t*>(destination);
 const auto write=[dst](uint32_t offset,uint32_t word){
  for(uint32_t i=0;i<4;++i)dst[offset+i]=uint8_t(word>>(8*i));
 };
 write(0,0x31524e54u);
 for(uint32_t i=0;i<count;++i)write(4+4*i,std::bit_cast<uint32_t>(p->targets[i].load(std::memory_order_relaxed)));
 return MLP_OK;
}
MlpResult MLP_CALL loadState(MlpInstance* p,const void* source,uint32_t bytes){
 if(!p||!source||bytes!=stateBytes)return MLP_ERROR_ARGUMENT;
 const auto* src=static_cast<const uint8_t*>(source);
 const auto read=[src](uint32_t offset){
  uint32_t word=0;for(uint32_t i=0;i<4;++i)word|=uint32_t(src[offset+i])<<(8*i);return word;
 };
 if(read(0)!=0x31524e54u)return MLP_ERROR_STATE;
 std::array<float,count> values{};
 for(uint32_t i=0;i<count;++i){
  values[i]=std::bit_cast<float>(read(4+4*i));
  if(!std::isfinite(values[i])||values[i]<minimum[i]||values[i]>maximum[i]||
     (i==bypass&&std::round(values[i])!=values[i]))return MLP_ERROR_STATE;
 }
 for(uint32_t i=0;i<count;++i)p->targets[i].store(values[i],std::memory_order_relaxed);
 return MLP_OK;
}
} // namespace

extern "C" MLP_EXPORT MlpResult MLP_CALL masterlabpro_get_module_api(uint32_t major,uint32_t minor,MlpModuleApi* api){
 if(!api||api->struct_size<sizeof(*api))return MLP_ERROR_ARGUMENT;
 if(major!=MLP_ABI_MAJOR||minor>MLP_ABI_MINOR)return MLP_ERROR_ABI;
 *api={sizeof(*api),MLP_ABI_MAJOR,MLP_ABI_MINOR,0,describe,create,destroy,prepare,reset,process,
       setParameter,getParameter,latency,stateSize,saveState,loadState};
 return MLP_OK;
}
