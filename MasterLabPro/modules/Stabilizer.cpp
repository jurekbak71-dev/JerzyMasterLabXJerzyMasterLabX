#include "../sdk/masterlabpro_module_abi.h"
#include "../sdk/masterlabpro_stabilizer.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <new>
#include <numbers>

namespace {
constexpr uint32_t parameterCount=MLP_STABILIZER_PARAMETER_COUNT;
constexpr uint32_t bandCount=MLP_STABILIZER_BAND_COUNT;
constexpr std::array<double,parameterCount> minimum{0.,0.,50.,0.,0.,0.,0.,0.,0.,0.};
constexpr std::array<double,parameterCount> maximum{100.,12.,2000.,100.,12.,1.,100.,100.,100.,1.};
// Match the legacy MasterLabX starting point: the module has audible authority
// when inserted, while the host can still set Amount to zero for a true neutral.
constexpr std::array<double,parameterCount> defaults{25.,0.,400.,55.,6.,0.,100.,100.,100.,0.};
constexpr std::array<const char*,parameterCount> names{
 "Amount","Sensitivity","Speed","Band Smoothing","Max Correction","Mode","Low","Mid","High","Bypass"
};
constexpr std::array<const char*,parameterCount> units{"%","dB","ms","%","dB","","%","%","%",""};
constexpr std::array<double,bandCount> bandCenters{40.,70.,125.,220.,400.,700.,1250.,2200.,4000.,7000.,12000.,17000.};
constexpr auto makeParameters(){
 std::array<MlpParameterDescriptor,parameterCount> out{};
 for(uint32_t i=0;i<parameterCount;++i){
  uint32_t flags=MLP_PARAMETER_AUTOMATABLE;
  if(i==2)flags|=MLP_PARAMETER_LOGARITHMIC;
  if(i==5||i==9)flags|=MLP_PARAMETER_INTEGER|MLP_PARAMETER_ENUM;
  const double neutral=i==0?0.:defaults[i];
  out[i]={sizeof(MlpParameterDescriptor),i+1,flags,0,names[i],units[i],minimum[i],maximum[i],defaults[i],neutral,(i==5||i==9)?1.:0.,i==2?40.:20.};
 }
 return out;
}
constexpr auto parameters=makeParameters();
constexpr MlpModuleDescriptor descriptor{
 sizeof(MlpModuleDescriptor),MLP_ABI_MAJOR,MLP_ABI_MINOR,1,MLP_STABILIZER_TYPE_HI,MLP_STABILIZER_TYPE_LO,
 MLP_CAP_STATE|MLP_CAP_STEREO|MLP_CAP_CONCURRENT_STATE_READ,2,2,parameterCount,0,
 "Stabilizer","Adaptive 12-band tonal stabilizer with bounded correction","Dynamics",parameters.data()
};
constexpr uint32_t stateBytes=4+4*parameterCount;
static_assert(std::atomic<float>::is_always_lock_free&&sizeof(float)==4);

float clean(float value) noexcept{return std::isfinite(value)?std::clamp(value,-64.f,64.f):0.f;}
float amplitude(float db) noexcept{return std::exp(db*0.1151292546497023f);}
}

struct MlpInstance {
 std::array<std::atomic<float>,parameterCount> targets{};
 std::array<float,parameterCount> values{};
 std::array<std::array<float,bandCount-1>,2> lowpass{};
 std::array<float,bandCount> energy{},gainDb{},targetDb{};
 std::array<float,bandCount-1> coefficients{};
 double rate=48000.;
 float parameterSmoothing=0.f,bypass=0.f;
 uint32_t maximumFrames=0,framesSinceUpdate=0,activeBands=bandCount;
 MlpInstance() noexcept {for(uint32_t i=0;i<parameterCount;++i)targets[i].store(float(defaults[i]),std::memory_order_relaxed);}
};

