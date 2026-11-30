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
constexpr std::array<double,parameterCount> minimum{0.,0.,50.,0.,0.,0.,0.,0.,0.,0.,0.,0.,0.};
constexpr std::array<double,parameterCount> maximum{100.,12.,2000.,100.,12.,1.,100.,100.,100.,1.,2.,3.,1.};
// Match the legacy MasterLabX starting point: the module has audible authority
// when inserted, while the host can still set Amount to zero for a true neutral.
constexpr std::array<double,parameterCount> defaults{25.,0.,400.,55.,6.,0.,100.,100.,100.,0.,0.,0.,1.};
constexpr std::array<const char*,parameterCount> names{
 "Amount","Sensitivity","Speed","Band Smoothing","Max Correction","Mode","Low","Mid","High","Bypass",
 "Tonal Profile","Authority","Tame Transients"
};
constexpr std::array<const char*,parameterCount> units{"%","dB","ms","%","dB","","%","%","%","","","",""};
constexpr bool discrete(uint32_t index){return index==5||index>=9;}
constexpr std::array<double,bandCount> bandCenters{40.,70.,125.,220.,400.,700.,1250.,2200.,4000.,7000.,12000.,17000.};
constexpr auto makeParameters(){
 std::array<MlpParameterDescriptor,parameterCount> out{};
 for(uint32_t i=0;i<parameterCount;++i){
  uint32_t flags=MLP_PARAMETER_AUTOMATABLE;
  if(i==2)flags|=MLP_PARAMETER_LOGARITHMIC;
  if(discrete(i))flags|=MLP_PARAMETER_INTEGER|MLP_PARAMETER_ENUM;
  const double neutral=i==0?0.:defaults[i];
  out[i]={sizeof(MlpParameterDescriptor),i+1,flags,0,names[i],units[i],minimum[i],maximum[i],defaults[i],neutral,discrete(i)?1.:0.,i==2?40.:20.};
 }
 return out;
}
constexpr auto parameters=makeParameters();
constexpr MlpModuleDescriptor descriptor{
 sizeof(MlpModuleDescriptor),MLP_ABI_MAJOR,MLP_ABI_MINOR,2,MLP_STABILIZER_TYPE_HI,MLP_STABILIZER_TYPE_LO,
 MLP_CAP_STATE|MLP_CAP_STEREO|MLP_CAP_CONCURRENT_STATE_READ,2,2,parameterCount,0,
 "Stabilizer","Adaptive 12-band tonal stabilizer with bounded correction","Dynamics",parameters.data()
};
constexpr uint32_t stateBytes=4+4*parameterCount;
constexpr uint32_t legacyStateBytes=4+4*10;
constexpr std::array<float,4> authorityScale{1.f,.75f,1.35f,1.8f};
constexpr std::array<float,4> authorityLimit{12.f,4.f,9.f,12.f};
static_assert(std::atomic<float>::is_always_lock_free&&sizeof(float)==4);

float clean(float value) noexcept{return std::isfinite(value)?std::clamp(value,-64.f,64.f):0.f;}

struct Biquad {
 float b0=1.f,b1=0.f,b2=0.f,a1=0.f,a2=0.f,x1=0.f,x2=0.f,y1=0.f,y2=0.f;
 float tick(float x) noexcept{const float y=b0*x+b1*x1+b2*x2-a1*y1-a2*y2;x2=x1;x1=x;y2=y1;y1=clean(y);return y1;}
 void notch(double rate,double frequency,double q) noexcept{
  const double w=2.*std::numbers::pi*std::clamp(frequency,10.,rate*.45)/rate,s=std::sin(w),c=std::cos(w),alpha=s/(2.*q);
  normalize(1.+alpha,1.,-2.*c,1.,-2.*c,1.-alpha);
 }
 void bell(double rate,double frequency,double gain,double q) noexcept{
  const double w=2.*std::numbers::pi*std::clamp(frequency,10.,rate*.45)/rate,s=std::sin(w),c=std::cos(w),alpha=s/(2.*q),a=std::pow(10.,gain/40.);
  const double a0=1.+alpha/a;const double nb0=1.+alpha*a,nb1=-2.*c,nb2=1.-alpha*a,na1=-2.*c,na2=1.-alpha/a;
  // Keep the filter history across coefficient updates during playback.
  normalize(a0,nb0,nb1,nb2,na1,na2);
 }
 private:
 void normalize(double a0,double nb0,double nb1,double nb2,double na1,double na2) noexcept{b0=float(nb0/a0);b1=float(nb1/a0);b2=float(nb2/a0);a1=float(na1/a0);a2=float(na2/a0);}
};
}

