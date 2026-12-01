#include "../sdk/masterlabpro_sound_exciter.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <new>
#include <numbers>

namespace {
constexpr uint32_t count=MLP_SOUND_EXCITER_PARAMETER_COUNT;
enum Parameter : uint32_t { low, mid, high, bus, drive, tone, bias, mix, output, character, autoGain, bypass };
enum Character : uint32_t { tape, tube, transformer, fet, digital, characterCount };
constexpr uint32_t oversampling=4, firLength=129, latencySamples=(firLength-1)/oversampling;
constexpr size_t phaseLength=(firLength+oversampling-1)/oversampling;
constexpr uint32_t stateBytes=4+4*count;
constexpr std::array<double,count> minimum{0.,0.,0.,0.,0.,2500.,0.,0.,-12.,0.,0.,0.};
constexpr std::array<double,count> maximum{100.,100.,100.,100.,24.,20000.,100.,100.,6.,4.,1.,1.};
constexpr std::array<double,count> initial{0.,0.,0.,0.,9.,16000.,20.,100.,0.,0.,1.,0.};
constexpr std::array<const char*,count> names{"Low","Mid","High","Bus","Drive","Tone","Bias","Mix","Output","Character","Auto Gain","Bypass"};
constexpr std::array<const char*,count> units{"%","%","%","%","dB","Hz","%","%","dB","","",""};

constexpr auto makeParameters(){
 std::array<MlpParameterDescriptor,count> out{};
 for(uint32_t i=0;i<count;++i){
  uint32_t flags=MLP_PARAMETER_AUTOMATABLE;
  if(i==tone)flags|=MLP_PARAMETER_LOGARITHMIC;
  if(i>=character)flags|=MLP_PARAMETER_INTEGER|MLP_PARAMETER_ENUM;
  out[i]={sizeof(MlpParameterDescriptor),i+1,flags,0,names[i],units[i],minimum[i],maximum[i],
          initial[i],initial[i],i>=character?1.:0.,20.};
 }
 return out;
}
constexpr auto parameters=makeParameters();
constexpr MlpModuleDescriptor descriptor{
 sizeof(MlpModuleDescriptor),MLP_ABI_MAJOR,MLP_ABI_MINOR,1,
 MLP_SOUND_EXCITER_TYPE_HI,MLP_SOUND_EXCITER_TYPE_LO,
 MLP_CAP_STATE|MLP_CAP_STEREO|MLP_CAP_NONLINEAR|MLP_CAP_CONCURRENT_STATE_READ,
 2,2,count,0,"Sound Exciter","4x oversampled stereo-linked multiband harmonic exciter","Colour",parameters.data()
};
static_assert(sizeof(float)==4&&std::atomic<float>::is_always_lock_free);

float alpha(double rate,double seconds) noexcept {return float(-std::expm1(-1./(rate*seconds)));}
float lowPass(double rate,double hz) noexcept {return alpha(rate,1./(2.*std::numbers::pi*hz));}
float clean(float value) noexcept {return std::isfinite(value)?std::clamp(value,-64.f,64.f):0.f;}
float follow(float previous,float next,float amount) noexcept {
 const float state=previous+amount*(next-previous);
 return std::abs(state)>1.e-25f?state:0.f;
}

template <size_t length> struct History {
 std::array<float,length*2> samples{};
 size_t index=0;
 void push(float sample) noexcept {
  index=index==0?length-1:index-1;
  samples[index]=samples[index+length]=sample;
 }
 const float* ordered() const noexcept {return samples.data()+index;}
};

const auto& kernel() {
 static const auto coefficients=[]{
  std::array<float,firLength> result{};
  constexpr int centre=int((firLength-1)/2);
  constexpr double cutoff=.1125; // 90% of the base-rate Nyquist frequency
  double sum=0.;
  for(int i=0;i<int(firLength);++i){
   const int offset=i-centre;
   const double angle=2.*std::numbers::pi*i/(firLength-1);
   const double window=.42-.5*std::cos(angle)+.08*std::cos(angle*2.);
   const double sinc=offset==0?2.*cutoff:std::sin(2.*std::numbers::pi*cutoff*offset)/(std::numbers::pi*offset);
   result[size_t(i)]=float(window*sinc);sum+=window*sinc;
  }
  for(auto& coefficient:result)coefficient/=float(sum);
  return result;
 }();
 return coefficients;
}

const auto& phases() {
 static const auto coefficients=[]{
  std::array<std::array<float,phaseLength>,oversampling> result{};
  for(uint32_t i=0;i<firLength;++i)result[i%oversampling][i/oversampling]=oversampling*kernel()[i];
  return result;
 }();
 return coefficients;
}

template <size_t length> float convolve(const float* history,const std::array<float,length>& coefficients) noexcept {
 float sum=0.f;
 for(size_t i=0;i<length;++i)sum+=history[i]*coefficients[i];
 return sum;
}

struct Channel {
 History<phaseLength> input;
 History<firLength> harmonic;
 std::array<float,latencySamples> dry{};
 std::array<float,2> lowPassState{},highPassState{};
 float dc=0.f,colour=0.f;

