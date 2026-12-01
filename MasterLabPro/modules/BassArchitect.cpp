#include "../sdk/masterlabpro_bass_architect.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <new>
#include <numbers>

namespace {
constexpr uint32_t count=MLP_BASS_ARCHITECT_PARAMETER_COUNT;
constexpr uint32_t stateBytes=4+4*count;
enum Parameter : uint32_t {sub,punch,harmonics,tightness,dynamics,warmth,frequency,mix,bypass};
constexpr std::array<double,count> minimum{-9.,-100.,0.,0.,0.,0.,45.,0.,0.};
constexpr std::array<double,count> maximum{9.,100.,100.,100.,100.,100.,180.,100.,1.};
constexpr std::array<double,count> initial{0.,0.,0.,0.,0.,0.,90.,100.,0.};
constexpr std::array<const char*,count> names{"Sub Bass","Punch","Harmonics","Tightness","Dynamics","Warmth","Frequency","Mix","Bypass"};
constexpr std::array<const char*,count> units{"dB","%","%","%","%","%","Hz","%",""};
constexpr auto buildParameters(){
 std::array<MlpParameterDescriptor,count> out{};
 for(uint32_t i=0;i<count;++i){
  uint32_t flags=MLP_PARAMETER_AUTOMATABLE;
  if(i==frequency)flags|=MLP_PARAMETER_LOGARITHMIC;
  if(i==bypass)flags|=MLP_PARAMETER_INTEGER|MLP_PARAMETER_ENUM;
  out[i]={sizeof(MlpParameterDescriptor),i+1,flags,0,names[i],units[i],minimum[i],maximum[i],
          initial[i],initial[i],i==bypass?1.:0.,20.};
 }
 return out;
}
constexpr auto parameters=buildParameters();
constexpr MlpModuleDescriptor descriptor{
 sizeof(MlpModuleDescriptor),MLP_ABI_MAJOR,MLP_ABI_MINOR,1,
 MLP_BASS_ARCHITECT_TYPE_HI,MLP_BASS_ARCHITECT_TYPE_LO,
 MLP_CAP_STATE|MLP_CAP_STEREO|MLP_CAP_NONLINEAR|MLP_CAP_CONCURRENT_STATE_READ,
 2,2,count,0,"Bass Architect","Stereo-linked low-end contour, punch and bass harmonics","Dynamics",parameters.data()
};
static_assert(sizeof(float)==4&&std::atomic<float>::is_always_lock_free);

float clean(float sample) noexcept {
 return std::isfinite(sample)?std::clamp(sample,-64.f,64.f):0.f;
}

float onePole(double rate,double time) noexcept {
 return float(-std::expm1(-1./(rate*time)));
}

struct Coefficients {
 double b0=1.,b1=0.,b2=0.,a1=0.,a2=0.;
};
struct Delay {
 double x1=0.,x2=0.,y1=0.,y2=0.;
 float tick(float x,const Coefficients& c) noexcept {
  const double y=c.b0*x+c.b1*x1+c.b2*x2-c.a1*y1-c.a2*y2;
  x2=x1;x1=x;y2=y1;y1=std::abs(y)<1.e-25?0.:y;
  return float(y1);
 }
};

Coefficients lowShelf(double rate,double hz,double gain) noexcept {
 if(gain==0.)return {};
 const double a=std::exp(gain*std::numbers::ln10/40.);
 const double w=2.*std::numbers::pi*hz/rate;
 const double c=std::cos(w),beta=std::sqrt(2.*a)*std::sin(w);
 const double p=a+1.,m=a-1.,a0=p+m*c+beta;
 return {a*(p-m*c+beta)/a0,2.*a*(m-p*c)/a0,a*(p-m*c-beta)/a0,
         -2.*(m+p*c)/a0,(p+m*c-beta)/a0};
}

Coefficients filter(double rate,double hz,double q,bool bandpass) noexcept {
 const double w=2.*std::numbers::pi*hz/rate;
 const double c=std::cos(w),alpha=std::sin(w)/(2.*q),a0=1.+alpha;
 const double b=bandpass?alpha:(1.-c)*.5;
 return {b/a0,bandpass?0.:2.*b/a0,bandpass?-b/a0:b/a0,-2.*c/a0,(1.-alpha)/a0};
}
struct Channel {
 Delay shelf,rumble,body,exciterA,exciterB,harmonicLP;
 float dc=0.f;
};
} // namespace

struct MlpInstance {
 std::array<std::atomic<float>,count> targets{};
 std::array<float,count> values{};
 std::array<Channel,2> channels{};
 Coefficients shelf,rumble,body,exciterA,exciterB,harmonicLP;
 double rate=48000.;
 double coefficientFrequency=-1.,shelfGainDb=0.,rumbleGainDb=0.;
 float smoothing=0.f,fastAlpha=0.f,slowAlpha=0.f,dcAlpha=0.f;
 float fastPower=0.f,slowPower=0.f;
 uint32_t maxFrames=0,clock=0;
 MlpInstance() noexcept {
  for(uint32_t i=0;i<count;++i)targets[i].store(float(initial[i]),std::memory_order_relaxed);
 }
};

