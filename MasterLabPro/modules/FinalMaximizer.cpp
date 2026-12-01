#include "../sdk/masterlabpro_final_maximizer.h"
#include "FourTimesFir.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <new>
#include <numbers>

namespace {
constexpr uint32_t count=MLP_FINAL_MAXIMIZER_PARAMETER_COUNT;
enum Parameter : uint32_t { drive, ceiling, density, clip, attack, release, transient, stereoLink, adaptive, bypass };
constexpr std::array<double,count> minimum{0.,-12.,0.,0.,.1,15.,0.,0.,0.,0.};
constexpr std::array<double,count> maximum{24.,-.1,100.,100.,3.,600.,100.,100.,1.,1.};
constexpr std::array<double,count> initial{0.,-1.,0.,0.,1.,110.,30.,100.,1.,0.};
constexpr std::array<const char*,count> names{"Input Gain","Ceiling","Density","Soft Clip","Attack","Release","Transient Preserve","Stereo Link","Adaptive Release","Bypass"};
constexpr std::array<const char*,count> units{"dB","dBTP","%","%","ms","ms","%","%","",""};
constexpr uint32_t stateBytes=4+count*4;
constexpr uint32_t detectorTaps=65,detectorDelay=(detectorTaps-1)/2;
constexpr uint32_t protectionRadius=26,maxDelay=5000;
constexpr float reconstructionMargin=.900f;

constexpr auto makeParameters(){
 std::array<MlpParameterDescriptor,count> out{};
 for(uint32_t i=0;i<count;++i){
  uint32_t flags=MLP_PARAMETER_AUTOMATABLE;
  if(i==attack||i==release)flags|=MLP_PARAMETER_LOGARITHMIC;
  if(i>=adaptive)flags|=MLP_PARAMETER_INTEGER|MLP_PARAMETER_ENUM;
  out[i]={sizeof(MlpParameterDescriptor),i+1,flags,0,names[i],units[i],minimum[i],maximum[i],
          initial[i],initial[i],i>=adaptive?1.:0.,20.};
 }
 return out;
}
constexpr auto parameters=makeParameters();
constexpr MlpModuleDescriptor descriptor{
 sizeof(MlpModuleDescriptor),MLP_ABI_MAJOR,MLP_ABI_MINOR,1,
 MLP_FINAL_MAXIMIZER_TYPE_HI,MLP_FINAL_MAXIMIZER_TYPE_LO,
 MLP_CAP_STATE|MLP_CAP_STEREO|MLP_CAP_NONLINEAR|MLP_CAP_CONCURRENT_STATE_READ,
 2,2,count,0,"Final Maximizer","Stereo loudness, oversampled soft clipping and lookahead peak limiting","Dynamics",parameters.data()
};
static_assert(sizeof(float)==4&&std::atomic<float>::is_always_lock_free&&std::atomic<uint64_t>::is_always_lock_free);

float alpha(double rate,double time) noexcept{return float(-std::expm1(-1./(rate*time)));}
float amplitude(float db) noexcept{return std::pow(10.f,db*.05f);}
float decibels(float value) noexcept{return 20.f*std::log10(std::max(value,1.e-6f));}
float clean(float value) noexcept{return std::isfinite(value)?std::clamp(value,-64.f,64.f):0.f;}
float smooth(float state,float value,float coefficient) noexcept {
 const float next=state+coefficient*(value-state);
 return std::abs(next)>1.e-25f?next:0.f;
}
uint64_t pack(float left,float right) noexcept{
 return (uint64_t(std::bit_cast<uint32_t>(left))<<32)|std::bit_cast<uint32_t>(right);
}

const auto& peakPhases(){
 static const auto coefficients=[]{
  std::array<std::array<float,detectorTaps>,3> result{};
  for(size_t phase=0;phase<result.size();++phase){
   double sum=0.;
   for(size_t tap=0;tap<detectorTaps;++tap){
    const auto offset=double(tap)-detectorDelay+double(phase+1)*.25;
    const auto angle=2.*std::numbers::pi*double(tap)/double(detectorTaps-1);
    const auto window=.42-.5*std::cos(angle)+.08*std::cos(2.*angle);
    const auto value=window*std::sin(std::numbers::pi*offset)/(std::numbers::pi*offset);
    result[phase][tap]=float(value);sum+=value;
   }
   for(auto& coefficient:result[phase])coefficient/=float(sum);
  }
  return result;
 }();
 return coefficients;
}

struct PeakDetector {
 ml::fir4::History<detectorTaps> history;
 float tick(float x) noexcept{
  history.push(x);
  const auto* samples=history.ordered();
  float peak=std::abs(samples[detectorDelay]);
  for(const auto& phase:peakPhases())peak=std::max(peak,std::abs(ml::fir4::convolve(samples,phase)));
  return peak;
 }
};

template <size_t storage> struct Delay {
 std::array<float,storage> samples{};
 size_t index=0;
 float tick(float input,size_t length) noexcept{
  const auto delayed=samples[index];
  samples[index]=input;
  if(++index==length)index=0;
  return delayed;
 }
};

template <size_t storage> struct Maximum {
 struct Point {uint32_t time=0;float value=0.f;};
 std::array<Point,storage> points{};
 size_t first=0,last=0;
 float tick(float value,uint32_t time,uint32_t window) noexcept {
  while(first!=last&&time-points[first].time>=window)first=(first+1)%storage;
  while(first!=last){
   const auto previous=(last+storage-1)%storage;
   if(points[previous].value>value)break;
   last=previous;
  }
  points[last]={time,value};last=(last+1)%storage;
  return points[first].value;
 }
};

struct SoftClipper {
 ml::fir4::History<ml::fir4::phaseLength> input;
 ml::fir4::History<ml::fir4::firLength> delta;
 Delay<ml::fir4::latencySamples> dry;
 float tick(float x,float amount,float limit) noexcept {
  const float aligned=dry.tick(x,ml::fir4::latencySamples);
  input.push(x);
  float result=aligned;
  const float knee=limit*.73f,width=limit-knee;
  for(uint32_t phase=0;phase<ml::fir4::oversampling;++phase){
   float change=0.f;
   if(amount>0.f){
    const float sample=ml::fir4::convolve(input.ordered(),ml::fir4::phases()[phase]);
    const float magnitude=std::abs(sample);
    if(magnitude>knee){
     const float shaped=knee+width*std::tanh((magnitude-knee)/width);
     change=std::copysign((magnitude-shaped)*amount,-sample);
    }
   }
   delta.push(change);
   if(phase==0)result+=ml::fir4::convolve(delta.ordered(),ml::fir4::kernel());
  }
  return result;
 }
};

struct Channel {
 PeakDetector inputPeak,limiterPeak,outputPeak;
 SoftClipper colour;
 Delay<maxDelay> dry,wet,peakDelay;
 Maximum<maxDelay+detectorDelay+protectionRadius+2> anticipate;
 Maximum<2*protectionRadius+3> protect;
 float gain=1.f;
};
} // namespace

