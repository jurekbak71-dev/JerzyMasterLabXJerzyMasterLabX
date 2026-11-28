#include "../sdk/masterlabpro_module_abi.h"
#include "../sdk/masterlabpro_spectral_eq.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <new>

namespace {
constexpr uint32_t bandCount=MLP_SPECTRAL_EQ_BAND_COUNT;
constexpr uint32_t parameterCount=MLP_SPECTRAL_EQ_RELEASE_PARAMETER;
constexpr uint32_t modeIndex=MLP_SPECTRAL_EQ_MODE_PARAMETER-1;
constexpr uint32_t dynamicIndex=MLP_SPECTRAL_EQ_DYNAMIC_AMOUNT_PARAMETER-1;
constexpr uint32_t thresholdIndex=MLP_SPECTRAL_EQ_DYNAMIC_THRESHOLD_PARAMETER-1;
constexpr uint32_t attackIndex=MLP_SPECTRAL_EQ_ATTACK_PARAMETER-1;
constexpr uint32_t releaseIndex=MLP_SPECTRAL_EQ_RELEASE_PARAMETER-1;

constexpr std::array<double,bandCount> defaultFrequencies{
 25.,40.,63.,100.,160.,250.,400.,630.,1000.,1600.,2500.,4000.,6300.,10000.,14000.,18000.
};
constexpr std::array<const char*,bandCount> frequencyNames{
 "Band 01 Frequency","Band 02 Frequency","Band 03 Frequency","Band 04 Frequency",
 "Band 05 Frequency","Band 06 Frequency","Band 07 Frequency","Band 08 Frequency",
 "Band 09 Frequency","Band 10 Frequency","Band 11 Frequency","Band 12 Frequency",
 "Band 13 Frequency","Band 14 Frequency","Band 15 Frequency","Band 16 Frequency"
};
constexpr std::array<const char*,bandCount> gainNames{
 "Band 01 Gain","Band 02 Gain","Band 03 Gain","Band 04 Gain","Band 05 Gain","Band 06 Gain",
 "Band 07 Gain","Band 08 Gain","Band 09 Gain","Band 10 Gain","Band 11 Gain","Band 12 Gain",
 "Band 13 Gain","Band 14 Gain","Band 15 Gain","Band 16 Gain"
};
constexpr std::array<const char*,bandCount> qNames{
 "Band 01 Q","Band 02 Q","Band 03 Q","Band 04 Q","Band 05 Q","Band 06 Q",
 "Band 07 Q","Band 08 Q","Band 09 Q","Band 10 Q","Band 11 Q","Band 12 Q",
 "Band 13 Q","Band 14 Q","Band 15 Q","Band 16 Q"
};

constexpr auto makeParameters(){
 std::array<MlpParameterDescriptor,parameterCount> result{};
 for(uint32_t band=0;band<bandCount;++band){
  const uint32_t first=band*3;
  result[first]={sizeof(MlpParameterDescriptor),first+1,MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_LOGARITHMIC,0,
   frequencyNames[band],"Hz",20.,20000.,defaultFrequencies[band],defaultFrequencies[band],0.,8.};
  result[first+1]={sizeof(MlpParameterDescriptor),first+2,MLP_PARAMETER_AUTOMATABLE,0,
   gainNames[band],"dB",-18.,18.,0.,0.,0.,8.};
  result[first+2]={sizeof(MlpParameterDescriptor),first+3,MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_LOGARITHMIC,0,
   qNames[band],"",.1,12.,.7071067811865476,.7071067811865476,0.,8.};
 }
 result[modeIndex]={sizeof(MlpParameterDescriptor),MLP_SPECTRAL_EQ_MODE_PARAMETER,
  MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_INTEGER|MLP_PARAMETER_ENUM,0,"Channel Mode","",0.,2.,0.,0.,1.,10.};
 result[dynamicIndex]={sizeof(MlpParameterDescriptor),MLP_SPECTRAL_EQ_DYNAMIC_AMOUNT_PARAMETER,
  MLP_PARAMETER_AUTOMATABLE,0,"Dynamic Amount","%",0.,100.,0.,0.,0.,10.};
 result[thresholdIndex]={sizeof(MlpParameterDescriptor),MLP_SPECTRAL_EQ_DYNAMIC_THRESHOLD_PARAMETER,
  MLP_PARAMETER_AUTOMATABLE,0,"Dynamic Threshold","dB",-60.,0.,-18.,-18.,0.,10.};
 result[attackIndex]={sizeof(MlpParameterDescriptor),MLP_SPECTRAL_EQ_ATTACK_PARAMETER,
  MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_LOGARITHMIC,0,"Dynamic Attack","ms",.1,100.,10.,10.,0.,10.};
 result[releaseIndex]={sizeof(MlpParameterDescriptor),MLP_SPECTRAL_EQ_RELEASE_PARAMETER,
  MLP_PARAMETER_AUTOMATABLE|MLP_PARAMETER_LOGARITHMIC,0,"Dynamic Release","ms",10.,1000.,150.,150.,0.,10.};
 return result;
}
constexpr auto parameters=makeParameters();
constexpr MlpModuleDescriptor descriptor{
 sizeof(MlpModuleDescriptor),MLP_ABI_MAJOR,MLP_ABI_MINOR,1,
 MLP_SPECTRAL_EQ_TYPE_HI,MLP_SPECTRAL_EQ_TYPE_LO,
 MLP_CAP_STATE|MLP_CAP_STEREO|MLP_CAP_CONCURRENT_STATE_READ,
 1,2,parameterCount,0,"Spectral EQ","Sixteen-band minimum-phase parametric equalizer with M/S routing and dynamic gain","Equalizer",parameters.data()
};
constexpr uint32_t stateBytes=4+4*parameterCount;
constexpr double pi=3.1415926535897932384626433832795;

float clean(float value) noexcept {
 return std::isfinite(value)?std::clamp(value,-16.f,16.f):0.f;
}

struct Biquad {
 double b0=1.,b1=0.,b2=0.,a1=0.,a2=0.,z1=0.,z2=0.;
 void setPeak(double rate,double frequency,double gainDb,double q) noexcept {
  const double hz=std::clamp(frequency,20.,std::min(20000.,rate*.45));
  const double quality=std::clamp(q,.1,12.);
  const double amplitude=std::pow(10.,std::clamp(gainDb,-18.,18.)/40.);
  const double omega=2.*pi*hz/rate,cosine=std::cos(omega),alpha=std::sin(omega)/(2.*quality);
  const double scale=1.+alpha/amplitude;
  b0=(1.+alpha*amplitude)/scale;
  b1=(-2.*cosine)/scale;
  b2=(1.-alpha*amplitude)/scale;
  a1=b1;
  a2=(1.-alpha/amplitude)/scale;
 }
 float process(float input) noexcept {
  const double output=b0*input+z1;
  z1=b1*input-a1*output+z2;
  z2=b2*input-a2*output;
  return std::isfinite(output)?float(std::clamp(output,-16.,16.)):0.f;
 }
 void clear() noexcept {z1=z2=0.;}
};

struct Detector {
 double b0=0.,b1=0.,b2=0.,a1=0.,a2=0.,z1=0.,z2=0.;
 float envelope=0.f;
 void configure(double rate,double frequency,double q) noexcept {
  const double hz=std::clamp(frequency,20.,std::min(20000.,rate*.45));
  const double omega=2.*pi*hz/rate,cosine=std::cos(omega),alpha=std::sin(omega)/(2.*std::clamp(q,.1,12.));
  const double scale=1.+alpha;
  b0=alpha/scale;b1=0.;b2=-alpha/scale;a1=(-2.*cosine)/scale;a2=(1.-alpha)/scale;
 }
 float process(float input,float attack,float release) noexcept {
  const double band=b0*input+z1;
  z1=b1*input-a1*band+z2;z2=b2*input-a2*band;
  const float magnitude=float(std::min(16.,std::abs(band)));
  const float smoothing=magnitude>envelope?attack:release;
  envelope+=smoothing*(magnitude-envelope);
  return envelope;
 }
 void clear() noexcept {z1=z2=0.;envelope=0.f;}
};
}

