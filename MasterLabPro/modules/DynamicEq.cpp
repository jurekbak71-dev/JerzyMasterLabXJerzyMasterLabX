#include "../sdk/masterlabpro_module_abi.h"
#include "../sdk/masterlabpro_dynamic_eq.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <new>

namespace {
constexpr uint32_t bandCount=MLP_DYNAMIC_EQ_BAND_COUNT;
constexpr uint32_t parametersPerBand=MLP_DYNAMIC_EQ_PARAMETERS_PER_BAND;
constexpr uint32_t parameterCount=MLP_DYNAMIC_EQ_PARAMETER_COUNT;
constexpr uint32_t controlPeriod=32;
constexpr std::array<double,bandCount> defaultFrequency{150.,2500.,7500.,100.,400.,1200.,4500.,11000.};
constexpr std::array<const char*,bandCount> names{"Band 01 Frequency","Band 02 Frequency","Band 03 Frequency","Band 04 Frequency","Band 05 Frequency","Band 06 Frequency","Band 07 Frequency","Band 08 Frequency"};
constexpr auto makeParameters(){
 std::array<MlpParameterDescriptor,parameterCount> result{};
 for(uint32_t band=0;band<bandCount;++band){
  const uint32_t first=band*parametersPerBand;
  const bool initiallyEnabled=band<3;
  const double threshold=band==2?-30.:-24.;
  const double attack=band==0?25.:band==1?10.:band==2?3.:15.;
  const double release=band==0?180.:band==1?120.:band==2?80.:160.;
  const double range=initiallyEnabled?-3.:0.;
  result[first]={sizeof(MlpParameterDescriptor),first+1,MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_LOGARITHMIC,0,
   names[band],"Hz",20.,20000.,defaultFrequency[band],defaultFrequency[band],0.,8.};
  result[first+1]={sizeof(MlpParameterDescriptor),first+2,MLP_PARAMETER_AUTOMATABLE,0,"Static Gain","dB",-12.,12.,0.,0.,0.,8.};
  result[first+2]={sizeof(MlpParameterDescriptor),first+3,MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_LOGARITHMIC,0,"Q","",.2,6.,1.,1.,0.,8.};
  result[first+3]={sizeof(MlpParameterDescriptor),first+4,MLP_PARAMETER_AUTOMATABLE,0,"Threshold","dBFS",-60.,0.,threshold,threshold,0.,8.};
  result[first+4]={sizeof(MlpParameterDescriptor),first+5,MLP_PARAMETER_AUTOMATABLE,0,"Dynamic Range","dB",-12.,12.,range,range,0.,8.};
  result[first+5]={sizeof(MlpParameterDescriptor),first+6,MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_LOGARITHMIC,0,"Attack","ms",.1,100.,attack,attack,0.,8.};
  result[first+6]={sizeof(MlpParameterDescriptor),first+7,MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_LOGARITHMIC,0,"Release","ms",10.,1000.,release,release,0.,8.};
  result[first+7]={sizeof(MlpParameterDescriptor),first+8,MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_INTEGER|MLP_PARAMETER_ENUM,0,"Enabled","",0.,1.,initiallyEnabled?1.:0.,initiallyEnabled?1.:0.,1.,8.};
 }
 return result;
}
constexpr auto parameters=makeParameters();
constexpr MlpModuleDescriptor descriptor{sizeof(MlpModuleDescriptor),MLP_ABI_MAJOR,MLP_ABI_MINOR,1,
 MLP_DYNAMIC_EQ_TYPE_HI,MLP_DYNAMIC_EQ_TYPE_LO,MLP_CAP_STATE|MLP_CAP_STEREO|MLP_CAP_CONCURRENT_STATE_READ,
 1,2,parameterCount,0,"Dynamic EQ","Eight-band dynamic bell equalizer ported from the original MasterLabX DSP","Equalizer",parameters.data()};
constexpr uint32_t stateBytes=4+4*parameterCount;
constexpr uint32_t stateMagic=0x31454451u;

struct Biquad {
 double b0=1.,b1=0.,b2=0.,a1=0.,a2=0.,z1=0.,z2=0.;
 void configure(double rate,double frequency,double gainDb,double q,bool notch)noexcept{
  constexpr double pi=3.1415926535897932384626433832795;
  frequency=std::clamp(std::isfinite(frequency)?frequency:1000.,20.,rate*.45);
  q=std::clamp(std::isfinite(q)?q:1.,.1,20.);
  gainDb=std::clamp(std::isfinite(gainDb)?gainDb:0.,-36.,36.);
  const double w=2.*pi*frequency/rate,c=std::cos(w),alpha=std::sin(w)/(2.*q),A=std::pow(10.,gainDb/40.);
  if(notch){const double a0=1.+alpha;b0=1./a0;b1=-2.*c/a0;b2=1./a0;a1=-2.*c/a0;a2=(1.-alpha)/a0;return;}
  const double a=alpha/A;b0=(1.+alpha*A)/(1.+a);b1=-2.*c/(1.+a);b2=(1.-alpha*A)/(1.+a);a1=b1;a2=(1.-a)/(1.+a);
 }
 float tick(float input)noexcept{const double output=b0*input+z1;z1=b1*input-a1*output+z2;z2=b2*input-a2*output;return std::isfinite(output)?float(std::clamp(output,-16.,16.)):0.f;}
 void clear()noexcept{z1=z2=0.;}
};
struct Envelope {
 float value=0.f;
 float tick(float sample,double rate,float attackMs,float releaseMs)noexcept{
  const float time=sample>value?attackMs:releaseMs;
  const float coefficient=float(std::exp(-1./(rate*std::max(.0001f,time*.001f))));
  value=coefficient*value+(1.f-coefficient)*sample;return value;
 }
};
struct Slew {float value=0.f,step=.001f;void prepare(double rate,float initial=0.f)noexcept{step=float(1.-std::exp(-1./(rate*.02)));value=initial;}float tick(float target)noexcept{value+=step*(target-value);return value;}};
float levelDb(float level)noexcept{return 20.f*std::log10(std::max(1.e-9f,level));}
float clean(float value)noexcept{return std::isfinite(value)?std::clamp(value,-16.f,16.f):0.f;}
}