struct MlpInstance {
 std::array<std::atomic<float>,count> targets{};
 std::array<float,count> values{};
 std::array<Channel,2> channels{};
 std::atomic<uint64_t> peaks{pack(-120.f,-120.f)},reduction{0};
 std::array<float,4> lastControl{};
 double rate=48000.;
 uint32_t maxFrames=0,clock=0,lookahead=346;
 float smoothing=0.f,slowRelease=0.f,densitySmoothing=0.f;
 float inputGain=1.f,outputCeiling=1.f,attackAlpha=0.f,releaseAlpha=0.f;
 float rms=0.f,fast=0.f,densityGain=1.f,densityTarget=1.f;
 MlpInstance() noexcept {
  for(uint32_t i=0;i<count;++i)targets[i].store(float(initial[i]),std::memory_order_relaxed);
 }
};

namespace {
void updateControls(MlpInstance& p) noexcept {
 const auto& v=p.values;
 if(v[drive]!=p.lastControl[0]){p.inputGain=amplitude(v[drive]);p.lastControl[0]=v[drive];}
 if(v[ceiling]!=p.lastControl[1]){p.outputCeiling=amplitude(v[ceiling]);p.lastControl[1]=v[ceiling];}
 if(v[attack]!=p.lastControl[2]){p.attackAlpha=alpha(p.rate,v[attack]*.001);p.lastControl[2]=v[attack];}
 if(v[release]!=p.lastControl[3]){p.releaseAlpha=alpha(p.rate,v[release]*.001);p.lastControl[3]=v[release];}
 const float level=decibels(std::sqrt(p.rms));
 const float upward=std::clamp((-15.f-level)*.42f,0.f,6.f)*std::clamp((level+65.f)/18.f,0.f,1.f);
 const float downward=std::clamp((level+15.f)*.40f,0.f,7.f);
 const float accent=std::clamp((p.fast-p.rms)/(p.rms+1.e-5f),0.f,1.f);
 const float densityDb=(upward-downward)*v[density]*.01f*(1.f-accent*v[transient]*.01f);
 p.densityTarget=amplitude(densityDb);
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
 for(auto& channel:p->channels)channel=Channel{};
 p->clock=0;p->rms=p->fast=0.f;p->densityTarget=p->densityGain=1.f;
 p->lastControl.fill(-100.f);
 for(uint32_t i=0;i<count;++i)p->values[i]=p->targets[i].load(std::memory_order_relaxed);
 p->peaks.store(pack(-120.f,-120.f),std::memory_order_relaxed);
 p->reduction.store(0,std::memory_order_relaxed);
 updateControls(*p);
}
MlpResult MLP_CALL prepare(MlpInstance* p,double rate,uint32_t frames,uint32_t channels){
 if(!p||!std::isfinite(rate)||rate<8000.||rate>768000.||!frames||channels!=2)return MLP_ERROR_ARGUMENT;
 p->rate=rate;p->maxFrames=frames;
 p->lookahead=uint32_t(std::ceil(rate*.006))+detectorDelay+protectionRadius;
 p->smoothing=alpha(rate,.020);p->slowRelease=alpha(rate,.120);p->densitySmoothing=alpha(rate,.012);
 (void)peakPhases();(void)ml::fir4::phases();
 reset(p);return MLP_OK;
}
MlpResult MLP_CALL setParameter(MlpInstance* p,uint32_t id,double value){
 if(!p||id<1||id>count||!std::isfinite(value))return MLP_ERROR_ARGUMENT;
 const uint32_t i=id-1;
 p->targets[i].store(float(std::clamp(i>=adaptive?std::round(value):value,minimum[i],maximum[i])),std::memory_order_relaxed);
 return MLP_OK;
}
MlpResult MLP_CALL getParameter(const MlpInstance* p,uint32_t id,double* value){
 if(!p||!value||id<1||id>count)return MLP_ERROR_ARGUMENT;
 *value=p->targets[id-1].load(std::memory_order_relaxed);return MLP_OK;
}
uint32_t MLP_CALL latency(const MlpInstance* p){
 return p?p->lookahead+ml::fir4::latencySamples:0;
}

MlpResult MLP_CALL process(MlpInstance* p,const MlpProcessContext* context){
 if(!p||!context||context->struct_size<sizeof(*context)||context->channels!=2||context->frames>p->maxFrames||
    !context->audio||!context->audio[0]||!context->audio[1]||context->audio[0]==context->audio[1])return MLP_ERROR_ARGUMENT;
 std::array<float,count> targets{};
 for(uint32_t i=0;i<count;++i)targets[i]=p->targets[i].load(std::memory_order_relaxed);
 auto& v=p->values;
 float inputPeak=0.f,outputPeak=0.f,minimumGain=1.f,minimumDensity=1.f;
 for(uint32_t frame=0;frame<context->frames;++frame){
  for(uint32_t i=0;i<count;++i){
   const float candidate=std::lerp(v[i],targets[i],p->smoothing);
   v[i]=std::abs(candidate-targets[i])<1.e-5f?targets[i]:candidate;
  }
  const uint32_t time=p->clock++;
  if((time&15u)==0)updateControls(*p);
  const std::array<float,2> input{clean(context->audio[0][frame]),clean(context->audio[1][frame])};
  const float drivePower=(input[0]*input[0]+input[1]*input[1])*.5f*p->inputGain*p->inputGain;
  p->rms=smooth(p->rms,drivePower,p->slowRelease);
  p->fast=smooth(p->fast,drivePower,p->attackAlpha);
  p->densityGain=smooth(p->densityGain,p->densityTarget,p->densitySmoothing);

  std::array<float,2> dry{},wet{},forecast{},protect{};
  const float amount=v[clip]*.01f;
  for(size_t c=0;c<2;++c){
   auto& channel=p->channels[c];
   dry[c]=channel.dry.tick(input[c],latency(p));
   inputPeak=std::max(inputPeak,channel.inputPeak.tick(dry[c]));
   const float coloured=channel.colour.tick(input[c]*p->inputGain*p->densityGain,amount,p->outputCeiling);
   wet[c]=channel.wet.tick(coloured,p->lookahead);
   const float peak=channel.limiterPeak.tick(coloured);
   forecast[c]=channel.anticipate.tick(peak,time,p->lookahead-detectorDelay+protectionRadius+1);
   const float delayed=channel.peakDelay.tick(peak,p->lookahead-detectorDelay-protectionRadius);
   protect[c]=channel.protect.tick(delayed,time,2*protectionRadius+1);
  }
  const float heldPeak=std::max(forecast[0],forecast[1]),localPeak=std::max(protect[0],protect[1]);
  const float limit=p->outputCeiling*reconstructionMargin,link=v[stereoLink]*.01f;
  const float active=1.f-v[bypass];
  for(size_t c=0;c<2;++c){
   auto& channel=p->channels[c];
   const float predicted=std::lerp(forecast[c],heldPeak,link);
   const float nearby=std::lerp(protect[c],localPeak,link);
   const float target=predicted>limit?limit/predicted:1.f;
   const float cap=nearby>limit?limit/nearby:1.f;
   const float program=std::lerp(1.f,.55f+channel.gain*.90f,v[adaptive]);
   const float coefficient=target<channel.gain?p->attackAlpha:p->releaseAlpha*program;
   channel.gain=std::min(smooth(channel.gain,target,coefficient),cap);
   const float limited=wet[c]*channel.gain;
   const float output=std::lerp(dry[c],limited,active);
   context->audio[c][frame]=output;
   outputPeak=std::max(outputPeak,channel.outputPeak.tick(output));
   minimumGain=std::min(minimumGain,std::lerp(1.f,channel.gain,active));
  }
  minimumDensity=std::min(minimumDensity,std::lerp(1.f,p->densityGain,active));
 }
 p->peaks.store(pack(decibels(inputPeak),decibels(outputPeak)),std::memory_order_relaxed);
 p->reduction.store(pack(-decibels(minimumGain),-decibels(minimumDensity)),std::memory_order_relaxed);
 return MLP_OK;
}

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
 write(0,0x3158414du);
 for(uint32_t i=0;i<count;++i)write(4+4*i,std::bit_cast<uint32_t>(p->targets[i].load(std::memory_order_relaxed)));
 return MLP_OK;
}
MlpResult MLP_CALL loadState(MlpInstance* p,const void* source,uint32_t bytes){
 if(!p||!source||bytes!=stateBytes)return MLP_ERROR_ARGUMENT;
 const auto* src=static_cast<const uint8_t*>(source);
 const auto read=[src](uint32_t offset){
  uint32_t word=0;for(uint32_t i=0;i<4;++i)word|=uint32_t(src[offset+i])<<(8*i);return word;
 };
 if(read(0)!=0x3158414du)return MLP_ERROR_STATE;
 std::array<float,count> state{};
 for(uint32_t i=0;i<count;++i){
  state[i]=std::bit_cast<float>(read(4+4*i));
  if(!std::isfinite(state[i])||state[i]<minimum[i]||state[i]>maximum[i]||
     (i>=adaptive&&std::round(state[i])!=state[i]))return MLP_ERROR_STATE;
 }
 for(uint32_t i=0;i<count;++i)p->targets[i].store(state[i],std::memory_order_relaxed);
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

extern "C" MLP_EXPORT uint64_t MLP_CALL masterlabpro_read_dynamics_v1(const MlpInstance* p,uint32_t field){
 if(!p)return 0;
 if(field==MLP_MAXIMIZER_PEAKS_FIELD)return p->peaks.load(std::memory_order_relaxed);
 if(field==MLP_MAXIMIZER_REDUCTION_FIELD)return p->reduction.load(std::memory_order_relaxed);
 return 0;
}