struct MlpInstance {
 std::array<std::atomic<float>,parameterCount> targets{};
 std::array<float,parameterCount> values{};
 // 0=stereo L/R, 1=Mid, 2=Side. Parallel states are kept warm for click-free mode changes.
 std::array<std::array<std::array<Biquad,bandCount>,2>,3> filters{};
 std::array<std::array<std::array<Detector,bandCount>,2>,3> detectors{};
 std::array<float,3> modeMix{1.f,0.f,0.f};
 std::array<float,3> modeTarget{1.f,0.f,0.f};
 double sampleRate=48000.;
 float parameterSmoothing=0.f,modeSmoothing=0.f;
 uint32_t maximumFrames=0,channels=0;
 MlpInstance() noexcept {
  for(uint32_t i=0;i<parameterCount;++i)targets[i].store(float(parameters[i].default_value),std::memory_order_relaxed);
  for(uint32_t mode=0;mode<3;++mode)for(uint32_t band=0;band<bandCount;++band){
   const auto frequency=defaultFrequencies[band];
   for(uint32_t channel=0;channel<2;++channel){
    filters[mode][channel][band].setPeak(sampleRate,frequency,0.,.7071067811865476);
    detectors[mode][channel][band].configure(sampleRate,frequency,.7071067811865476);
   }
  }
  for(uint32_t i=0;i<bandCount;++i){values[i*3]=float(defaultFrequencies[i]);values[i*3+1]=0.f;values[i*3+2]=.70710678f;}
  values[modeIndex]=0.f;values[dynamicIndex]=0.f;values[thresholdIndex]=-18.f;values[attackIndex]=10.f;values[releaseIndex]=150.f;
 }
};