namespace {
const MlpModuleDescriptor* MLP_CALL describe(){return &descriptor;}
MlpResult MLP_CALL create(MlpInstance** out){
 if(!out)return MLP_ERROR_ARGUMENT;
 *out=new(std::nothrow) MlpInstance;
 return *out?MLP_OK:MLP_ERROR_INTERNAL;
}
void MLP_CALL destroy(MlpInstance* instance){delete instance;}
void updateCoefficients(MlpInstance& p) noexcept{
 for(uint32_t i=0;i<bandCount-1;++i){
  const double geometric=std::sqrt(bandCenters[i]*bandCenters[i+1]);
  const double frequency=std::min(geometric,p.rate*.42);
  const double g=std::tan(std::numbers::pi*frequency/p.rate);
  p.coefficients[i]=float(std::clamp(g/(1.+g),0.,.999));
 }
 p.activeBands=0;
 while(p.activeBands<bandCount&&bandCenters[p.activeBands]<p.rate*.42)++p.activeBands;
 p.activeBands=std::max(1u,p.activeBands);
}
void MLP_CALL reset(MlpInstance* p){
 if(!p)return;
 p->lowpass={};p->energy={};p->gainDb={};p->targetDb={};p->bypass=0.f;p->framesSinceUpdate=0;
 for(uint32_t i=0;i<parameterCount;++i)p->values[i]=p->targets[i].load(std::memory_order_relaxed);
}
MlpResult MLP_CALL prepare(MlpInstance* p,double rate,uint32_t maximumFrames,uint32_t channels){
 if(!p||!std::isfinite(rate)||rate<8000.||rate>768000.||!maximumFrames||channels!=2)return MLP_ERROR_ARGUMENT;
 p->rate=rate;p->maximumFrames=maximumFrames;
 p->parameterSmoothing=float(-std::expm1(-1./(rate*.02)));
 updateCoefficients(*p);reset(p);return MLP_OK;
}
MlpResult MLP_CALL setParameter(MlpInstance* p,uint32_t id,double value){
 if(!p||!id||id>parameterCount||!std::isfinite(value))return MLP_ERROR_ARGUMENT;
 const uint32_t index=id-1;
 const double bounded=std::clamp((index==5||index==9)?std::round(value):value,minimum[index],maximum[index]);
 p->targets[index].store(float(bounded),std::memory_order_relaxed);return MLP_OK;
}
MlpResult MLP_CALL getParameter(const MlpInstance* p,uint32_t id,double* value){
 if(!p||!value||!id||id>parameterCount)return MLP_ERROR_ARGUMENT;
 *value=p->targets[id-1].load(std::memory_order_relaxed);return MLP_OK;
}
float smoother(float current,float target,float coefficient) noexcept{
 const float next=std::lerp(current,target,coefficient);
 return next==current||std::abs(next-target)<1e-6f*std::max(1.f,std::abs(target))?target:next;
}
void updateCorrection(MlpInstance& p) noexcept{
 double sum=0.;float peak=0.f;
 for(uint32_t i=0;i<p.activeBands;++i){sum+=p.energy[i];peak=std::max(peak,p.energy[i]);}
 const double mean=sum/double(p.activeBands);
 if(mean<1e-18||peak<1e-18){p.targetDb={};return;}
 const float amount=p.values[0]*.01f,sensitivity=p.values[1],maximumCorrection=p.values[4];
 const float smoothing=p.values[3]*.01f;
 std::array<float,bandCount> raw{};
 for(uint32_t i=0;i<p.activeBands;++i){
  if(p.energy[i]<peak*1e-5f)continue;
   // Stabilize around the measured mean, as in the legacy MasterLabX
   // octave-band equalizer. Shape can correct both directions. Cut only
   // attenuates bands above the mean. Sensitivity is a dB dead-zone.
   const float difference=float(5.*std::log10(std::max(1e-18,double(mean)/p.energy[i])));
   const float magnitude=std::max(0.f,std::abs(difference)-sensitivity);
   float correction=std::copysign(std::min(maximumCorrection,magnitude),difference);
   if(p.values[5]>.5f)correction=std::min(0.f,correction);
  const float region=i<4?p.values[6]*.01f:(i<8?p.values[7]*.01f:p.values[8]*.01f);
  raw[i]=correction*amount*region;
 }
 for(uint32_t i=0;i<p.activeBands;++i){
  const float previous=i?raw[i-1]:raw[i],next=i+1<p.activeBands?raw[i+1]:raw[i];
  p.targetDb[i]=std::lerp(raw[i],raw[i]*.5f+(previous+next)*.25f,smoothing);
 }
 for(uint32_t i=p.activeBands;i<bandCount;++i)p.targetDb[i]=0.f;
}
MlpResult MLP_CALL process(MlpInstance* p,const MlpProcessContext* ctx){
 if(!p||!ctx||ctx->struct_size<sizeof(*ctx)||ctx->channels!=2||ctx->frames>p->maximumFrames||
    !ctx->audio||!ctx->audio[0]||!ctx->audio[1]||ctx->audio[0]==ctx->audio[1])return MLP_ERROR_ARGUMENT;
 std::array<float,parameterCount> targets{};
 for(uint32_t i=0;i<parameterCount;++i)targets[i]=p->targets[i].load(std::memory_order_relaxed);
 const float detectorAlpha=float(-std::expm1(-1./(p->rate*std::max(.05,double(targets[2])*.001))));
 const float bypassTarget=targets[9];
 for(uint32_t frame=0;frame<ctx->frames;++frame){
  for(uint32_t i=0;i<parameterCount;++i)p->values[i]=smoother(p->values[i],targets[i],p->parameterSmoothing);
  const float input[2]{clean(ctx->audio[0][frame]),clean(ctx->audio[1][frame])};
  std::array<std::array<float,bandCount>,2> bands{};
  for(uint32_t channel=0;channel<2;++channel){
   float previous=0.f;
   for(uint32_t i=0;i<bandCount-1;++i){
    const float coefficient=p->coefficients[i];
    auto& state=p->lowpass[channel][i];
    const float value=state+coefficient*(input[channel]-state);
    state=value;
    bands[channel][i]=value-previous;previous=value;
   }
   bands[channel][bandCount-1]=input[channel]-previous;
  }
  for(uint32_t band=0;band<bandCount;++band){
   const float power=(bands[0][band]*bands[0][band]+bands[1][band]*bands[1][band])*.5f;
   p->energy[band]=std::lerp(p->energy[band],power,detectorAlpha);
  }
  if(++p->framesSinceUpdate>=64){
   p->framesSinceUpdate=0;updateCorrection(*p);
   const float speed=std::max(.05f,p->values[2]*.001f);
   const float release=float(-std::expm1(-64./(p->rate*speed)));
   const float attack=float(-std::expm1(-64./(p->rate*.025)));
   const float maximumReduction=p->values[4];
   for(uint32_t i=0;i<bandCount;++i){
    const float coefficient=p->targetDb[i]<p->gainDb[i]?attack:release;
    p->gainDb[i]=smoother(p->gainDb[i],p->targetDb[i],coefficient);
    // Shape is bidirectional; Cut is strictly attenuating.  The previous
    // bounds were reversed, which silently disabled all positive correction
    // in the normal Shape mode.
    p->gainDb[i]=std::clamp(p->gainDb[i],-maximumReduction,
      p->values[5]>.5f?0.f:maximumReduction);
   }
  }
  float wet[2]{};
  for(uint32_t channel=0;channel<2;++channel)
   for(uint32_t band=0;band<bandCount;++band)wet[channel]+=bands[channel][band]*amplitude(p->gainDb[band]);
  p->bypass=smoother(p->bypass,bypassTarget,p->parameterSmoothing);
  for(uint32_t channel=0;channel<2;++channel)
   ctx->audio[channel][frame]=clean(std::lerp(wet[channel],input[channel],p->bypass));
 }
 return MLP_OK;
}
uint32_t MLP_CALL latency(const MlpInstance*){return 0;}
MlpResult MLP_CALL stateSize(const MlpInstance* p,uint32_t* bytes){
 if(!p||!bytes)return MLP_ERROR_ARGUMENT;
 *bytes=stateBytes;
 return MLP_OK;
}
MlpResult MLP_CALL saveState(const MlpInstance* p,void* destination,uint32_t capacity,uint32_t* written){
 if(!p||!written)return MLP_ERROR_ARGUMENT;
 *written=stateBytes;
 if(!destination||capacity<stateBytes)return MLP_ERROR_CAPACITY;
 auto* bytes=static_cast<uint8_t*>(destination);
 const auto write=[&](size_t offset,uint32_t value){for(unsigned i=0;i<4;++i)bytes[offset+i]=uint8_t(value>>(i*8));};
 write(0,0x3154534du);
 for(uint32_t i=0;i<parameterCount;++i)write(4+4*i,std::bit_cast<uint32_t>(p->targets[i].load(std::memory_order_relaxed)));
 return MLP_OK;
}
MlpResult MLP_CALL loadState(MlpInstance* p,const void* source,uint32_t bytes){
 if(!p||!source||bytes!=stateBytes)return MLP_ERROR_ARGUMENT;
 const auto* input=static_cast<const uint8_t*>(source);
 const auto read=[&](size_t offset){uint32_t value=0;for(unsigned i=0;i<4;++i)value|=uint32_t(input[offset+i])<<(8*i);return value;};
 if(read(0)!=0x3154534du)return MLP_ERROR_STATE;
 std::array<float,parameterCount> values{};
 for(uint32_t i=0;i<parameterCount;++i){
  values[i]=std::bit_cast<float>(read(4+4*i));
  if(!std::isfinite(values[i])||values[i]<minimum[i]||values[i]>maximum[i]||((i==5||i==9)&&std::round(values[i])!=values[i]))return MLP_ERROR_STATE;
 }
 for(uint32_t i=0;i<parameterCount;++i)p->targets[i].store(values[i],std::memory_order_relaxed);
 return MLP_OK;
}
}

extern "C" MLP_EXPORT MlpResult MLP_CALL masterlabpro_get_module_api(uint32_t major,uint32_t minor,MlpModuleApi* api){
 if(!api||api->struct_size<sizeof(*api))return MLP_ERROR_ARGUMENT;
 if(major!=MLP_ABI_MAJOR||minor>MLP_ABI_MINOR)return MLP_ERROR_ABI;
 *api={sizeof(*api),MLP_ABI_MAJOR,MLP_ABI_MINOR,0,describe,create,destroy,prepare,reset,process,
       setParameter,getParameter,latency,stateSize,saveState,loadState};
 return MLP_OK;
}