namespace {
void coefficients(MlpInstance& p) noexcept {
 const auto& v=p.values;
 const double split=v[frequency];
 const double gain=v[sub];
 const double rumbleGain=-.12*double(v[tightness]);
 const bool frequencyChanged=split!=p.coefficientFrequency;
 if(frequencyChanged||gain!=p.shelfGainDb){
  p.shelf=lowShelf(p.rate,split,gain);p.shelfGainDb=gain;
 }
 if(frequencyChanged||rumbleGain!=p.rumbleGainDb){
  p.rumble=lowShelf(p.rate,split*.56,rumbleGain);p.rumbleGainDb=rumbleGain;
 }
 if(!frequencyChanged)return;
 p.coefficientFrequency=split;
 p.body=filter(p.rate,split*1.35,.67,true);
 p.exciterA=filter(p.rate,split*1.18,.5411961,false);
 p.exciterB=filter(p.rate,split*1.18,1.306563,false);
 p.harmonicLP=filter(p.rate,split*4.2,.7071068,false);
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
 p->channels={};p->fastPower=p->slowPower=0.f;p->clock=0;
 p->coefficientFrequency=-1.;
 for(uint32_t i=0;i<count;++i)p->values[i]=p->targets[i].load(std::memory_order_relaxed);
 coefficients(*p);
}
MlpResult MLP_CALL prepare(MlpInstance* p,double rate,uint32_t frames,uint32_t channels){
 if(!p||!std::isfinite(rate)||rate<8000.||rate>768000.||!frames||channels!=2)return MLP_ERROR_ARGUMENT;
 p->rate=rate;p->maxFrames=frames;
 p->smoothing=onePole(rate,.020);p->fastAlpha=onePole(rate,.008);
 p->slowAlpha=onePole(rate,.110);p->dcAlpha=onePole(rate,1./(2.*std::numbers::pi*18.));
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
MlpResult MLP_CALL process(MlpInstance* p,const MlpProcessContext* ctx){
 if(!p||!ctx||ctx->struct_size<sizeof(*ctx)||ctx->channels!=2||ctx->frames>p->maxFrames||
    !ctx->audio||!ctx->audio[0]||!ctx->audio[1]||ctx->audio[0]==ctx->audio[1])return MLP_ERROR_ARGUMENT;
 std::array<float,count> targets{};
 for(uint32_t i=0;i<count;++i)targets[i]=p->targets[i].load(std::memory_order_relaxed);
 auto& v=p->values;
 for(uint32_t frame=0;frame<ctx->frames;++frame){
  for(uint32_t i=0;i<count;++i){
   v[i]=std::lerp(v[i],targets[i],p->smoothing);
   if(std::abs(v[i]-targets[i])<1.e-5f)v[i]=targets[i];
  }
  if((p->clock++&31u)==0)coefficients(*p);
  std::array<float,2> dry{},bodySignal{},exciter{},contour{};
  for(size_t c=0;c<2;++c){
   auto& state=p->channels[c];
   dry[c]=clean(ctx->audio[c][frame]);
   contour[c]=state.rumble.tick(state.shelf.tick(dry[c],p->shelf),p->rumble);
   bodySignal[c]=state.body.tick(dry[c],p->body);
   exciter[c]=state.exciterB.tick(state.exciterA.tick(dry[c],p->exciterA),p->exciterB);
  }
  // Both channels receive the same dynamics gain, retaining stereo balance.
  const float power=(bodySignal[0]*bodySignal[0]+bodySignal[1]*bodySignal[1])*.5f;
  p->fastPower=std::lerp(p->fastPower,power,p->fastAlpha);
  p->slowPower=std::lerp(p->slowPower,power,p->slowAlpha);
  const float transient=std::clamp((p->fastPower-p->slowPower)/(p->fastPower+1.e-4f),0.f,1.f);
  const float reduction=.65f*v[dynamics]*.01f*
      std::clamp((std::sqrt(p->slowPower)-.055f)/.14f,0.f,1.f);
  const float bodyChange=.8f*v[punch]*.01f*transient-reduction;
  const float wet=(1.f-v[bypass])*v[mix]*.01f;
  for(size_t c=0;c<2;++c){
   auto& state=p->channels[c];
   const float source=exciter[c],square=source*source;
   // The even term introduces an octave without a first-order gain term.
   const float octave=.8f*v[harmonics]*.01f*square/(1.f+square);
   const float tone=.55f*v[warmth]*.01f*source*square/(1.f+square);
   const float generated=octave+tone;
   state.dc=std::lerp(state.dc,generated,p->dcAlpha);
   const float coloured=state.harmonicLP.tick(generated-state.dc,p->harmonicLP);
   const float difference=(contour[c]-dry[c])+bodyChange*bodySignal[c]+coloured;
   ctx->audio[c][frame]=clean(dry[c]+wet*difference);
  }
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
 write(0,0x31534142u);
 for(uint32_t i=0;i<count;++i)write(4+4*i,std::bit_cast<uint32_t>(p->targets[i].load(std::memory_order_relaxed)));
 return MLP_OK;
}
MlpResult MLP_CALL loadState(MlpInstance* p,const void* source,uint32_t bytes){
 if(!p||!source||bytes!=stateBytes)return MLP_ERROR_ARGUMENT;
 const auto* src=static_cast<const uint8_t*>(source);
 const auto read=[src](uint32_t offset){
  uint32_t word=0;for(uint32_t i=0;i<4;++i)word|=uint32_t(src[offset+i])<<(8*i);return word;
 };
 if(read(0)!=0x31534142u)return MLP_ERROR_STATE;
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