 std::array<float,3> split(float value,float lowAlpha,float highAlpha) noexcept {
  lowPassState[0]=follow(lowPassState[0],value,lowAlpha);
  lowPassState[1]=follow(lowPassState[1],lowPassState[0],lowAlpha);
  highPassState[0]=follow(highPassState[0],value,highAlpha);
  highPassState[1]=follow(highPassState[1],highPassState[0],highAlpha);
  return {lowPassState[1],highPassState[1]-lowPassState[1],value-highPassState[1]};
 }
};

float shape(uint32_t voice,float x) noexcept {
 switch(voice){
  case tape: case tube: return std::tanh(x);
  case transformer: return x/std::sqrt(1.f+x*x);
  case fet: return std::atan(x);
  default: return x/std::sqrt(std::sqrt(1.f+x*x*x*x));
 }
}
float slopeAt(uint32_t voice,float x,float offset) noexcept {
 switch(voice){
  case tape: case tube: return 1.f-offset*offset;
  case transformer: return 1.f/((1.f+x*x)*std::sqrt(1.f+x*x));
  case fet: return 1.f/(1.f+x*x);
  default: {
   const float squared=x*x, magnitude=1.f+squared*squared;
   return 1.f/(magnitude*std::sqrt(std::sqrt(magnitude)));
  }
 }
}
struct Transfer {float gain=1.f,bias=0.f,offset=0.f,slope=1.f;};
} // namespace

struct MlpInstance {
 std::array<std::atomic<float>,count> targets{};
 std::array<float,count> values{};
 std::array<Channel,2> channels{};
 std::array<Transfer,characterCount> transfers{};
 std::array<float,characterCount> weights{};
 std::array<float,4> levels{};
 float smoothing=0.f,attack=0.f,release=0.f,dcAlpha=0.f,lowAlpha=0.f,highAlpha=0.f;
 float toneAlpha=0.f,powerAlpha=0.f,makeupAlpha=0.f,trim=1.f;
 float inputPower=0.f,wetPower=0.f,makeup=1.f;
 std::array<float,4> lastControl{-1.f,-1.f,-1.f,100.f};
 double rate=48000.;
 uint32_t maxFrames=0,clock=0,dryIndex=0;
 MlpInstance() noexcept {
  for(uint32_t i=0;i<count;++i)targets[i].store(float(initial[i]),std::memory_order_relaxed);
 }
};