struct MlpInstance {
 std::array<std::atomic<float>,parameterCount> targets{};
 std::array<float,parameterCount> values{};
 std::array<std::array<Biquad,bandCount>,2> detectors{},filters{};
 std::array<float,bandCount> energy{},gainDb{},targetDb{};
 std::array<std::atomic<float>,MLP_STABILIZER_RESPONSE_SIZE> response{};
 std::atomic<uint32_t> responseRevision{0};
 double rate=48000.;
 float parameterSmoothing=0.f,bypass=0.f;
 float fullEnergy=0.f,transientPeak=0.f,peakDecay=0.f;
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
 p.activeBands=0;
 while(p.activeBands<bandCount&&bandCenters[p.activeBands]<p.rate*.42)++p.activeBands;
 p.activeBands=std::max(1u,p.activeBands);
}
void publishResponse(MlpInstance& p) noexcept{
 p.responseRevision.fetch_add(1);
 for(uint32_t band=0;band<bandCount;++band){
  const auto& f=p.filters[0][band];
  const std::array coefficients{f.b0,f.b1,f.b2,f.a1,f.a2};
  for(uint32_t i=0;i<coefficients.size();++i)p.response[5*band+i].store(coefficients[i]);
 }
 p.response.back().store(p.bypass);
 p.responseRevision.fetch_add(1);
}
void MLP_CALL reset(MlpInstance* p){
 if(!p)return;
 p->energy={};p->gainDb={};p->targetDb={};p->bypass=0.f;p->framesSinceUpdate=0;
 p->detectors={};p->filters={};
 p->fullEnergy=p->transientPeak=0.f;
 for(uint32_t channel=0;channel<2;++channel)for(uint32_t band=0;band<bandCount;++band){
  p->detectors[channel][band].notch(p->rate,bandCenters[band],1.4);
  p->filters[channel][band].bell(p->rate,bandCenters[band],0.,1.4);
 }
 for(uint32_t i=0;i<parameterCount;++i)p->values[i]=p->targets[i].load(std::memory_order_relaxed);
 publishResponse(*p);
}
MlpResult MLP_CALL prepare(MlpInstance* p,double rate,uint32_t maximumFrames,uint32_t channels){
 if(!p||!std::isfinite(rate)||rate<8000.||rate>768000.||!maximumFrames||channels!=2)return MLP_ERROR_ARGUMENT;
 p->rate=rate;p->maximumFrames=maximumFrames;
 p->parameterSmoothing=float(-std::expm1(-1./(rate*.02)));
 p->peakDecay=float(std::exp(-1./(rate*.01)));
 updateCoefficients(*p);reset(p);return MLP_OK;
}
MlpResult MLP_CALL setParameter(MlpInstance* p,uint32_t id,double value){
 if(!p||!id||id>parameterCount||!std::isfinite(value))return MLP_ERROR_ARGUMENT;
 const uint32_t index=id-1;
 const double bounded=std::clamp(discrete(index)?std::round(value):value,minimum[index],maximum[index]);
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
 const auto authority=size_t(p.values[11]);
 const auto profile=int(p.values[10]);
 const float amount=p.values[0]*.01f,sensitivity=p.values[1];
 const float maximumCorrection=std::min(p.values[4]*authorityScale[authority],authorityLimit[authority]);
 const float crest=p.transientPeak/std::sqrt(std::max(1e-18f,p.fullEnergy));
 const float protection=std::lerp(1.f,std::clamp(1.25f-.25f*crest,.25f,1.f),p.values[12]);
 const float support=authority==0?1.f:std::clamp(float((1.-peak/sum)*1.35),.35f,1.f);
 const float smoothing=p.values[3]*.01f;
 std::array<float,bandCount> raw{};
 for(uint32_t i=0;i<p.activeBands;++i){
  if(p.energy[i]<peak*1e-5f)continue;
   // Stabilize around the measured mean, as in the legacy MasterLabX
   // octave-band equalizer. Shape can correct both directions. Cut only
   // attenuates bands above the mean. Sensitivity is a dB dead-zone.
   const double tilt=profile==1?(i<4?1.6:(i>8?.85:1.)):(profile==2&&i>7?.65:1.);
   const float difference=float(5.*std::log10(std::max(1e-18,mean*tilt/p.energy[i])));
   const float magnitude=std::max(0.f,std::abs(difference)-sensitivity);
   float correction=std::copysign(std::min(maximumCorrection,magnitude*authorityScale[authority]),difference);
   if(p.values[5]>.5f)correction=std::min(0.f,correction);
  const float region=i<4?p.values[6]*.01f:(i<8?p.values[7]*.01f:p.values[8]*.01f);
  raw[i]=correction*amount*region*protection*support;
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
 bool responseUpdated=false;
 for(uint32_t frame=0;frame<ctx->frames;++frame){
  for(uint32_t i=0;i<parameterCount;++i)
   p->values[i]=i==10||i==11?targets[i]:smoother(p->values[i],targets[i],p->parameterSmoothing);
  const float input[2]{clean(ctx->audio[0][frame]),clean(ctx->audio[1][frame])};
  const float power=(input[0]*input[0]+input[1]*input[1])*.5f;
  p->fullEnergy=std::lerp(p->fullEnergy,power,detectorAlpha);
  p->transientPeak=std::max({std::abs(input[0]),std::abs(input[1]),p->transientPeak*p->peakDecay});
  std::array<std::array<float,bandCount>,2> bands{};
  for(uint32_t channel=0;channel<2;++channel)for(uint32_t band=0;band<bandCount;++band)
    bands[channel][band]=input[channel]-p->detectors[channel][band].tick(input[channel]);
  for(uint32_t band=0;band<bandCount;++band){
   const float bandPower=(bands[0][band]*bands[0][band]+bands[1][band]*bands[1][band])*.5f;
   p->energy[band]=std::lerp(p->energy[band],bandPower,detectorAlpha);
  }
  if(++p->framesSinceUpdate>=64){
   responseUpdated=true;
   p->framesSinceUpdate=0;updateCorrection(*p);
   const float speed=std::max(.05f,p->values[2]*.001f);
   const float release=float(-std::expm1(-64./(p->rate*speed)));
   const float attack=float(-std::expm1(-64./(p->rate*.025)));
   for(uint32_t i=0;i<bandCount;++i){
    const float coefficient=p->targetDb[i]<p->gainDb[i]?attack:release;
    p->gainDb[i]=smoother(p->gainDb[i],p->targetDb[i],coefficient);
    // Shape is bidirectional; Cut is strictly attenuating.  The previous
    // bounds were reversed, which silently disabled all positive correction
    // in the normal Shape mode.
    // Slew into a new authority setting without jumping the live filter gains.
    p->gainDb[i]=std::clamp(p->gainDb[i],-12.f,p->values[5]>.5f?0.f:12.f);
    for(uint32_t channel=0;channel<2;++channel)
      p->filters[channel][i].bell(p->rate,bandCenters[i],p->gainDb[i],1.4);
   }
  }
  float wet[2]{};
  for(uint32_t channel=0;channel<2;++channel){
   wet[channel]=input[channel];
   for(uint32_t band=0;band<bandCount;++band)wet[channel]=p->filters[channel][band].tick(wet[channel]);
  }
  p->bypass=smoother(p->bypass,bypassTarget,p->parameterSmoothing);
  for(uint32_t channel=0;channel<2;++channel)
   ctx->audio[channel][frame]=clean(std::lerp(wet[channel],input[channel],p->bypass));
 }
 if(responseUpdated)publishResponse(*p);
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
 if(!p||!source||(bytes!=stateBytes&&bytes!=legacyStateBytes))return MLP_ERROR_ARGUMENT;
 const auto* input=static_cast<const uint8_t*>(source);
 const auto read=[&](size_t offset){uint32_t value=0;for(unsigned i=0;i<4;++i)value|=uint32_t(input[offset+i])<<(8*i);return value;};
 if(read(0)!=0x3154534du)return MLP_ERROR_STATE;
 std::array<float,parameterCount> values{};
 for(uint32_t i=0;i<(bytes-4)/4;++i){
  values[i]=std::bit_cast<float>(read(4+4*i));
  if(!std::isfinite(values[i])||values[i]<minimum[i]||values[i]>maximum[i]||(discrete(i)&&std::round(values[i])!=values[i]))return MLP_ERROR_STATE;
 }
 for(uint32_t i=0;i<parameterCount;++i)p->targets[i].store(values[i],std::memory_order_relaxed);
 return MLP_OK;
}
}

extern "C" MLP_EXPORT MlpResult MLP_CALL masterlabpro_read_stabilizer_response_v1(
 const MlpInstance* p,float* destination,uint32_t count){
 if(!p||!destination||count!=MLP_STABILIZER_RESPONSE_SIZE)return MLP_ERROR_ARGUMENT;
 const auto revision=p->responseRevision.load();
 if(revision%2u)return MLP_ERROR_UNSUPPORTED;
 for(uint32_t i=0;i<count;++i)destination[i]=p->response[i].load();
 return p->responseRevision.load()==revision?MLP_OK:MLP_ERROR_UNSUPPORTED;
}

extern "C" MLP_EXPORT MlpResult MLP_CALL masterlabpro_get_module_api(uint32_t major,uint32_t minor,MlpModuleApi* api){
 if(!api||api->struct_size<sizeof(*api))return MLP_ERROR_ARGUMENT;
 if(major!=MLP_ABI_MAJOR||minor>MLP_ABI_MINOR)return MLP_ERROR_ABI;
 *api={sizeof(*api),MLP_ABI_MAJOR,MLP_ABI_MINOR,0,describe,create,destroy,prepare,reset,process,
       setParameter,getParameter,latency,stateSize,saveState,loadState};
 return MLP_OK;
}