namespace {
const MlpModuleDescriptor* MLP_CALL getDescriptor(){return &descriptor;}
MlpResult MLP_CALL create(MlpInstance** instance){
 if(!instance)return MLP_ERROR_ARGUMENT;
 *instance=new(std::nothrow)MlpInstance;
 return *instance?MLP_OK:MLP_ERROR_INTERNAL;
}
void MLP_CALL destroy(MlpInstance* instance){delete instance;}
void clearRuntime(MlpInstance& instance) noexcept {
 for(auto& mode:instance.filters)for(auto& channel:mode)for(auto& filter:channel)filter.clear();
 for(auto& mode:instance.detectors)for(auto& channel:mode)for(auto& detector:channel)detector.clear();
 instance.modeMix={};instance.modeTarget={};
 const auto mode=uint32_t(std::clamp(std::lround(instance.targets[modeIndex].load(std::memory_order_relaxed)),0l,2l));
 instance.modeMix[mode]=1.f;instance.modeTarget[mode]=1.f;
 for(uint32_t i=0;i<parameterCount;++i)instance.values[i]=instance.targets[i].load(std::memory_order_relaxed);
}
void MLP_CALL reset(MlpInstance* instance){if(instance)clearRuntime(*instance);}

MlpResult MLP_CALL prepare(MlpInstance* instance,double rate,uint32_t frames,uint32_t channels){
 if(!instance||!std::isfinite(rate)||rate<8000.||rate>768000.||!frames||frames>2048||!channels||channels>2)return MLP_ERROR_ARGUMENT;
 instance->sampleRate=rate;instance->maximumFrames=frames;instance->channels=channels;
 instance->parameterSmoothing=float(-std::expm1(-1./(rate*.008)));
 instance->modeSmoothing=float(-std::expm1(-1./(rate*.01)));
 for(uint32_t mode=0;mode<3;++mode)for(uint32_t band=0;band<bandCount;++band){
  const auto index=band*3;const float frequency=instance->targets[index].load(std::memory_order_relaxed);
  const float q=instance->targets[index+2].load(std::memory_order_relaxed);
  for(uint32_t channel=0;channel<2;++channel)instance->filters[mode][channel][band].setPeak(rate,frequency,0.,q);
  for(uint32_t channel=0;channel<2;++channel)instance->detectors[mode][channel][band].configure(rate,frequency,q);
 }
 clearRuntime(*instance);
 return MLP_OK;
}

MlpResult MLP_CALL setParameter(MlpInstance* instance,uint32_t id,double value){
 if(!instance||!std::isfinite(value)||id==0||id>parameterCount)return MLP_ERROR_ARGUMENT;
 const auto& parameter=parameters[id-1];
 const double rounded=(parameter.flags&MLP_PARAMETER_INTEGER)?std::round(value):value;
 instance->targets[id-1].store(float(std::clamp(rounded,parameter.minimum,parameter.maximum)),std::memory_order_relaxed);
 return MLP_OK;
}
MlpResult MLP_CALL getParameter(const MlpInstance* instance,uint32_t id,double* value){
 if(!instance||!value||id==0||id>parameterCount)return MLP_ERROR_ARGUMENT;
 *value=instance->targets[id-1].load(std::memory_order_relaxed);
 return MLP_OK;
}

float runChain(MlpInstance& instance,uint32_t mode,uint32_t channel,float input,uint32_t bandCountLocal=bandCount) noexcept {
 for(uint32_t band=0;band<bandCountLocal;++band)input=instance.filters[mode][channel][band].process(input);
 return input;
}

MlpResult MLP_CALL process(MlpInstance* instance,const MlpProcessContext* context){
 if(!instance||!context||context->struct_size<sizeof(*context)||!context->audio||!context->audio[0]||
    !context->channels||context->channels>instance->channels||context->frames>instance->maximumFrames||
    (context->channels==2&&(!context->audio[1]||context->audio[0]==context->audio[1])))return MLP_ERROR_ARGUMENT;
 std::array<float,parameterCount> target{};
 for(uint32_t i=0;i<parameterCount;++i)target[i]=instance->targets[i].load(std::memory_order_relaxed);
 const auto requestedMode=uint32_t(std::clamp(std::lround(target[modeIndex]),0l,2l));
 instance->modeTarget={};instance->modeTarget[requestedMode]=1.f;
 const float dynamicAmount=target[dynamicIndex]*.01f;
 const float threshold=target[thresholdIndex];
 const float attack=float(-std::expm1(-1./(instance->sampleRate*target[attackIndex]*.001)));
 const float release=float(-std::expm1(-1./(instance->sampleRate*target[releaseIndex]*.001)));
 for(uint32_t sample=0;sample<context->frames;++sample){
  for(uint32_t i=0;i<parameterCount;++i){
   const float next=std::lerp(instance->values[i],target[i],instance->parameterSmoothing);
   instance->values[i]=(next==instance->values[i]||std::abs(next-target[i])<1e-6f*std::max(1.f,std::abs(target[i])))?target[i]:next;
  }
  for(uint32_t mode=0;mode<3;++mode)instance->modeMix[mode]+=instance->modeSmoothing*(instance->modeTarget[mode]-instance->modeMix[mode]);
  const float left=clean(context->audio[0][sample]);
  const float right=context->channels==2?clean(context->audio[1][sample]):left;
  const float mid=(left+right)*.5f,side=(left-right)*.5f;
  float filtered[3][2]{};
  // Detector state runs at the audio rate; only coefficient updates are decimated.
  const bool refreshCoefficients=(sample&7u)==0u;
  for(uint32_t mode=0;mode<3;++mode)for(uint32_t band=0;band<bandCount;++band){
   const uint32_t index=band*3;
   if(refreshCoefficients)for(uint32_t channel=0;channel<2;++channel)
    instance->detectors[mode][channel][band].configure(instance->sampleRate,instance->values[index],instance->values[index+2]);
   const float modeLeft=mode==0?left:(mode==1?mid:side);
   const float modeRight=mode==0?right:modeLeft;
   const float envelopeLeft=instance->detectors[mode][0][band].process(modeLeft,attack,release);
   const float envelopeRight=instance->detectors[mode][1][band].process(modeRight,attack,release);
   if(refreshCoefficients){
    const float envelope=std::max(envelopeLeft,envelopeRight);
    const float level=20.f*std::log10(std::max(envelope,1e-8f));
    const float over=std::clamp((level-threshold)/18.f,0.f,1.f);
    const float baseGain=instance->values[index+1];
    const float dynamicGain=baseGain*(1.f-dynamicAmount*over);
    for(uint32_t channel=0;channel<(mode==0?2u:1u);++channel)
     instance->filters[mode][channel][band].setPeak(instance->sampleRate,instance->values[index],dynamicGain,instance->values[index+2]);
   }
  }
  filtered[0][0]=runChain(*instance,0,0,left);
  filtered[0][1]=runChain(*instance,0,1,right);
  const float filteredMid=runChain(*instance,1,0,mid);
  const float filteredSide=runChain(*instance,2,0,side);
  const float output[3][2]{{filtered[0][0],filtered[0][1]},
   {filteredMid+side,filteredMid-side},{mid+filteredSide,mid-filteredSide}};
  float outLeft=0.f,outRight=0.f;
  for(uint32_t mode=0;mode<3;++mode){outLeft+=instance->modeMix[mode]*output[mode][0];outRight+=instance->modeMix[mode]*output[mode][1];}
  context->audio[0][sample]=clean(outLeft);
  if(context->channels==2)context->audio[1][sample]=clean(outRight);
 }
 return MLP_OK;
}

uint32_t MLP_CALL getLatency(const MlpInstance*){return 0;}
MlpResult MLP_CALL stateSize(const MlpInstance* instance,uint32_t* size){
 if(!instance||!size)return MLP_ERROR_ARGUMENT;
 *size=stateBytes;
 return MLP_OK;
}
MlpResult MLP_CALL saveState(const MlpInstance* instance,void* destination,uint32_t capacity,uint32_t* written){
 if(!instance||!written)return MLP_ERROR_ARGUMENT;
 *written=stateBytes;if(!destination||capacity<stateBytes)return MLP_ERROR_CAPACITY;
 auto* output=static_cast<uint8_t*>(destination);
 const auto write=[&](uint32_t offset,uint32_t value){for(uint32_t byte=0;byte<4;++byte)output[offset+byte]=uint8_t(value>>(byte*8));};
 write(0,0x31514553u);
 for(uint32_t i=0;i<parameterCount;++i)write(4+4*i,std::bit_cast<uint32_t>(instance->targets[i].load(std::memory_order_relaxed)));
 return MLP_OK;
}
MlpResult MLP_CALL loadState(MlpInstance* instance,const void* source,uint32_t bytes){
 if(!instance||!source||bytes!=stateBytes)return MLP_ERROR_ARGUMENT;
 const auto* input=static_cast<const uint8_t*>(source);
 const auto read=[&](uint32_t offset){uint32_t value=0;for(uint32_t byte=0;byte<4;++byte)value|=uint32_t(input[offset+byte])<<(byte*8);return value;};
 if(read(0)!=0x31514553u)return MLP_ERROR_STATE;
 std::array<float,parameterCount> values{};
 for(uint32_t i=0;i<parameterCount;++i){
  values[i]=std::bit_cast<float>(read(4+4*i));
  if(!std::isfinite(values[i])||values[i]<parameters[i].minimum||values[i]>parameters[i].maximum)return MLP_ERROR_STATE;
  if((parameters[i].flags&MLP_PARAMETER_INTEGER)&&std::round(values[i])!=values[i])return MLP_ERROR_STATE;
 }
 for(uint32_t i=0;i<parameterCount;++i)instance->targets[i].store(values[i],std::memory_order_relaxed);
 return MLP_OK;
}
}

extern "C" MLP_EXPORT MlpResult MLP_CALL masterlabpro_get_module_api(uint32_t major,uint32_t minor,MlpModuleApi* api){
 if(!api||api->struct_size<sizeof(MlpModuleApi))return MLP_ERROR_ARGUMENT;
 if(major!=MLP_ABI_MAJOR||minor>MLP_ABI_MINOR)return MLP_ERROR_ABI;
 *api={sizeof(MlpModuleApi),MLP_ABI_MAJOR,MLP_ABI_MINOR,0,getDescriptor,create,destroy,prepare,reset,process,
  setParameter,getParameter,getLatency,stateSize,saveState,loadState};
 return MLP_OK;
}