struct MlpInstance {
 std::array<std::atomic<float>,parameterCount> targets{};
 std::array<Biquad,bandCount> detectorTargets{},filterTargets{};
 std::array<std::array<Biquad,bandCount>,2> detectors{},filters{};
 std::array<Envelope,bandCount> envelopes{};
 std::array<Slew,bandCount> blends{};
 std::array<float,bandCount> activity{};
 std::array<std::atomic<float>,bandCount> publishedActivity{};
 uint32_t controlPhase=0,maximumFrames=0,channels=0;
 double sampleRate=48000.;
};

namespace {
const MlpModuleDescriptor* MLP_CALL getDescriptor(){return &descriptor;}
void targetsFromDefaults(MlpInstance& instance)noexcept{for(uint32_t i=0;i<parameterCount;++i)instance.targets[i].store(float(parameters[i].default_value),std::memory_order_relaxed);}
MlpResult MLP_CALL create(MlpInstance** output){if(!output)return MLP_ERROR_ARGUMENT;*output=new(std::nothrow)MlpInstance;if(!*output)return MLP_ERROR_INTERNAL;targetsFromDefaults(**output);return MLP_OK;}
void MLP_CALL destroy(MlpInstance* instance){delete instance;}
void initializeCoefficients(MlpInstance& instance)noexcept{
 for(uint32_t band=0;band<bandCount;++band){const uint32_t first=band*parametersPerBand;const float frequency=instance.targets[first].load(std::memory_order_relaxed),q=instance.targets[first+2].load(std::memory_order_relaxed);instance.detectorTargets[band].configure(instance.sampleRate,frequency,0.f,q,true);instance.filterTargets[band].configure(instance.sampleRate,frequency,instance.targets[first+1].load(std::memory_order_relaxed),q,false);for(uint32_t channel=0;channel<2;++channel){instance.detectors[channel][band]=instance.detectorTargets[band];instance.filters[channel][band]=instance.filterTargets[band];}instance.blends[band].prepare(instance.sampleRate,instance.targets[first+7].load(std::memory_order_relaxed));}
}
void MLP_CALL reset(MlpInstance* instance){if(!instance)return;instance->envelopes={};instance->activity={};instance->controlPhase=0;for(auto& channel:instance->detectors)for(auto& filter:channel)filter.clear();for(auto& channel:instance->filters)for(auto& filter:channel)filter.clear();initializeCoefficients(*instance);for(auto& x:instance->publishedActivity)x.store(0.f,std::memory_order_relaxed);}
MlpResult MLP_CALL prepare(MlpInstance* instance,double rate,uint32_t frames,uint32_t channels){if(!instance||!std::isfinite(rate)||rate<8000.||rate>768000.||!frames||frames>2048||!channels||channels>2)return MLP_ERROR_ARGUMENT;instance->sampleRate=rate;instance->maximumFrames=frames;instance->channels=channels;reset(instance);return MLP_OK;}
MlpResult MLP_CALL setParameter(MlpInstance* instance,uint32_t id,double value){if(!instance||!std::isfinite(value)||!id||id>parameterCount)return MLP_ERROR_ARGUMENT;const auto& parameter=parameters[id-1];const double normalized=(parameter.flags&MLP_PARAMETER_INTEGER)?std::round(value):value;instance->targets[id-1].store(float(std::clamp(normalized,parameter.minimum,parameter.maximum)),std::memory_order_relaxed);return MLP_OK;}
MlpResult MLP_CALL getParameter(const MlpInstance* instance,uint32_t id,double* value){if(!instance||!value||!id||id>parameterCount)return MLP_ERROR_ARGUMENT;*value=instance->targets[id-1].load(std::memory_order_relaxed);return MLP_OK;}

MlpResult MLP_CALL process(MlpInstance* instance,const MlpProcessContext* context){
 if(!instance||!context||context->struct_size<sizeof(*context)||!context->audio||!context->audio[0]||!context->channels||context->channels>instance->channels||context->frames>instance->maximumFrames||(context->channels==2&&(!context->audio[1]||context->audio[0]==context->audio[1])))return MLP_ERROR_ARGUMENT;
 std::array<float,parameterCount> target{};for(uint32_t i=0;i<parameterCount;++i)target[i]=instance->targets[i].load(std::memory_order_relaxed);
 const float coefficient=float(1.-std::exp(-1./(instance->sampleRate*.005)));
 for(uint32_t sample=0;sample<context->frames;++sample){
  if(instance->controlPhase==0){for(uint32_t band=0;band<bandCount;++band){const uint32_t first=band*parametersPerBand;const float frequency=target[first],gain=target[first+1],q=target[first+2],threshold=target[first+3],range=target[first+4];instance->detectorTargets[band].configure(instance->sampleRate,frequency,0.,q,true);const float amount=std::clamp((levelDb(instance->envelopes[band].value)-threshold)/12.f,0.f,1.f);instance->filterTargets[band].configure(instance->sampleRate,frequency,std::clamp(gain+range*amount,-24.f,24.f),q,false);}}
  instance->controlPhase=(instance->controlPhase+1)%controlPeriod;
  const float left=clean(context->audio[0][sample]),right=context->channels==2?clean(context->audio[1][sample]):left;
  float wetLeft=left,wetRight=right;
  for(uint32_t band=0;band<bandCount;++band){const uint32_t first=band*parametersPerBand;const bool enabled=target[first+7]>.5f;if(!enabled&&instance->blends[band].value<1.e-6f){instance->activity[band]=0.f;instance->publishedActivity[band].store(0.f,std::memory_order_relaxed);continue;}
   for(uint32_t channel=0;channel<2;++channel){auto& detector=instance->detectors[channel][band];const auto& detectorTarget=instance->detectorTargets[band];detector.b0+=coefficient*(detectorTarget.b0-detector.b0);detector.b1+=coefficient*(detectorTarget.b1-detector.b1);detector.b2+=coefficient*(detectorTarget.b2-detector.b2);detector.a1+=coefficient*(detectorTarget.a1-detector.a1);detector.a2+=coefficient*(detectorTarget.a2-detector.a2);}
   const float detectorLeft=left-instance->detectors[0][band].tick(left),detectorRight=right-instance->detectors[1][band].tick(right);
   const float detected=instance->envelopes[band].tick(std::max(std::abs(detectorLeft),std::abs(detectorRight)),instance->sampleRate,target[first+5],target[first+6]);
   const float amount=std::clamp((levelDb(detected)-target[first+3])/12.f,0.f,1.f);
   const float blend=instance->blends[band].tick(enabled?1.f:0.f);instance->activity[band]=target[first+4]*amount*blend;instance->publishedActivity[band].store(instance->activity[band],std::memory_order_relaxed);
   for(uint32_t channel=0;channel<2;++channel){auto& filter=instance->filters[channel][band];const auto& filterTarget=instance->filterTargets[band];filter.b0+=coefficient*(filterTarget.b0-filter.b0);filter.b1+=coefficient*(filterTarget.b1-filter.b1);filter.b2+=coefficient*(filterTarget.b2-filter.b2);filter.a1+=coefficient*(filterTarget.a1-filter.a1);filter.a2+=coefficient*(filterTarget.a2-filter.a2);}
   const float filteredLeft=instance->filters[0][band].tick(wetLeft),filteredRight=instance->filters[1][band].tick(wetRight);wetLeft+=blend*(filteredLeft-wetLeft);wetRight+=blend*(filteredRight-wetRight);
  }
  context->audio[0][sample]=clean(wetLeft);
  if(context->channels==2)context->audio[1][sample]=clean(wetRight);
 }
 return MLP_OK;
}
uint32_t MLP_CALL latency(const MlpInstance*){return 0;}
MlpResult MLP_CALL stateSize(const MlpInstance* instance,uint32_t* size){if(!instance||!size)return MLP_ERROR_ARGUMENT;*size=stateBytes;return MLP_OK;}
MlpResult MLP_CALL saveState(const MlpInstance* instance,void* destination,uint32_t capacity,uint32_t* written){if(!instance||!written)return MLP_ERROR_ARGUMENT;*written=stateBytes;if(!destination||capacity<stateBytes)return MLP_ERROR_CAPACITY;auto* output=static_cast<uint8_t*>(destination);const auto write=[&](uint32_t offset,uint32_t value){for(uint32_t byte=0;byte<4;++byte)output[offset+byte]=uint8_t(value>>(byte*8));};write(0,stateMagic);for(uint32_t i=0;i<parameterCount;++i)write(4+4*i,std::bit_cast<uint32_t>(instance->targets[i].load(std::memory_order_relaxed)));return MLP_OK;}
MlpResult MLP_CALL loadState(MlpInstance* instance,const void* source,uint32_t bytes){if(!instance||!source||bytes!=stateBytes)return MLP_ERROR_ARGUMENT;const auto* input=static_cast<const uint8_t*>(source);const auto read=[&](uint32_t offset){uint32_t value=0;for(uint32_t byte=0;byte<4;++byte)value|=uint32_t(input[offset+byte])<<(byte*8);return value;};if(read(0)!=stateMagic)return MLP_ERROR_STATE;std::array<float,parameterCount> values{};for(uint32_t i=0;i<parameterCount;++i){values[i]=std::bit_cast<float>(read(4+4*i));const auto& parameter=parameters[i];if(!std::isfinite(values[i])||values[i]<parameter.minimum||values[i]>parameter.maximum||((parameter.flags&MLP_PARAMETER_INTEGER)&&std::round(values[i])!=values[i]))return MLP_ERROR_STATE;}for(uint32_t i=0;i<parameterCount;++i)instance->targets[i].store(values[i],std::memory_order_relaxed);return MLP_OK;}
}

extern "C" MLP_EXPORT MlpResult MLP_CALL masterlabpro_get_module_api(uint32_t major,uint32_t minor,MlpModuleApi* api){if(!api||api->struct_size<sizeof(MlpModuleApi))return MLP_ERROR_ARGUMENT;if(major!=MLP_ABI_MAJOR||minor>MLP_ABI_MINOR)return MLP_ERROR_ABI;*api={sizeof(MlpModuleApi),MLP_ABI_MAJOR,MLP_ABI_MINOR,0,getDescriptor,create,destroy,prepare,reset,process,setParameter,getParameter,latency,stateSize,saveState,loadState};return MLP_OK;}
extern "C" MLP_EXPORT float MLP_CALL masterlabpro_read_dynamic_eq_v1(const MlpInstance* instance,uint32_t band){if(!instance||band>=bandCount)return 0.f;return instance->publishedActivity[band].load(std::memory_order_relaxed);}