namespace {
void updateControls(MlpInstance& p) noexcept {
 const auto& v=p.values;
 if(v[drive]!=p.lastControl[0]||v[bias]!=p.lastControl[1]){
  const float gain=std::pow(10.f,v[drive]*.05f),amount=v[bias]*.01f;
  const std::array<float,characterCount> gains{gain,gain*1.17f,gain*.79f,gain*1.35f,gain*1.04f};
  const std::array<float,characterCount> offsets{.035f+.075f*v[drive]/24.f+.30f*amount,
     .10f+.36f*amount,.015f+.10f*amount,-.10f-.32f*amount,.18f*amount};
  for(uint32_t k=0;k<characterCount;++k){
   const float offset=shape(k,offsets[k]);
   p.transfers[k]={gains[k],offsets[k],offset,slopeAt(k,offsets[k],offset)};
  }
  p.lastControl[0]=v[drive];p.lastControl[1]=v[bias];
 }
 if(v[tone]!=p.lastControl[2]){
  p.toneAlpha=lowPass(p.rate*oversampling,std::min(double(v[tone]),p.rate*.44));
  p.lastControl[2]=v[tone];
 }
 if(v[output]!=p.lastControl[3]){
  p.trim=std::pow(10.f,v[output]*.05f);p.lastControl[3]=v[output];
 }
}

float generate(MlpInstance& p,uint32_t band,float left,float right) noexcept {
 const float level=std::max(std::abs(left),std::abs(right));
 auto& envelope=p.levels[band];
 envelope=follow(envelope,level,level>envelope?p.attack:p.release);
 const float saturation=p.values[drive]/24.f;
 return 1.f/(1.f+envelope*(.8f+2.7f*saturation));
}

float harmonic(const MlpInstance& p,float x,float gainControl) noexcept {
 const float input=x*gainControl;
 float delta=0.f;
 for(uint32_t voice=0;voice<characterCount;++voice){
  if(p.weights[voice]==0.f)continue;
  const auto& transfer=p.transfers[voice];
  const float z=input*transfer.gain;
  float shaped=shape(voice,z+transfer.bias)-transfer.offset;
  if(voice==tape)shaped+=.08f*(p.values[drive]/24.f)*std::tanh(z*std::abs(z));
  delta+=p.weights[voice]*(shaped/transfer.gain-input*transfer.slope);
 }
 return delta;
}

void processPhase(MlpInstance& p,uint32_t phase,const std::array<float,4>& amounts) noexcept {
 const auto& filter=phases()[phase];
 const float left=convolve(p.channels[0].input.ordered(),filter);
 const float right=convolve(p.channels[1].input.ordered(),filter);
 const auto leftBands=p.channels[0].split(left,p.lowAlpha,p.highAlpha);
 const auto rightBands=p.channels[1].split(right,p.lowAlpha,p.highAlpha);
 std::array<float,2> delta{};
 for(uint32_t band=0;band<3;++band){
  const float gainControl=generate(p,band,leftBands[band],rightBands[band]);
  if(amounts[band]==0.f)continue;
  delta[0]+=amounts[band]*harmonic(p,leftBands[band],gainControl);
  delta[1]+=amounts[band]*harmonic(p,rightBands[band],gainControl);
 }
 const float busL=left+delta[0],busR=right+delta[1];
 const float busGain=generate(p,bus,busL,busR);
 if(amounts[bus]!=0.f){
  delta[0]+=amounts[bus]*harmonic(p,busL,busGain);
  delta[1]+=amounts[bus]*harmonic(p,busR,busGain);
 }
 for(size_t c=0;c<p.channels.size();++c){
  auto& channel=p.channels[c];
  channel.dc=follow(channel.dc,delta[c],p.dcAlpha);
  channel.colour=follow(channel.colour,delta[c]-channel.dc,p.toneAlpha);
  channel.harmonic.push(channel.colour);
 }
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
 p->channels={};p->levels={};p->weights={};p->clock=p->dryIndex=0;
 p->inputPower=p->wetPower=0.f;p->makeup=1.f;
 p->lastControl.fill(-100.f);
 for(uint32_t i=0;i<count;++i)p->values[i]=p->targets[i].load(std::memory_order_relaxed);
 p->weights[uint32_t(p->values[character])]=1.f;
 updateControls(*p);
}
MlpResult MLP_CALL prepare(MlpInstance* p,double rate,uint32_t frames,uint32_t channels){
 if(!p||!std::isfinite(rate)||rate<8000.||rate>768000.||!frames||channels!=2)return MLP_ERROR_ARGUMENT;
 p->rate=rate;p->maxFrames=frames;
 p->smoothing=alpha(rate,.020);p->powerAlpha=alpha(rate,.150);p->makeupAlpha=alpha(rate,.100);
 const double fastRate=rate*oversampling;
 p->attack=alpha(fastRate,.006);p->release=alpha(fastRate,.090);
 p->lowAlpha=lowPass(fastRate,180.);p->highAlpha=lowPass(fastRate,std::min(3000.,rate*.37));
 p->dcAlpha=lowPass(fastRate,18.);
 (void)phases();
 reset(p);return MLP_OK;
}
MlpResult MLP_CALL setParameter(MlpInstance* p,uint32_t id,double value){
 if(!p||id<1||id>count||!std::isfinite(value))return MLP_ERROR_ARGUMENT;
 const uint32_t i=id-1;
 p->targets[i].store(float(std::clamp(i>=character?std::round(value):value,minimum[i],maximum[i])),std::memory_order_relaxed);
 return MLP_OK;
}
MlpResult MLP_CALL getParameter(const MlpInstance* p,uint32_t id,double* value){
 if(!p||!value||id<1||id>count)return MLP_ERROR_ARGUMENT;
 *value=p->targets[id-1].load(std::memory_order_relaxed);
 return MLP_OK;
}

MlpResult MLP_CALL process(MlpInstance* p,const MlpProcessContext* context){
 if(!p||!context||context->struct_size<sizeof(*context)||context->channels!=2||context->frames>p->maxFrames||
    !context->audio||!context->audio[0]||!context->audio[1]||context->audio[0]==context->audio[1])return MLP_ERROR_ARGUMENT;
 std::array<float,count> targets{};
 for(uint32_t i=0;i<count;++i)targets[i]=p->targets[i].load(std::memory_order_relaxed);
 const auto requested=uint32_t(targets[character]);
 auto& v=p->values;
 for(uint32_t frame=0;frame<context->frames;++frame){
  for(uint32_t i=0;i<count;++i){
   if(i==character)continue;
   v[i]=std::lerp(v[i],targets[i],p->smoothing);
   if(std::abs(v[i]-targets[i])<1.e-5f)v[i]=targets[i];
  }
  for(uint32_t k=0;k<characterCount;++k){
   const float target=k==requested?1.f:0.f;
   p->weights[k]=std::lerp(p->weights[k],target,p->smoothing);
   if(std::abs(target-p->weights[k])<1.e-5f)p->weights[k]=target;
  }
  if((p->clock++&31u)==0)updateControls(*p);

  std::array<float,2> dry{},wet{};
  for(size_t c=0;c<2;++c){
   auto& channel=p->channels[c];
   const float sample=clean(context->audio[c][frame]);
   dry[c]=channel.dry[p->dryIndex];channel.dry[p->dryIndex]=sample;
   channel.input.push(sample);
  }
  p->dryIndex=(p->dryIndex+1)%latencySamples;
  const std::array<float,4> amounts{v[low]*.008f,v[mid]*.008f,v[high]*.008f,v[bus]*.008f};
  for(uint32_t phase=0;phase<oversampling;++phase){
   processPhase(*p,phase,amounts);
   // Both FIRs have the same centred, integer-sample group delay.
   if(phase==0)for(size_t c=0;c<wet.size();++c)wet[c]=dry[c]+convolve(p->channels[c].harmonic.ordered(),kernel());
  }

  p->inputPower=follow(p->inputPower,(dry[0]*dry[0]+dry[1]*dry[1])*.5f,p->powerAlpha);
  p->wetPower=follow(p->wetPower,(wet[0]*wet[0]+wet[1]*wet[1])*.5f,p->powerAlpha);
  const float target=p->wetPower>1.e-6f?std::clamp(std::sqrt(p->inputPower/p->wetPower),.70795f,1.41254f):1.f;
  p->makeup=follow(p->makeup,target,p->makeupAlpha);
  const float compensation=std::lerp(1.f,p->makeup,v[autoGain]);
  const float blend=v[mix]*.01f,enabled=1.f-v[bypass];
  for(size_t c=0;c<2;++c){
   const float coloured=std::lerp(dry[c],wet[c]*compensation,blend)*p->trim;
   context->audio[c][frame]=std::lerp(dry[c],coloured,enabled);
  }
 }
 return MLP_OK;
}

uint32_t MLP_CALL latency(const MlpInstance*){return latencySamples;}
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
 write(0,0x31584345u);
 for(uint32_t i=0;i<count;++i)write(4+4*i,std::bit_cast<uint32_t>(p->targets[i].load(std::memory_order_relaxed)));
 return MLP_OK;
}
MlpResult MLP_CALL loadState(MlpInstance* p,const void* source,uint32_t bytes){
 if(!p||!source||bytes!=stateBytes)return MLP_ERROR_ARGUMENT;
 const auto* src=static_cast<const uint8_t*>(source);
 const auto read=[src](uint32_t offset){
  uint32_t word=0;for(uint32_t i=0;i<4;++i)word|=uint32_t(src[offset+i])<<(8*i);return word;
 };
 if(read(0)!=0x31584345u)return MLP_ERROR_STATE;
 std::array<float,count> state{};
 for(uint32_t i=0;i<count;++i){
  state[i]=std::bit_cast<float>(read(4+4*i));
  if(!std::isfinite(state[i])||state[i]<minimum[i]||state[i]>maximum[i]||
     (i>=character&&std::round(state[i])!=state[i]))return MLP_ERROR_STATE;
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
