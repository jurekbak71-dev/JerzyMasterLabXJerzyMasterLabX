#include <juce_audio_utils/juce_audio_utils.h>
#include "ModuleRackHost.h"
#include "ParameterRegistry.h"
#include "StateAccessGate.h"
#include "LiveHostExchange.h"
#include "RackEditor.h"
#include "AssetLoader.h"
#include "RotaryParameterControl.h"
#include "AnalysisHistory.h"
#include "StudioControls.h"
#include "SpectralDisplay.h"
#include "ContinuousTrace.h"
#include "../sdk/CompressorCurve.h"
#include "../sdk/StereoArchitectSettings.h"
#include "../sdk/masterlabpro_spectral_eq.h"
#include "../sdk/masterlabpro_spectral_eq_filter.h"
#include "../sdk/masterlabpro_dynamic_eq.h"
#include "../sdk/masterlabpro_stabilizer.h"
#include "../sdk/masterlabpro_bass_architect.h"
#include "../sdk/masterlabpro_transient_processor.h"
#include "../sdk/masterlabpro_sound_exciter.h"
#include "../sdk/masterlabpro_final_maximizer.h"
#include "../sdk/masterlabpro_spectral_eq_filter.h"
#include <bit>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <mutex>
#include <optional>

namespace ml {
// Initial VST3 integration: fixed normalized automation lanes, no dynamic host parameter IDs.
class PluginProcessor final : public juce::AudioProcessor, private juce::Timer {
public:
 explicit PluginProcessor(juce::File root=installedRoot())
  :AudioProcessor(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)),dataDirectory(std::move(root)){
  for(unsigned i=0;i<params.size();++i){
   const unsigned lane=i<640?i/64:(i-640)/2,parameter=i<640?i%64:64+(i-640)%2;
   auto* p=new juce::AudioParameterFloat(juce::ParameterID{"lane_"+juce::String(i),1},
      "Lane "+juce::String(lane+1)+" Parameter "+juce::String(parameter+1),juce::NormalisableRange<float>{0.f,1.f,0.f},0.f);
   addParameter(p);params[i]=p;
  }
  bindHost(*host,*automation);
  host->scan(std::filesystem::path(dataDirectory.getChildFile("modules").getFullPathName().toWideCharPointer()));
  exchange.resetWhenStopped(host.get());
  startTimerHz(20);
 }
 ~PluginProcessor() override {stopTimer();}
 const juce::String getName() const override{return "Jerzy MasterLabPro";}
 bool acceptsMidi() const override{return false;}
 bool producesMidi() const override{return false;}
 bool isMidiEffect() const override{return false;}
 double getTailLengthSeconds() const override{return 0.0;}
 int getNumPrograms() override{return 1;}
 int getCurrentProgram() override{return 0;}
 void setCurrentProgram(int) override{}
 const juce::String getProgramName(int) override{return {};}
 void changeProgramName(int,const juce::String&) override{}
 bool isBusesLayoutSupported(const BusesLayout& layout) const override{
  return layout.getMainInputChannelSet()==juce::AudioChannelSet::stereo()&&layout.getMainOutputChannelSet()==juce::AudioChannelSet::stereo();
 }
 void prepareToPlay(double rate,int block) override{
  const std::lock_guard<std::mutex> lock(controlMutex);
  exchange.resetWhenStopped(host.get());
  oldHost.reset();oldAutomation.reset();currentRate=rate;currentBlock=uint32_t(std::max(1,block));
  host->resetGraphWhenStopped();
  host->prepare(rate,currentBlock);
  host->submit(order,true);
  exchange.resetWhenStopped(host.get());
 }
 void releaseResources() override{}
 void processBlock(juce::AudioBuffer<float>& buffer,juce::MidiBuffer&) override{
  juce::ScopedNoDenormals noDenormals;
  StateAccessGate::AudioGuard access(stateGate);if(!access){buffer.clear();return;}
  if(buffer.getNumChannels()>=2&&!exchange.process(buffer.getWritePointer(0),buffer.getWritePointer(1),unsigned(buffer.getNumSamples())))buffer.clear();
 }
 bool hasEditor() const override{return true;}
 juce::AudioProcessorEditor* createEditor() override;
 static juce::File installedRoot(){return juce::File::getSpecialLocation(juce::File::commonApplicationDataDirectory).getChildFile("Jerzy").getChildFile("MasterLabPro");}
 const juce::File& dataRoot()const noexcept{return dataDirectory;}
 RackOrder editorOrder(){const std::lock_guard<std::mutex> lock(controlMutex);return order;}
 struct EditorParameterInfo{juce::AudioParameterFloat* parameter;float neutral;juce::String name,unit;double minimum,maximum,step;uint32_t flags;};
 struct EditorModuleInfo{juce::String name;std::vector<EditorParameterInfo> parameters;bool compressor=false,stereo=false,spectralEq=false,dynamicEq=false,stabilizer=false,bass=false,transient=false,exciter=false,maximizer=false;};
 std::optional<EditorModuleInfo> editorModule(uint64_t id){
  if(!id)return std::nullopt;
  const std::lock_guard<std::mutex> lock(controlMutex);const auto* d=host->descriptor(id);const auto lane=host->automationLane(id);
  if(!d||lane>=ParameterRegistry::lanes||d->parameter_count>ParameterRegistry::parametersPerLane)return std::nullopt;
  EditorModuleInfo result;result.name=juce::String::fromUTF8(d->name);
  result.compressor=d->type_id_hi==MLP_INPUT_COMPRESSOR_HI&&d->type_id_lo==MLP_INPUT_COMPRESSOR_LO&&d->parameter_count==46;
  result.stereo=d->type_id_hi==stereoTypeHi&&d->type_id_lo==stereoTypeLo&&d->parameter_count>=14;
  result.spectralEq=d->type_id_hi==MLP_SPECTRAL_EQ_TYPE_HI&&d->type_id_lo==MLP_SPECTRAL_EQ_TYPE_LO&&d->parameter_count==MLP_SPECTRAL_EQ_PARAMETER_COUNT;
  result.dynamicEq=d->type_id_hi==MLP_DYNAMIC_EQ_TYPE_HI&&d->type_id_lo==MLP_DYNAMIC_EQ_TYPE_LO&&d->parameter_count==MLP_DYNAMIC_EQ_PARAMETER_COUNT;
  result.stabilizer=d->type_id_hi==MLP_STABILIZER_TYPE_HI&&d->type_id_lo==MLP_STABILIZER_TYPE_LO&&d->parameter_count==MLP_STABILIZER_PARAMETER_COUNT;
  result.bass=d->type_id_hi==MLP_BASS_ARCHITECT_TYPE_HI&&d->type_id_lo==MLP_BASS_ARCHITECT_TYPE_LO&&d->parameter_count==MLP_BASS_ARCHITECT_PARAMETER_COUNT;
  result.transient=d->type_id_hi==MLP_TRANSIENT_PROCESSOR_TYPE_HI&&d->type_id_lo==MLP_TRANSIENT_PROCESSOR_TYPE_LO&&d->parameter_count==MLP_TRANSIENT_PROCESSOR_PARAMETER_COUNT;
  result.exciter=d->type_id_hi==MLP_SOUND_EXCITER_TYPE_HI&&d->type_id_lo==MLP_SOUND_EXCITER_TYPE_LO&&d->parameter_count==MLP_SOUND_EXCITER_PARAMETER_COUNT;
  result.maximizer=d->type_id_hi==MLP_FINAL_MAXIMIZER_TYPE_HI&&d->type_id_lo==MLP_FINAL_MAXIMIZER_TYPE_LO&&d->parameter_count==MLP_FINAL_MAXIMIZER_PARAMETER_COUNT;
  for(uint32_t i=0;i<d->parameter_count;++i){const auto& v=d->parameters[i];result.parameters.push_back({params[ParameterRegistry::hostIndex(lane,i)],float(normalize(v,v.neutral_value)),juce::String::fromUTF8(v.name),juce::String::fromUTF8(v.unit?v.unit:""),v.minimum,v.maximum,v.step,v.flags});}
  return result;
 }
 juce::String editorLabel(uint64_t id){const std::lock_guard<std::mutex> lock(controlMutex);const auto* d=host->descriptor(id);return d?juce::String::fromUTF8(d->name):juce::String("UNAVAILABLE");}
 juce::StringArray moduleNames(){const std::lock_guard<std::mutex> lock(controlMutex);juce::StringArray names;for(const auto& t:host->availableTypes())names.add(juce::String::fromUTF8(t.descriptor->name));return names;}
 static double normalize(const MlpParameterDescriptor& d,double value){
  if(d.maximum<=d.minimum)return 0;
  if((d.flags&MLP_PARAMETER_LOGARITHMIC)&&d.minimum>0&&value>0)return std::clamp(std::log(value/d.minimum)/std::log(d.maximum/d.minimum),0.,1.);
  return std::clamp((value-d.minimum)/(d.maximum-d.minimum),0.,1.);
 }
 juce::AudioParameterFloat* editorParameter(uint64_t id,uint32_t index){
  const std::lock_guard<std::mutex> lock(controlMutex);const auto lane=host->automationLane(id);return lane<ParameterRegistry::lanes&&index<ParameterRegistry::parametersPerLane?params[ParameterRegistry::hostIndex(lane,index)]:nullptr;
 }
 bool addModule(int slot,size_t type){
  const std::lock_guard<std::mutex> lock(controlMutex);
  if(slot<0||slot>=10||order.slots()[size_t(slot)]||nextId==std::numeric_limits<uint64_t>::max())return false;
  for(const auto& missing:host->unavailable())if(missing.slot==uint32_t(slot))return false;
  const auto id=nextId++;if(!host->add(type,id))return false;
  const auto* d=host->descriptor(id);const auto lane=host->automationLane(id);
  for(uint32_t i=0;i<d->parameter_count;++i)*params[ParameterRegistry::hostIndex(lane,i)]=float(normalize(d->parameters[i],d->parameters[i].default_value));
  if(!order.insert(size_t(slot),id)){host->remove(id);return false;}
  dirty=true;return true;
 }
 bool moveModule(int from,int to){const std::lock_guard<std::mutex> lock(controlMutex);if(from<0||to<0||!host->unavailable().empty()||!order.move(size_t(from),size_t(to)))return false;dirty=true;return true;}
 bool removeModule(uint64_t id){const std::lock_guard<std::mutex> lock(controlMutex);for(size_t i=0;i<10;++i)if(order.slots()[i]==id&&host->remove(id)){order.remove(i);dirty=true;return true;}return false;}
 bool editorSlotBypassed(uint64_t id){
  const std::lock_guard<std::mutex> lock(controlMutex);
  const auto* local=panelBypassParameter(id);
  return rackBypassed||host->isBypassed(id)||(local&&local->get()>.5f);
 }
 void toggleSlotBypass(uint64_t id){
  juce::AudioParameterFloat* local=nullptr;
  bool turnOff=false;
  {
   const std::lock_guard<std::mutex> lock(controlMutex);
   if(rackBypassed)return;
   local=panelBypassParameter(id);
   turnOff=!host->isBypassed(id)&&(!local||local->get()<.5f);
   if(!local){
    if(host->setBypass(id,turnOff))dirty=true;
    return;
   }
   if(host->isBypassed(id)&&host->setBypass(id,false))dirty=true;
  }
  local->beginChangeGesture();
  local->setValueNotifyingHost(turnOff?1.f:0.f);
  local->endChangeGesture();
 }
 void setRackBypass(bool value){
  const std::lock_guard<std::mutex> lock(controlMutex);
  rackBypassed=value;host->setRackBypass(value);dirty=true;
 }
 bool getRackBypass(){const std::lock_guard<std::mutex> lock(controlMutex);return rackBypassed;}
 void analysisSource(uint64_t id,bool module,bool delta){const std::lock_guard<std::mutex> lock(controlMutex);host->setAnalysis(id,module,delta);}
 void setStereoScope(uint64_t id){const std::lock_guard<std::mutex> lock(controlMutex);host->setStereoScope(id);}
 bool readStereoScope(AnalysisFrame& frame){const std::lock_guard<std::mutex> lock(controlMutex);return host->pollStereoScope(frame);}
 bool readMeters(ModuleRackMeters& m){const std::lock_guard<std::mutex> lock(controlMutex);return host->pollMeters(m);}
 bool readAnalysis(AnalysisFrame& f){const std::lock_guard<std::mutex> lock(controlMutex);return host->pollAnalysis(f);}
 float gainReduction(uint64_t id,uint32_t band){const std::lock_guard<std::mutex> lock(controlMutex);return host->gainReduction(id,band);}
 uint64_t moduleDynamics(uint64_t id,uint32_t band){const std::lock_guard<std::mutex> lock(controlMutex);return host->moduleDynamics(id,band);}
 float dynamicEqActivity(uint64_t id,uint32_t band){const std::lock_guard<std::mutex> lock(controlMutex);return host->dynamicEqActivity(id,band);}
 bool stabilizerResponse(uint64_t id,std::array<float,MLP_STABILIZER_RESPONSE_SIZE>& response){
  const std::lock_guard<std::mutex> lock(controlMutex);
  return host->stabilizerResponse(id,response);
 }
 uint64_t editorEpoch()const noexcept{return epoch.load();}

 void getStateInformation(juce::MemoryBlock& dest) override{
  const std::lock_guard<std::mutex> control(controlMutex);
  RackState state;
  if(host->supportsConcurrentStateRead())state=host->saveState(order);
  else {StateAccessGate::ControlGuard access(stateGate);state=host->saveState(order);}
  // Host automation is authoritative even before the next audio block.
  for(auto& m:state.modules)if(const auto* d=host->descriptor(m.instance)){
   for(auto& saved:m.parameters)for(uint32_t i=0;i<d->parameter_count;++i)if(d->parameters[i].id==saved.id)saved.value=automationValue(d->parameters[i],params[ParameterRegistry::hostIndex(m.lane,i)]->get());
  }
  std::vector<uint8_t> bytes;if(RackStateCodec::encode(state,bytes))dest.replaceAll(bytes.data(),bytes.size());
 }
 void setStateInformation(const void* data,int size) override{
  RackState state;if(size<0||!RackStateCodec::decode(static_cast<const uint8_t*>(data),size_t(size),state))return;
  const std::lock_guard<std::mutex> control(controlMutex);
  collectReplacement();
  // If an earlier transition is still in flight, retain the latest request for the control timer.
  if(oldHost){deferredState=std::move(state);return;}
  replaceHost(state);
 }
private:
 juce::AudioParameterFloat* panelBypassParameter(uint64_t id){
  const auto* descriptor=host->descriptor(id);
  const auto lane=host->automationLane(id);
  if(!descriptor||lane>=ParameterRegistry::lanes)return nullptr;
  const auto hi=descriptor->type_id_hi,lo=descriptor->type_id_lo;
  if(hi==MLP_SOUND_EXCITER_TYPE_HI&&lo==MLP_SOUND_EXCITER_TYPE_LO&&descriptor->parameter_count>=12)
   return params[ParameterRegistry::hostIndex(lane,11)];
  if(hi==MLP_FINAL_MAXIMIZER_TYPE_HI&&lo==MLP_FINAL_MAXIMIZER_TYPE_LO&&descriptor->parameter_count>=10)
   return params[ParameterRegistry::hostIndex(lane,9)];
  return nullptr;
 }
 void replaceHost(const RackState& state){
  auto replacement=std::make_unique<ModuleRackHost>();
  const auto root=dataRoot().getChildFile("modules");
  replacement->scan(std::filesystem::path(root.getFullPathName().toWideCharPointer()));
  replacement->prepare(currentRate,currentBlock);
  RackOrder restored;replacement->restoreStateWhenStopped(state,restored);
  // Freeze automation of the outgoing host at its current module values.
  // Existing snapshots retain the old reader; during the transition use a per-host context below.
  for(unsigned i=0;i<params.size();++i)automation->frozenValues[i]=params[i]->get();
  automation->frozen.store(true,std::memory_order_release);
  oldAutomation=std::move(automation);automation=std::make_unique<AutomationContext>();
  oldHost=std::move(host);host=std::move(replacement);order=restored;dirty=false;
  host->setRackBypass(rackBypassed);
  bindHost(*host,*automation);
  for(const auto& m:state.modules)if(m.instance>=nextId)nextId=m.instance==std::numeric_limits<uint64_t>::max()?m.instance:m.instance+1;
  epoch.fetch_add(1);
  for(const auto id:order.slots())if(id){
   const auto* d=host->descriptor(id);const auto lane=host->automationLane(id);if(!d||lane>=10)continue;
   for(uint32_t p=0;p<d->parameter_count;++p){const auto& desc=d->parameters[p];double value=desc.default_value;host->getParameter(id,desc.id,value);
    double normalized=desc.maximum>desc.minimum?(value-desc.minimum)/(desc.maximum-desc.minimum):0;
    if((desc.flags&MLP_PARAMETER_LOGARITHMIC)&&desc.minimum>0&&desc.maximum>desc.minimum&&value>0)
     normalized=std::log(value/desc.minimum)/std::log(desc.maximum/desc.minimum);
    *params[ParameterRegistry::hostIndex(lane,p)]=float(std::clamp(normalized,0.,1.));
   }
   if(auto* local=panelBypassParameter(id);local&&host->isBypassed(id)){
    *local=1.f;
    host->setBypass(id,false);
   }
  }
  host->submit(order,true);
  exchange.publish(host.get());
 }
 struct AutomationContext{PluginProcessor* owner=nullptr;std::atomic<bool> frozen{false};std::array<float,ParameterRegistry::hostParameterCount> frozenValues{};};
 void bindHost(ModuleRackHost& h,AutomationContext& context){context.owner=this;h.bindAutomation(&context,[](const void* raw,uint32_t index)noexcept{const auto& c=*static_cast<const AutomationContext*>(raw);return c.frozen.load(std::memory_order_acquire)?c.frozenValues[index]:c.owner->params[index]->get();});}
 void collectReplacement(){if(auto* retired=exchange.takeRetired();retired&&retired==oldHost.get()){oldHost.reset();oldAutomation.reset();}}
 void timerCallback() override{
  int latency=0;
  {const std::lock_guard<std::mutex> lock(controlMutex);collectReplacement();if(!oldHost&&deferredState){auto state=std::move(*deferredState);deferredState.reset();replaceHost(state);}host->collectRetired();if(dirty&&host->submit(order))dirty=false;latency=int(exchange.latency());}
  if(latency!=getLatencySamples())setLatencySamples(latency);
 }
 const juce::File dataDirectory;
 std::unique_ptr<ModuleRackHost> host=std::make_unique<ModuleRackHost>();
 std::unique_ptr<ModuleRackHost> oldHost;std::unique_ptr<AutomationContext> automation=std::make_unique<AutomationContext>(),oldAutomation;
 LiveHostExchange<ModuleRackHost> exchange;std::optional<RackState> deferredState;double currentRate=44100.;uint32_t currentBlock=512;
 StateAccessGate stateGate;std::mutex controlMutex;RackOrder order;uint64_t nextId=1;bool dirty=false;std::atomic<uint64_t> epoch{0};std::array<juce::AudioParameterFloat*,ParameterRegistry::hostParameterCount> params{};
 bool rackBypassed=false;
};
class PluginRackEditor final:public juce::AudioProcessorEditor,private juce::Timer {
 using EditorParam=PluginProcessor::EditorParameterInfo;
 static float physical(const EditorParam& p){
  MlpParameterDescriptor d{};d.minimum=p.minimum;d.maximum=p.maximum;d.step=p.step;d.flags=p.flags;
  return float(automationValue(d,p.parameter->get()));
 }
 static void adjust(const EditorParam& p,double value){
  MlpParameterDescriptor d{};d.minimum=p.minimum;d.maximum=p.maximum;d.flags=p.flags;
  p.parameter->setValueNotifyingHost(float(PluginProcessor::normalize(d,value)));
 }
 static void displayFrame(juce::Graphics& g,juce::Rectangle<float> area){
  g.setColour(juce::Colour(0xff06090c));g.fillRoundedRectangle(area,5);
  g.setColour(juce::Colour(0xff69727a));g.drawRoundedRectangle(area,5,1);
  const auto inner=area.reduced(3);
  g.setGradientFill({juce::Colour(0xff14242d),inner.getTopLeft(),juce::Colour(0xff070e15),inner.getBottomLeft(),false});
  g.fillRoundedRectangle(inner,3);
  g.setColour(juce::Colour(0xff233a49));g.drawRoundedRectangle(inner,3,1);
 }
 static float peakDb(float peak){return 20.f*std::log10(std::max(peak,1e-6f));}
 class CompressorPanel final:public juce::Component,private juce::Timer {
  class BandButton final:public StudioButton {
  public:
   std::function<void()> onDoubleClick;
   void mouseDoubleClick(const juce::MouseEvent& event) override {
    if(onDoubleClick)onDoubleClick();else StudioButton::mouseDoubleClick(event);
   }
  };
  class ResetButton final:public StudioButton {
  public:
   std::function<void()> reset;
   void mouseDown(const juce::MouseEvent& event)override{
    if(event.mods.isRightButtonDown()){if(reset)reset();return;}
    StudioButton::mouseDown(event);
   }
  };
 public:
  CompressorPanel(PluginProcessor& processor,uint64_t id,PluginProcessor::EditorModuleInfo descriptor,
                  juce::Image metal,juce::Image indicator,std::function<void()> remove,
                  bool deltaState,std::function<void(bool)> focus,std::function<void(bool)> deltaListen)
   :p(processor),instance(id),info(std::move(descriptor)),cap(std::move(metal)),pointer(std::move(indicator)),
    mode(*info.parameters[4].parameter,[this](float v){analog.setToggleState(v>.5f,juce::dontSendNotification);analog.setButtonText(v>.5f?"ANALOG":"DIGITAL");analog.setIndicator(v>.5f?juce::Colour(0xffe3ad60):juce::Colour(0xff58bde8));}),
    bypassAttachment(*info.parameters[5].parameter,[this](float v){bypass.setToggleState(v>.5f,juce::dontSendNotification);bypass.setButtonText(v>.5f?"BYPASSED":"ACTIVE");bypass.setIndicator(v>.5f?juce::Colours::red:juce::Colours::limegreen);}) {
   setName("Input Compressor Panel");
   analog.setName("Compressor Mode");bypass.setName("Compressor Bypass");removeButton.setName("Compressor Remove");
   focusButton.setName("Compressor Module Focus");deltaButton.setName("Compressor Delta Listen");
   onFocus=std::move(focus);onDeltaListen=std::move(deltaListen);
   deltaEnabled=deltaState;deltaButton.setButtonText(deltaEnabled?"DELTA ON":"DELTA LISTEN");deltaButton.setIndicator(deltaEnabled?juce::Colour(0xffcb9cea):juce::Colour(0xff58636b));
   const char* names[]{"LOW","MID","HIGH","SUM","CROSSOVER"};
   for(size_t i=0;i<banks.size();++i){
    banks[i].setButtonText(names[i]);banks[i].setName(juce::String("Compressor ")+names[i]);banks[i].setAccent(bandAccent(bandIds[i]));addAndMakeVisible(banks[i]);
    banks[i].onClick=[this,i]{bank=i;rebuild();updateBandActive();};
    if(i<4)banks[i].onDoubleClick=[this,i]{toggleBand(i);};
   }
   const char* analyzerNames[]{"Transfer","Spectrum","Oscilloscope"};
   for(size_t i=0;i<zoomButtons.size();++i){zoomButtons[i].setButtonText("ZOOM");zoomButtons[i].setName(juce::String(analyzerNames[i])+" Analyzer Expand");zoomButtons[i].setAccent(juce::Colour(0xff58bde8));addAndMakeVisible(zoomButtons[i]);zoomButtons[i].onClick=[this,i]{expandedPlot=expandedPlot==int(i+1)?0:int(i+1);for(size_t n=0;n<zoomButtons.size();++n)zoomButtons[n].setButtonText(expandedPlot==int(n+1)?"ALL":"ZOOM");resized();repaint();};}
   addAndMakeVisible(analog);addAndMakeVisible(bypass);addAndMakeVisible(deltaButton);addAndMakeVisible(focusButton);addAndMakeVisible(removeButton);
   analog.onClick=[this]{mode.setValueAsCompleteGesture(info.parameters[4].parameter->get()<.5f?1.f:0.f);};
   bypass.onClick=[this]{bypassAttachment.setValueAsCompleteGesture(info.parameters[5].parameter->get()<.5f?1.f:0.f);};
   focusButton.onClick=[this]{setFocused(!focused);};
   deltaButton.onClick=[this]{deltaEnabled=!deltaEnabled;deltaButton.setButtonText(deltaEnabled?"DELTA ON":"DELTA LISTEN");deltaButton.setIndicator(deltaEnabled?juce::Colour(0xffcb9cea):juce::Colour(0xff58636b));if(onDeltaListen)onDeltaListen(deltaEnabled);};
   analog.reset=[this]{mode.setValueAsCompleteGesture(info.parameters[4].neutral);};
   bypass.reset=[this]{bypassAttachment.setValueAsCompleteGesture(info.parameters[5].neutral);};
   removeButton.onClick=std::move(remove);
   for(auto& button:banks)button.loadSkins(p.dataRoot().getChildFile("assets"));
   for(auto* button:std::array<StudioButton*,5>{&analog,&bypass,&deltaButton,&focusButton,&removeButton})button->loadSkins(p.dataRoot().getChildFile("assets"));
   mode.sendInitialUpdate();bypassAttachment.sendInitialUpdate();rebuild();startTimerHz(30);
  }
  ~CompressorPanel() override{stopTimer();finishGesture();}
  void resized() override {
   auto area=getLocalBounds().reduced(8,5);
   auto header=area.removeFromTop(34);
   const int width=header.getWidth();
   const int bankWidth=width*49/100/5;
   for(size_t i=0;i<banks.size();++i)banks[i].setBounds(header.removeFromLeft(bankWidth).reduced(2,1));
   analog.setBounds(header.removeFromLeft(width*75/1000).reduced(2,1));
   bypass.setBounds(header.removeFromLeft(width*75/1000).reduced(2,1));
   deltaButton.setBounds(header.removeFromLeft(width*11/100).reduced(2,1));
   focusButton.setBounds(header.removeFromLeft(width*11/100).reduced(2,1));
   removeButton.setBounds(header.reduced(2,1));
   area.removeFromBottom(19);
   const int controlHeight=juce::jlimit(96,340,area.getHeight()*42/100);
   auto controls=area.removeFromBottom(controlHeight);
   auto plotArea=area.reduced(0,3);
   const int chartHeight=juce::jmax(72,plotArea.getHeight());
   plotArea.setHeight(chartHeight);
   if(expandedPlot==0){
    for(int i=0;i<3;++i){const int left=plotArea.getX()+plotArea.getWidth()*i/3,right=plotArea.getX()+plotArea.getWidth()*(i+1)/3;plots[size_t(i)]={float(left+3),float(plotArea.getY()),float(right-left-6),float(plotArea.getHeight())};}
   }else{for(auto& plot:plots)plot={};plots[size_t(expandedPlot-1)]=plotArea.toFloat();}
   for(int i=0;i<3;++i){const bool visible=expandedPlot==0||expandedPlot==i+1;zoomButtons[size_t(i)].setVisible(visible);if(visible){const auto r=plots[size_t(i)].toNearestInt();zoomButtons[size_t(i)].setBounds(r.getRight()-50,r.getY()+3,44,20);}else zoomButtons[size_t(i)].setBounds({});}
   layoutControlGroups(controls);
  }
  void paint(juce::Graphics& g) override {
   for(size_t i=0;i<controlGroups.size();++i){auto r=groupBounds[i].toFloat();g.setColour(juce::Colour(0xff17232c));g.fillRoundedRectangle(r,4);g.setColour(juce::Colour(0xff465663));g.drawRoundedRectangle(r,4,1);g.setColour(accent());g.fillRect(r.getX()+1,r.getY()+1,3.f,juce::jmin(18.f,r.getHeight()-2));g.setColour(juce::Colour(0xffb9c9d3));g.setFont(juce::FontOptions(9.f,juce::Font::bold));g.drawFittedText(groupTitles[i],groupBounds[i].reduced(7,1).removeFromTop(15).toNearestInt(),juce::Justification::centredLeft,1,.65f);}
   const auto meter=p.gainReduction(instance,uint32_t(std::min<size_t>(bank,3)));
   auto strip=getLocalBounds().reduced(12,9).removeFromBottom(18);
   g.setColour(juce::Colour(0xff090e12));g.fillRoundedRectangle(strip.toFloat(),3);
   g.setColour(juce::Colour(0xff46515a));g.drawRoundedRectangle(strip.toFloat(),3,1);
   strip=strip.reduced(6,2);g.setFont(juce::FontOptions(10.f,juce::Font::bold));
   g.setColour(juce::Colour(0xffbfcbd3));
   g.drawText("GAIN REDUCTION",strip.removeFromLeft(140),juce::Justification::centredLeft);
   g.drawText(juce::String(meter,1)+" dB",strip.removeFromRight(76),juce::Justification::centredRight);
   g.setColour(juce::Colour(0xff101820));g.fillRoundedRectangle(strip.toFloat(),4);
   g.setColour(accent());g.fillRoundedRectangle(strip.toFloat().withWidth(float(strip.getWidth())*juce::jlimit(0.f,1.f,meter/24)),4);
   drawPlots(g);
  }
  void mouseDown(const juce::MouseEvent& event)override{
   if(!plots[0].contains(event.position)||bank>=4)return;
   const auto region=graphArea(plots[0]);
   const auto base=6+bank*7;
   if(event.mods.isShiftDown())dragIndex=base+1;
   else if(event.mods.isAltDown())dragIndex=base+4;
   else dragIndex=base;
   auto& param=info.parameters[*dragIndex];
   param.parameter->beginChangeGesture();
   if(event.mods.isRightButtonDown()){
    param.parameter->setValueNotifyingHost(param.neutral);finishGesture();return;
   }
   updateGesture(event.position,region);
  }
  void mouseDrag(const juce::MouseEvent& event)override{if(dragIndex)updateGesture(event.position,graphArea(plots[0]));}
  void mouseUp(const juce::MouseEvent&)override{finishGesture();}
  void mouseWheelMove(const juce::MouseEvent& event,const juce::MouseWheelDetails& wheel)override{
   if(!plots[2].contains(event.position))return;
   if(event.mods.isShiftDown())verticalRange=juce::jlimit(.25f,1.5f,verticalRange-wheel.deltaY*.5f);
   else windowSeconds=juce::jlimit(2.f,20.f,windowSeconds-wheel.deltaY*4);
   repaint();
  }
  void acceptAnalysis(const AnalysisFrame& frame){
   if(frame.sourceId!=instance||!moduleHistory.accept(frame))return;
   const auto& before=frame.samples[0][0];const auto& after=frame.samples[1][0];
   constexpr size_t count=fftSize,stride=1;
   for(size_t i=0;i<count;++i){waveBefore[i]=before[fftSize-count*stride+i*stride];waveAfter[i]=after[fftSize-count*stride+i*stride];}
   analyzerRate=frame.sampleRate;haveSpectrum=haveWave=true;repaint();
  }
  void setFocused(bool value){focused=value;focusButton.setButtonText(focused?"EXIT FOCUS":"MODULE FOCUS");focusButton.setIndicator(focused?juce::Colour(0xffe3ad60):juce::Colour(0xff58bde8));if(onFocus)onFocus(focused);}
 private:
  struct Sample{float input=-120,output=-120,reduction=0;};
  void finishGesture(){if(dragIndex){info.parameters[*dragIndex].parameter->endChangeGesture();dragIndex.reset();}}
  void updateGesture(juce::Point<float> point,juce::Rectangle<float> area){
   auto base=6+bank*7;
   const float x=juce::jlimit(0.f,1.f,(point.x-area.getX())/std::max(1.f,area.getWidth()));
   const float y=juce::jlimit(0.f,1.f,(point.y-area.getY())/std::max(1.f,area.getHeight()));
   adjust(info.parameters[*dragIndex],*dragIndex==base?std::min(0.f,x*66-60):*dragIndex==base+1?std::pow(20.f,y):24*y);
   repaint();
  }
  static juce::Rectangle<float> graphArea(juce::Rectangle<float> area){area.removeFromTop(36);return area.reduced(11,8);}
  void drawPlots(juce::Graphics& g){
   constexpr uint32_t colours[]{0xff58bde8,0xffe3ad60,0xffcb9cea};
   const char* names[]{"TRANSFER CURVE","BEFORE / AFTER SPECTRUM","OSCILLOSCOPE / GAIN REDUCTION"};
   for(int i=0;i<3;++i){if(plots[size_t(i)].isEmpty())continue;auto panel=plots[size_t(i)];displayFrame(g,panel);g.setColour(juce::Colour(0xffd7e3e9));g.setFont(juce::FontOptions(10.f,juce::Font::bold));g.drawFittedText(names[i],panel.toNearestInt().removeFromTop(22).reduced(7,1),juce::Justification::centredLeft,1,.7f);}
   if(!plots[0].isEmpty())drawTransfer(g,plots[0],colours[0]);
   if(!plots[1].isEmpty())drawSpectrum(g,plots[1],colours);
   if(!plots[2].isEmpty())drawOscilloscope(g,plots[2],colours);
  }
  void drawTransfer(juce::Graphics& g,juce::Rectangle<float> panel,uint32_t colour){
   const auto displayBank=std::min<size_t>(bank,3);
   const auto base=6+displayBank*7;
   const float threshold=physical(info.parameters[base]),ratio=physical(info.parameters[base+1]);
   const float knee=physical(info.parameters[base+4]),mix=physical(info.parameters[base+5])*.01f;
   const float shape=info.parameters[4].parameter->get()>.5f?1.f:0.f;
   const auto a=graphArea(panel);
   const auto valueY=[](juce::Rectangle<float> area,float db,float minimum,float maximum){
    return area.getBottom()-area.getHeight()*juce::jlimit(0.f,1.f,(db-minimum)/(maximum-minimum));
   };
   const auto transferPoint=[&](float in,float out){
    return juce::Point<float>(a.getX()+a.getWidth()*juce::jlimit(0.f,1.f,(in+60)/66),valueY(a,out,-60,6));
   };
   g.setColour(juce::Colour(0xff263744));
   for(float db:{-48.f,-36.f,-24.f,-12.f,0.f}){const auto y=valueY(a,db,-60,6);g.drawHorizontalLine(int(y),a.getX(),a.getRight());g.setFont(8.f);g.setColour(juce::Colour(0xff9badb8));g.drawText(juce::String(db,0),panel.getX()+3,int(y)-6,33,12,juce::Justification::centredRight);g.setColour(juce::Colour(0xff263744));}
   g.drawLine({a.getBottomLeft(),a.getTopRight()},1.f);
   juce::Path curve;
   for(int i=0;i<=66;++i){
    const auto in=float(i)-60;
    const float gr=compressorReduction(in,threshold,ratio,knee,shape);
    const auto point=transferPoint(in,in+peakDb(std::lerp(1.f,std::pow(10.f,-gr/20),mix)));
    if(i==0)curve.startNewSubPath(point);else curve.lineTo(point);
   }
   g.setColour(juce::Colour(colour));strokeContinuousTrace(g,curve,2.f);
   const auto marker=transferPoint(threshold,threshold);
   g.drawEllipse(juce::Rectangle<float>(9,9).withCentre(marker),1.5f);
   const auto& recent=history[displayBank][(position+299)%300];
   if(recent.input>-100){g.setColour(juce::Colours::white);g.fillEllipse(juce::Rectangle<float>(7,7).withCentre(transferPoint(recent.input,recent.output)));}
   g.setColour(juce::Colour(0xffb9c9d3));g.setFont(8.f);g.drawText("INPUT dBFS",a.getX(),panel.getBottom()-13,80,11,juce::Justification::left);g.drawText("OUTPUT dBFS",a.getRight()-78,panel.getBottom()-13,78,11,juce::Justification::right);
   g.setColour(juce::Colour(colour));g.drawText("THR "+juce::String(threshold,1)+" dB  |  RATIO "+juce::String(ratio,1)+":1  |  KNEE "+juce::String(knee,1)+" dB",a.getX()+20,panel.getY()+23,a.getWidth()-28,12,juce::Justification::centredRight);
  }
  void drawSpectrum(juce::Graphics& g,juce::Rectangle<float> panel,const uint32_t* colours){
   const auto a=graphArea(panel);const double rate=std::max(8000.,analyzerRate),hi=std::min(20000.,rate*.5);
   const auto xFor=[&](double hz){return a.getX()+a.getWidth()*float(std::log(std::max(20.,hz)/20.)/std::log(hi/20.));};
   const auto yFor=[&](float db){return a.getBottom()-a.getHeight()*juce::jlimit(0.f,1.f,(db+96.f)/96.f);};
   g.setColour(juce::Colour(0xff253642));
   for(float db:{-90.f,-72.f,-54.f,-36.f,-18.f,0.f}){const auto y=yFor(db);g.drawHorizontalLine(int(y),a.getX(),a.getRight());g.setFont(8.f);g.setColour(juce::Colour(0xffaab9c2));g.drawText(juce::String(db,0),panel.getX()+2,int(y)-6,31,12,juce::Justification::centredRight);g.setColour(juce::Colour(0xff253642));}
   const double freqs[]{20,50,100,200,500,1000,2000,5000,10000,20000};
   for(double f:freqs)if(f<=hi){float x=xFor(f);g.setColour(juce::Colour(0xff273640));g.drawVerticalLine(int(x),a.getY(),a.getBottom());g.setColour(juce::Colour(0xffaab9c2));g.setFont(8.f);g.drawText(f>=1000?juce::String(f/1000,0)+"k":juce::String(int(f)),int(x)-14,panel.getBottom()-13,30,11,juce::Justification::centred);}
   const double lowMid=physical(info.parameters[2]),midHigh=physical(info.parameters[3]);
   g.setColour(bandAccent(bandIds[std::min<size_t>(bank,4)]).withAlpha(.10f));
   if(bank==0)g.fillRect(a.withRight(xFor(lowMid)));else if(bank==1)g.fillRect(a.withX(xFor(lowMid)).withRight(xFor(midHigh)));else if(bank==2)g.fillRect(a.withX(xFor(midHigh)));
   if(haveSpectrum){
    for(int stream=0;stream<2;++stream){juce::Path line;const auto& spectrum=moduleHistory.spectra[size_t(stream)];
    for(int x=0;x<400;++x){const double hz=20.*std::pow(hi/20.,double(x)/399.);const float db=spectrumDbForDisplay(spectrum,hz*fftSize/rate);const auto point=juce::Point<float>(a.getX()+a.getWidth()*float(x)/399.f,yFor(db));if(x==0)line.startNewSubPath(point);else line.lineTo(point);}
     g.setColour(juce::Colour(colours[stream]));strokeContinuousTrace(g,line,stream==0?1.3f:1.8f);
    }
   }else{g.setColour(juce::Colour(0xffaab9c2));g.setFont(10.f);g.drawFittedText("WAITING FOR MODULE AUDIO",a.toNearestInt(),juce::Justification::centred,1);}
   for(double f:{lowMid,midHigh}){const auto x=xFor(f);g.setColour(juce::Colour(0xffe6cb68));g.drawVerticalLine(int(x),a.getY(),a.getBottom());g.setFont(8.f);g.drawText(juce::String(f,0)+" Hz",int(x)-26,a.getY(),54,12,juce::Justification::centred);}
   g.setColour(juce::Colour(colours[0]));g.setFont(8.f);g.drawText("BEFORE",a.getX()+4,panel.getY()+23,52,12,juce::Justification::left);g.setColour(juce::Colour(colours[1]));g.drawText("AFTER",a.getX()+60,panel.getY()+23,45,12,juce::Justification::left);
  }
  void drawOscilloscope(juce::Graphics& g,juce::Rectangle<float> panel,const uint32_t* colours){
   const auto a=graphArea(panel);const auto centre=a.getCentreY();
   g.setColour(juce::Colour(0xff273640));g.drawHorizontalLine(int(centre),a.getX(),a.getRight());
   auto waveArea=a.withHeight(a.getHeight()*72/100);auto grArea=a.withY(waveArea.getBottom()+3).withHeight(a.getBottom()-waveArea.getBottom()-3);
   for(float level:{-.75f,-.5f,-.25f,.25f,.5f,.75f})g.drawHorizontalLine(int(waveArea.getCentreY()-level*waveArea.getHeight()*.5f),waveArea.getX(),waveArea.getRight());
   const auto sampleCount=juce::jlimit<size_t>(8,waveBefore.size(),size_t(std::max(1.,analyzerRate)*windowSeconds/1000.));
   if(haveWave){for(int stream=0;stream<2;++stream){juce::Path line;const auto& wave=stream==0?waveBefore:waveAfter;for(size_t i=0;i<sampleCount;++i){const size_t src=wave.size()-sampleCount+i;auto point=juce::Point<float>(waveArea.getX()+waveArea.getWidth()*float(i)/float(sampleCount-1),waveArea.getCentreY()-juce::jlimit(-verticalRange,verticalRange,wave[src])*waveArea.getHeight()/(2.f*verticalRange));if(i==0)line.startNewSubPath(point);else line.lineTo(point);}g.setColour(juce::Colour(colours[stream]).withAlpha(.92f));strokeContinuousTrace(g,line,stream==0?1.4f:2.f);}}
   else{g.setColour(juce::Colour(0xffaab9c2));g.setFont(10.f);g.drawFittedText("WAITING FOR MODULE AUDIO",waveArea.toNearestInt(),juce::Justification::centred,1);}
   g.setColour(juce::Colour(0xffc3d0d6));g.setFont(8.f);g.drawText("WAVEFORM  "+juce::String(windowSeconds,0)+" ms  /  ±"+juce::String(verticalRange,1),waveArea.getX()+3,panel.getY()+23,140,12,juce::Justification::left);
   const auto displayBank=std::min<size_t>(bank,3);juce::Path gr;const size_t count=history[displayBank].size();bool first=true;
   const auto reductionAt=[&](int index){const auto sampleIndex=[&](int i){return (position+300-count+size_t(juce::jlimit(0,int(count)-1,i)))%300;};const float previous=history[displayBank][sampleIndex(index-1)].reduction,current=history[displayBank][sampleIndex(index)].reduction,next=history[displayBank][sampleIndex(index+1)].reduction;return (previous+2.f*current+next)*.25f;};
   for(size_t i=0;i<count;++i){const float reduction=reductionAt(int(i));auto pt=juce::Point<float>(grArea.getX()+grArea.getWidth()*float(i)/float(std::max<size_t>(1,count-1)),grArea.getBottom()-grArea.getHeight()*juce::jlimit(0.f,1.f,reduction/24.f));if(first){gr.startNewSubPath(pt);first=false;}else gr.lineTo(pt);}
   g.setColour(juce::Colour(colours[2]));strokeContinuousTrace(g,gr,1.6f);g.setColour(juce::Colour(0xffc3d0d6));g.drawText("GAIN REDUCTION dB  /  10 s history",grArea.getX()+3,grArea.getY(),180,10,juce::Justification::left);
  }
  juce::Colour accent()const {
   return bandAccent(bandIds[bank]);
  }
  void rebuild(){
   knobs.clear();controlGroups.clear();groupTitles.clear();
   for(size_t i=0;i<banks.size();++i)banks[i].setToggleState(i==bank,juce::dontSendNotification);
   auto makeGroup=[&](const juce::String& title){controlGroups.emplace_back();groupTitles.push_back(title);};
   auto add=[&](size_t index,const juce::String& title={}){
    const auto v=info.parameters[index];
    const auto label=title.isNotEmpty()?title:v.name;
    auto knob=std::make_unique<RotaryParameterControl>(*v.parameter,v.neutral,cap,pointer,accent(),label,[v](float normal){
     MlpParameterDescriptor d{};d.minimum=v.minimum;d.maximum=v.maximum;d.step=v.step;d.flags=v.flags;
     const double value=automationValue(d,normal);
     if(v.unit==":1")return juce::String(value,2)+":1";
     return juce::String(value,v.unit=="Hz"||v.unit=="%"?0:1)+" "+v.unit;
    });
    addAndMakeVisible(*knob);controlGroups.back().push_back(knobs.size());knobs.push_back(std::move(knob));
   };
   if(bank==4){makeGroup("CROSSOVER FREQUENCIES");add(2,"LOW / MID");add(3,"MID / HIGH");makeGroup("GLOBAL LEVEL");add(0,"INPUT GAIN");add(1,"OUTPUT MAKEUP");}
   else {
    const size_t base=6+bank*7;
    makeGroup("DYNAMICS");add(base,"THRESHOLD");add(base+1,"RATIO");add(base+4,"KNEE");
    makeGroup("TIMING");add(base+2,"ATTACK");add(base+3,"RELEASE");
    makeGroup("OUTPUT");add(0,"INPUT GAIN");add(1,"OUTPUT MAKEUP");add(base+5,"MIX");add(34+bank,"BAND MAKEUP");
    makeGroup("STEREO");add(base+6,"STEREO LINK");add(42+bank,"STEREO WIDTH");
   }
   updateBandActive();
   resized();repaint();
  }
  void toggleBand(size_t i){auto& v=info.parameters[38+i];v.parameter->beginChangeGesture();v.parameter->setValueNotifyingHost(v.parameter->get()<.5f?1.f:0.f);v.parameter->endChangeGesture();updateBandActive();}
  void updateBandActive(){for(size_t i=0;i<4;++i){const bool on=info.parameters[38+i].parameter->get()>.5f;banks[i].setIndicator(on?juce::Colours::limegreen:juce::Colours::red);banks[i].setToggleState(bank==i,juce::dontSendNotification);}banks[4].setToggleState(bank==4,juce::dontSendNotification);}
  void layoutControlGroups(juce::Rectangle<int> area){
   if(controlGroups.empty())return;
   const int total=juce::jmax(1,int(knobs.size()));int x=area.getX();size_t cumulative=0;
   for(size_t group=0;group<controlGroups.size();++group){const int left=x; cumulative+=controlGroups[group].size();const int right=group+1==controlGroups.size()?area.getRight():area.getX()+area.getWidth()*int(cumulative)/total;groupBounds[group]={left,area.getY(),right-left,area.getHeight()};auto inner=groupBounds[group].reduced(5,3);inner.removeFromTop(18);const int count=int(controlGroups[group].size());for(int j=0;j<count;++j){const int l=inner.getX()+inner.getWidth()*j/count,r=inner.getX()+inner.getWidth()*(j+1)/count;knobs[controlGroups[group][size_t(j)]]->setBounds(l,inner.getY(),r-l,inner.getHeight());}x=right;}
  }
  void timerCallback()override {
   updateBandActive();
   const auto stamp=p.moduleDynamics(instance,4);
   if(stamp==lastStamp){
    for(auto& trace:history)trace[position]={};
    position=(position+1)%300;repaint();return;
   }
   lastStamp=stamp;
   for(uint32_t b=0;b<4;++b){
    const auto packed=p.moduleDynamics(instance,b);
    history[b][position]={peakDb(std::bit_cast<float>(uint32_t(packed>>32))),
                          peakDb(std::bit_cast<float>(uint32_t(packed))),p.gainReduction(instance,b)};
   }
   position=(position+1)%300;repaint();
  }
  PluginProcessor& p;uint64_t instance;PluginProcessor::EditorModuleInfo info;
  juce::Image cap,pointer;size_t bank=3;
  std::function<void(bool)> onFocus,onDeltaListen;bool focused=false,deltaEnabled=false;
  juce::Rectangle<float> plots[3]{};std::array<juce::Rectangle<int>,4> groupBounds{};int expandedPlot=0;
  std::optional<size_t> dragIndex;
  std::array<std::array<Sample,300>,4> history{};
  size_t position=0;uint64_t lastStamp=0;
  float windowSeconds=10,verticalRange=1.f;
  AnalysisHistory moduleHistory;double analyzerRate=44100.;bool haveSpectrum=false,haveWave=false;
  // Keep enough recent samples for the full 20 ms timebase at 48 kHz.
  std::array<float,fftSize> waveBefore{},waveAfter{};
  static constexpr std::array<int,5> bandIds{1,3,5,7,7};
  std::array<BandButton,5> banks;
  std::array<StudioButton,3> zoomButtons{};
  ResetButton analog,bypass;StudioButton deltaButton{"DELTA LISTEN"},focusButton{"MODULE FOCUS"};
  StudioButton removeButton{"REMOVE"};
  juce::ParameterAttachment mode,bypassAttachment;
  std::vector<std::unique_ptr<RotaryParameterControl>> knobs;
  std::vector<std::vector<size_t>> controlGroups;std::vector<juce::String> groupTitles;
 };
 class SpectralEqPanel final:public juce::Component,private juce::Timer {
  static constexpr size_t bandCount=MLP_SPECTRAL_EQ_BAND_COUNT;
  using EditorParam=PluginProcessor::EditorParameterInfo;
  class BandButton final:public StudioButton {
  public:
   BandButton():StudioButton("01"){}
  };
 public:
  SpectralEqPanel(PluginProcessor& processor,PluginProcessor::EditorModuleInfo descriptor,
                  juce::Image metal,juce::Image indicator,std::function<void()> remove,
                  std::function<void(bool)> focus)
   :p(processor),info(std::move(descriptor)),cap(std::move(metal)),pointer(std::move(indicator)),onFocus(std::move(focus)){
   setName("Spectral EQ Panel");
   title.setText("SPECTRAL EQ / 16 BANDS",juce::dontSendNotification);title.setColour(juce::Label::textColourId,juce::Colour(0xffd4e1e8));
   addAndMakeVisible(title);addAndMakeVisible(modeButton);addAndMakeVisible(characterButton);addAndMakeVisible(focusButton);addAndMakeVisible(removeButton);
   modeButton.setName("Spectral EQ Channel Mode");characterButton.setName("Spectral EQ Analog Character");focusButton.setName("Spectral EQ Module Focus");removeButton.setName("Spectral EQ Remove");
   modeButton.setAccent(juce::Colour(0xff58bde8));characterButton.setAccent(juce::Colour(0xff45dc83));focusButton.setAccent(juce::Colour(0xffe3ad60));
   modeButton.loadSkins(p.dataRoot().getChildFile("assets"));characterButton.loadSkins(p.dataRoot().getChildFile("assets"));focusButton.loadSkins(p.dataRoot().getChildFile("assets"));removeButton.loadSkins(p.dataRoot().getChildFile("assets"));
   modeAttachment=std::make_unique<juce::ParameterAttachment>(*info.parameters[MLP_SPECTRAL_EQ_MODE_PARAMETER-1].parameter,[this](float){updateModeLabel();});
   modeAttachment->sendInitialUpdate();
   characterAttachment=std::make_unique<juce::ParameterAttachment>(*info.parameters[MLP_SPECTRAL_EQ_CHARACTER_PARAMETER-1].parameter,[this](float){updateModeLabel();});characterAttachment->sendInitialUpdate();
   modeButton.onClick=[this]{const auto current=int(std::lround(physical(info.parameters[MLP_SPECTRAL_EQ_MODE_PARAMETER-1])));setMode((current+1)%3);};
   characterButton.setTooltip("Digital is constant-Q. Analog is proportional-Q EQ behavior, not hardware circuit emulation.");
   characterButton.onClick=[this]{const auto& parameter=info.parameters[MLP_SPECTRAL_EQ_CHARACTER_PARAMETER-1];const auto current=int(std::lround(physical(parameter)));MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.flags=parameter.flags;characterAttachment->setValueAsCompleteGesture(float(PluginProcessor::normalize(d,current?0:1)));};
   addAndMakeVisible(filterTypeLabel);filterTypeLabel.setText("SELECTED BAND FILTER",juce::dontSendNotification);filterTypeLabel.setColour(juce::Label::textColourId,juce::Colour(0xffaebdc6));
   addAndMakeVisible(filterType);filterType.setName("Spectral EQ Filter Type");filterType.setComponentID("spectral-eq-filter-type");
   for(const auto* item:{"Bell","Low Shelf","High Shelf","High Pass 12 dB/oct","Low Pass 12 dB/oct","Notch"})filterType.addItem(item,filterType.getNumItems()+1);
   filterType.onChange=[this]{const auto& parameter=info.parameters[MLP_SPECTRAL_EQ_FIRST_FILTER_TYPE_PARAMETER-1+selectedBand];const int current=int(std::lround(physical(parameter))),next=filterType.getSelectedId()-1;if(current==next)return;parameter.parameter->beginChangeGesture();adjust(parameter,next);parameter.parameter->endChangeGesture();updateBandIndicators();repaint();};
   focusButton.onClick=[this]{setFocused(!focused);};removeButton.onClick=std::move(remove);
   for(size_t i=0;i<bands.size();++i){
    auto& button=bands[i];button.setButtonText(juce::String(int(i+1)).paddedLeft('0',2));
    button.setName(juce::String("Spectral EQ Band ")+juce::String(int(i+1)).paddedLeft('0',2));
    button.setAccent(bandAccent(int(i%8)));button.onClick=[this,i]{selectBand(i);};addAndMakeVisible(button);
    button.loadSkins(p.dataRoot().getChildFile("assets"));
   }
   addAndMakeVisible(curveHint);
   curveHint.setText("Drag nodes: frequency / gain    Wheel: Q    Green: active curve   Red: neutral Bell / Shelf",juce::dontSendNotification);
   curveHint.setColour(juce::Label::textColourId,juce::Colour(0xff9fb0bb));
   rebuildBandControls();removeButton.onClick=std::move(remove);startTimerHz(30);
  }
  ~SpectralEqPanel()override{stopTimer();finishGesture();}
  void setFocused(bool value){focused=value;focusButton.setButtonText(focused?"EXIT FOCUS":"MODULE FOCUS");focusButton.setIndicator(focused?juce::Colour(0xffe3ad60):juce::Colour(0xff59656d));if(onFocus)onFocus(focused);}
  void resized()override{
   auto area=getLocalBounds().reduced(7,5);auto header=area.removeFromTop(28);
   removeButton.setBounds(header.removeFromRight(98).reduced(2,1));focusButton.setBounds(header.removeFromRight(112).reduced(2,1));characterButton.setBounds(header.removeFromRight(108).reduced(2,1));modeButton.setBounds(header.removeFromRight(96).reduced(2,1));title.setBounds(header);
   auto bandRow=area.removeFromTop(27);
   for(size_t i=0;i<bands.size();++i){const int left=bandRow.getX()+bandRow.getWidth()*int(i)/int(bands.size()),right=bandRow.getX()+bandRow.getWidth()*int(i+1)/int(bands.size());bands[i].setBounds(left,bandRow.getY(),right-left,bandRow.getHeight());}
   auto typeRow=area.removeFromTop(25);filterTypeLabel.setBounds(typeRow.removeFromLeft(162));filterType.setBounds(typeRow.removeFromLeft(202).reduced(2,1));
   area.removeFromBottom(19);auto controls=area.removeFromBottom(juce::jlimit(86,148,area.getHeight()*38/100));
   const int gap=4;
   for(size_t i=0;i<bandKnobs.size();++i){const int left=controls.getX()+controls.getWidth()*int(i)/3,right=controls.getX()+controls.getWidth()*int(i+1)/3;bandKnobs[i]->setBounds(left,controls.getY(),right-left-gap,controls.getHeight());}
   plot=area.reduced(2,2).toFloat();curveHint.setBounds(getLocalBounds().removeFromBottom(18).reduced(10,0));
  }
  void paint(juce::Graphics& g)override{
   displayFrame(g,plot);auto graph=graphArea();if(graph.getWidth()<10||graph.getHeight()<10)return;
   g.setFont(juce::FontOptions(9.f,juce::Font::bold));
   for(int db=-18;db<=18;db+=6){const float y=yAt(graph,float(db));g.setColour(db==0?juce::Colour(0xff667984):juce::Colour(0xff263844));g.drawHorizontalLine(int(y),graph.getX(),graph.getRight());g.setColour(juce::Colour(0xff9aabb5));g.drawFittedText(juce::String(db),juce::Rectangle<int>(int(plot.getX()+2),int(y)-6,34,12),juce::Justification::centredRight,1,.7f);}
   constexpr std::array<float,10> ticks{20,50,100,200,500,1000,2000,5000,10000,20000};
   for(float hz:ticks){const float x=xAt(graph,hz);g.setColour(juce::Colour(0xff243642));g.drawVerticalLine(int(x),graph.getY(),graph.getBottom());g.setColour(juce::Colour(0xff9aabb5));g.drawFittedText(hz>=1000?juce::String(hz/1000,0)+"k":juce::String(int(hz)),juce::Rectangle<int>(int(x)-22,int(graph.getBottom()+2),44,12),juce::Justification::centred,1,.7f);}
   drawLiveSpectrum(g,graph);
   juce::Path response;constexpr int samples=256;
   for(int i=0;i<samples;++i){const float fraction=float(i)/float(samples-1),hz=20.f*std::pow(1000.f,fraction);double db=0.;for(size_t band=0;band<bands.size();++band)db+=bandDb(band,hz);const auto point=juce::Point<float>(xAt(graph,hz),yAt(graph,float(std::clamp(db,-18.,18.))));if(i==0)response.startNewSubPath(point);else response.lineTo(point);}
   g.setColour(juce::Colour(0xff58bde8));strokeContinuousTrace(g,response,2.f);
   for(size_t band=0;band<bands.size();++band){const auto frequency=physical(info.parameters[band*3]);const auto point=juce::Point<float>(xAt(graph,frequency),yAt(graph,bandGain(band)));const auto colour=bandAccent(int(band%8));g.setColour(colour.withAlpha(band==selectedBand?.32f:.15f));g.fillEllipse(juce::Rectangle<float>(band==selectedBand?18.f:12.f,band==selectedBand?18.f:12.f).withCentre(point));g.setColour(colour);g.drawEllipse(juce::Rectangle<float>(band==selectedBand?11.f:7.f,band==selectedBand?11.f:7.f).withCentre(point),band==selectedBand?2.f:1.f);}
   auto label=plot.toNearestInt().reduced(8,4).removeFromTop(14);g.setColour(juce::Colour(0xffd5e1e7));g.drawFittedText("LIVE IN / OUT SPECTRUM (dBFS)  +  EQ TARGET RESPONSE (dB)",label,juce::Justification::centredLeft,1,.7f);
  }
  void acceptAnalysis(const AnalysisFrame& frame){if(!moduleHistory.accept(frame))return;analyzerRate=frame.sampleRate;haveSpectrum=true;repaint();}
  void mouseDown(const juce::MouseEvent& event)override{
   const auto graph=graphArea();if(!graph.contains(event.position))return;
   const auto hit=nearestBand(event.position,graph);if(hit>=bands.size())return;
   selectBand(hit);finishGesture();dragIndex=hit;
   auto& frequency=info.parameters[hit*3];auto& gain=info.parameters[hit*3+1];
   if(event.mods.isRightButtonDown()){frequency.parameter->beginChangeGesture();gain.parameter->beginChangeGesture();adjust(frequency,frequency.neutral);adjust(gain,gain.neutral);frequency.parameter->endChangeGesture();gain.parameter->endChangeGesture();dragIndex.reset();repaint();return;}
   frequency.parameter->beginChangeGesture();gain.parameter->beginChangeGesture();updateNode(event.position,graph);
  }
  void mouseDrag(const juce::MouseEvent& event)override{if(dragIndex)updateNode(event.position,graphArea());}
  void mouseUp(const juce::MouseEvent&)override{finishGesture();}
  void mouseWheelMove(const juce::MouseEvent& event,const juce::MouseWheelDetails& wheel)override{
   if(!graphArea().contains(event.position))return;auto& q=info.parameters[selectedBand*3+2];const auto old=physical(q);q.parameter->beginChangeGesture();adjust(q,std::clamp(double(old)*std::exp(-wheel.deltaY*.12),.1,12.));q.parameter->endChangeGesture();repaint();
  }
 private:
  void drawLiveSpectrum(juce::Graphics& g,juce::Rectangle<float> graph){
   if(!haveSpectrum){g.setColour(juce::Colour(0xff9aabb5));g.setFont(juce::FontOptions(10.f));g.drawFittedText("WAITING FOR EQ AUDIO",graph.toNearestInt(),juce::Justification::centred,1);return;}
   const double rate=std::max(8000.,analyzerRate),hi=std::min(20000.,rate*.5);
   const auto ySpectrum=[&](float db){return graph.getBottom()-graph.getHeight()*juce::jlimit(0.f,1.f,(db+96.f)/96.f);};
   for(float db:{-96.f,-72.f,-48.f,-24.f,0.f}){const float y=ySpectrum(db);g.setColour(juce::Colour(0xffc59d72).withAlpha(.65f));g.setFont(juce::FontOptions(8.f));g.drawFittedText(juce::String(int(db)),juce::Rectangle<int>(int(plot.getRight()-37),int(y)-5,32,10),juce::Justification::centredRight,1);}
   std::array<juce::Path,2> paths;constexpr int points=400;
   for(int i=0;i<points;++i){const double hz=20.*std::pow(hi/20.,double(i)/(points-1));const float x=graph.getX()+graph.getWidth()*float(i)/float(points-1);for(size_t stream=0;stream<paths.size();++stream){const juce::Point<float> point{x,ySpectrum(spectrumDbForDisplay(moduleHistory.spectra[stream],hz*fftSize/rate))};if(i==0)paths[stream].startNewSubPath(point);else paths[stream].lineTo(point);}}
   auto fill=paths[1];fill.lineTo(graph.getBottomRight());fill.lineTo(graph.getBottomLeft());fill.closeSubPath();g.setColour(juce::Colour(0xff73d6ac).withAlpha(.09f));g.fillPath(fill);
   g.setColour(juce::Colour(0xffe3ad60).withAlpha(.8f));strokeContinuousTrace(g,paths[0],1.15f);g.setColour(juce::Colour(0xff73d6ac).withAlpha(.95f));strokeContinuousTrace(g,paths[1],1.5f);
   g.setFont(juce::FontOptions(8.f));g.setColour(juce::Colour(0xffe3ad60));g.drawText("IN",int(graph.getX()+5),int(graph.getY()+3),22,12,juce::Justification::left);g.setColour(juce::Colour(0xff73d6ac));g.drawText("OUT",int(graph.getX()+28),int(graph.getY()+3),30,12,juce::Justification::left);
  }
  static float physical(const EditorParam& parameter){MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.flags=parameter.flags;return float(automationValue(d,parameter.parameter->get()));}
  static void adjust(const EditorParam& parameter,double value){MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.flags=parameter.flags;parameter.parameter->setValueNotifyingHost(float(PluginProcessor::normalize(d,value)));}
  std::unique_ptr<RotaryParameterControl> makeControl(uint32_t index){const auto parameter=info.parameters[index];return std::make_unique<RotaryParameterControl>(*parameter.parameter,parameter.neutral,cap,pointer,juce::Colour(0xff58bde8),parameter.name,[parameter](float normalized){MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.flags=parameter.flags;const auto value=automationValue(d,normalized);return juce::String(value,parameter.unit=="Hz"?0:1)+(parameter.unit.isEmpty()?juce::String():" "+parameter.unit);});}
  void rebuildBandControls(){for(auto& control:bandKnobs)removeChildComponent(control.get());bandKnobs.clear();for(size_t parameter=0;parameter<3;++parameter)bandKnobs.push_back(makeControl(uint32_t(selectedBand*3+parameter)));for(auto& control:bandKnobs)addAndMakeVisible(*control);typeAttachment.reset();const auto parameter=info.parameters[MLP_SPECTRAL_EQ_FIRST_FILTER_TYPE_PARAMETER-1+selectedBand];typeAttachment=std::make_unique<juce::ParameterAttachment>(*parameter.parameter,[this,parameter](float normalized){MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.flags=parameter.flags;filterType.setSelectedId(int(std::lround(automationValue(d,normalized)))+1,juce::dontSendNotification);});typeAttachment->sendInitialUpdate();resized();}
  void selectBand(size_t band){selectedBand=std::min(band,bands.size()-1);rebuildBandControls();updateBandIndicators();repaint();}
  void updateBandIndicators(){for(size_t i=0;i<bands.size();++i){bands[i].setToggleState(i==selectedBand,juce::dontSendNotification);const int type=int(std::lround(physical(info.parameters[MLP_SPECTRAL_EQ_FIRST_FILTER_TYPE_PARAMETER-1+i])));const bool gainFilter=type<=MLP_SPECTRAL_EQ_HIGH_SHELF;const bool active=gainFilter?std::abs(physical(info.parameters[i*3+1]))>.001f:type>=MLP_SPECTRAL_EQ_HIGH_PASS;bands[i].setIndicator(active?juce::Colours::limegreen:juce::Colours::red);if(i==selectedBand&&bandKnobs.size()==3){bandKnobs[1]->setEnabled(gainFilter);bandKnobs[1]->setName(gainFilter?info.parameters[i*3+1].name:"Gain not used");}}}
  void setMode(int value){const auto& parameter=info.parameters[MLP_SPECTRAL_EQ_MODE_PARAMETER-1];MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.flags=parameter.flags;modeAttachment->setValueAsCompleteGesture(float(PluginProcessor::normalize(d,value)));}
  void updateModeLabel(){static constexpr const char* labels[]{"STEREO","MID","SIDE"};const int value=juce::jlimit(0,2,int(std::lround(physical(info.parameters[MLP_SPECTRAL_EQ_MODE_PARAMETER-1]))));modeButton.setButtonText(labels[value]);const bool analog=physical(info.parameters[MLP_SPECTRAL_EQ_CHARACTER_PARAMETER-1])>.5f;characterButton.setButtonText(analog?"ANALOG Q":"DIGITAL Q");characterButton.setIndicator(analog?juce::Colour(0xff45dc83):juce::Colour(0xffdb6262));repaint();}
  juce::Rectangle<float> graphArea()const{return plot.reduced(43,19).withTrimmedBottom(13);}
  static float xAt(juce::Rectangle<float> area,float hz){return area.getX()+area.getWidth()*std::log(std::clamp(hz,20.f,20000.f)/20.f)/std::log(1000.f);}
  static float yAt(juce::Rectangle<float> area,float db){return area.getY()+(18.f-std::clamp(db,-18.f,18.f))*area.getHeight()/36.f;}
  double bandDb(size_t band,float hz)const{
   const auto frequency=double(physical(info.parameters[band*3])),gain=double(physical(info.parameters[band*3+1])),q=double(physical(info.parameters[band*3+2]));
   const int type=int(std::lround(physical(info.parameters[MLP_SPECTRAL_EQ_FIRST_FILTER_TYPE_PARAMETER-1+band])));
   const bool analog=physical(info.parameters[MLP_SPECTRAL_EQ_CHARACTER_PARAMETER-1])>.5f;
   const auto rate=std::max(8000.,p.getSampleRate());
   return 20.*std::log10(std::max(1e-9,mlp::spectral_eq::magnitude(mlp::spectral_eq::design(rate,frequency,gain,q,type,analog),rate,hz)));
  }
  size_t nearestBand(juce::Point<float> point,juce::Rectangle<float> graph)const{
   size_t nearest=bands.size();float distance=14.f;
   for(size_t i=0;i<bands.size();++i){const auto node=juce::Point<float>(xAt(graph,physical(info.parameters[i*3])),yAt(graph,bandGain(i)));const float current=node.getDistanceFrom(point);if(current<distance){distance=current;nearest=i;}}
   return nearest;
  }
  float bandGain(size_t band)const{const int type=int(std::lround(physical(info.parameters[MLP_SPECTRAL_EQ_FIRST_FILTER_TYPE_PARAMETER-1+band])));return type<=MLP_SPECTRAL_EQ_HIGH_SHELF?physical(info.parameters[band*3+1]):0.f;}
  void updateNode(juce::Point<float> point,juce::Rectangle<float> graph){
   auto& frequency=info.parameters[*dragIndex*3];auto& gain=info.parameters[*dragIndex*3+1];const auto x=std::clamp((point.x-graph.getX())/std::max(1.f,graph.getWidth()),0.f,1.f),y=std::clamp((point.y-graph.getY())/std::max(1.f,graph.getHeight()),0.f,1.f);adjust(frequency,20.*std::pow(1000.,x));const int type=int(std::lround(physical(info.parameters[MLP_SPECTRAL_EQ_FIRST_FILTER_TYPE_PARAMETER-1+*dragIndex])));if(type<=MLP_SPECTRAL_EQ_HIGH_SHELF)adjust(gain,18.-36.*y);repaint();
  }
  void finishGesture(){if(!dragIndex)return;info.parameters[*dragIndex*3].parameter->endChangeGesture();info.parameters[*dragIndex*3+1].parameter->endChangeGesture();dragIndex.reset();}
  void timerCallback()override{updateBandIndicators();repaint();}
  PluginProcessor& p;PluginProcessor::EditorModuleInfo info;juce::Image cap,pointer;
  juce::Label title,curveHint,filterTypeLabel;juce::ComboBox filterType;std::array<BandButton,bandCount> bands{};StudioButton modeButton{"STEREO"},characterButton{"DIGITAL Q"},focusButton{"MODULE FOCUS"},removeButton{"REMOVE"};
  std::unique_ptr<juce::ParameterAttachment> modeAttachment,characterAttachment,typeAttachment;std::vector<std::unique_ptr<RotaryParameterControl>> bandKnobs;
  juce::Rectangle<float> plot{};std::optional<size_t> dragIndex;size_t selectedBand=0;bool focused=false;std::function<void(bool)> onFocus;
  AnalysisHistory moduleHistory;double analyzerRate=44100.;bool haveSpectrum=false;
 };
 class DynamicEqPanel final:public juce::Component,private juce::Timer {
  static constexpr size_t bandCount=MLP_DYNAMIC_EQ_BAND_COUNT;
  static constexpr std::array<juce::uint32,bandCount> bandColours{
   0xffe7bb6a,0xff82dfcd,0xffb6a0ff,0xfff48ea1,0xff73c9f4,0xffc6df77,0xffdf9ded,0xffffa77d};
  class SliderLookAndFeel final:public juce::LookAndFeel_V4 {
  public:
   void drawLinearSlider(juce::Graphics& g,int x,int y,int width,int height,float position,float,float,
                         juce::Slider::SliderStyle style,juce::Slider& slider)override{
    if(style!=juce::Slider::LinearHorizontal){juce::LookAndFeel_V4::drawLinearSlider(g,x,y,width,height,position,0.f,1.f,style,slider);return;}
    const auto bounds=juce::Rectangle<float>(float(x),float(y),float(width),float(height));
    const float centre=bounds.getCentreY(),left=bounds.getX()+5.f,right=bounds.getRight()-5.f;
    const auto colour=slider.findColour(juce::Slider::trackColourId);
    g.setColour(juce::Colour(0xff28343c));g.fillRoundedRectangle(left,centre-3.f,right-left,6.f,3.f);
    g.setColour(colour.withAlpha(slider.isEnabled()?.82f:.24f));g.fillRoundedRectangle(left,centre-2.f,juce::jmax(0.f,position-left),4.f,2.f);
    const auto knob=juce::Rectangle<float>(16.f,16.f).withCentre({position,centre});
    g.setColour(colour.withAlpha(.16f));g.fillEllipse(knob.expanded(5.f));
    g.setColour(juce::Colour(0xff111920));g.fillEllipse(knob.expanded(1.5f));
    g.setColour(slider.isEnabled()?colour:juce::Colour(0xff64717a));g.fillEllipse(knob);
    g.setColour(juce::Colour(0xffe9f2f6).withAlpha(.9f));g.fillEllipse(knob.withSizeKeepingCentre(5.f,5.f));
   }
  };
  struct SliderControl {
   juce::Label label,readout;
   juce::Slider slider;
   std::unique_ptr<juce::SliderParameterAttachment> attachment;
  };
 public:
  DynamicEqPanel(PluginProcessor& processor,uint64_t id,PluginProcessor::EditorModuleInfo descriptor,juce::Image,juce::Image,std::function<void()> remove,std::function<void(bool)> focus)
   :p(processor),instance(id),info(std::move(descriptor)),onFocus(std::move(focus)){
   setName("Dynamic EQ Panel");
   title.setText("DYNAMIC EQ",juce::dontSendNotification);title.setColour(juce::Label::textColourId,juce::Colour(0xffedf3f6));title.setFont(juce::FontOptions(22.f));addAndMakeVisible(title);
   removeButton.setName("Dynamic EQ Remove");removeButton.onClick=std::move(remove);removeButton.loadSkins(p.dataRoot().getChildFile("assets"));addAndMakeVisible(removeButton);
   focusButton.setName("Dynamic EQ Module Focus");focusButton.loadSkins(p.dataRoot().getChildFile("assets"));focusButton.onClick=[this]{setFocused(!focused);};addAndMakeVisible(focusButton);
   bandSelector.setName("Dynamic EQ Band Selector");bandSelector.setTextWhenNothingSelected("Select band");bandSelector.addItemList({"Band 1","Band 2","Band 3","Band 4","Band 5","Band 6","Band 7","Band 8"},1);bandSelector.setSelectedId(1,juce::dontSendNotification);
   for(auto colour:{juce::ComboBox::backgroundColourId,juce::ComboBox::buttonColourId})bandSelector.setColour(colour,juce::Colour(0xff242a33));
   bandSelector.setColour(juce::ComboBox::textColourId,juce::Colour(0xffe5edf1));bandSelector.setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff313a44));addAndMakeVisible(bandSelector);
   bandSelector.onChange=[this]{selectBand(size_t(juce::jmax(0,bandSelector.getSelectedId()-1)));};
   bandActive.setName("Dynamic EQ Band Active");bandActive.setButtonText("BAND ACTIVE");bandActive.setClickingTogglesState(true);bandActive.setAccent(juce::Colour(0xff59c8b7));bandActive.loadSkins(p.dataRoot().getChildFile("assets"));addAndMakeVisible(bandActive);
   bandActive.onClick=[this]{updateBandEnabled();};
   actionReadout.setName("Dynamic EQ Band 01 Action Readout");actionReadout.setColour(juce::Label::textColourId,juce::Colour(bandColours[0]));actionReadout.setFont(juce::FontOptions(13.f,juce::Font::bold));addAndMakeVisible(actionReadout);
   for(size_t i=0;i<controls.size();++i){auto& c=controls[i];c.label.setColour(juce::Label::textColourId,juce::Colour(0xffacb8c5));c.label.setFont(juce::FontOptions(12.f));c.readout.setColour(juce::Label::textColourId,juce::Colour(0xffe5edf1));c.readout.setFont(juce::FontOptions(12.f));c.readout.setJustificationType(juce::Justification::centredRight);c.slider.setSliderStyle(juce::Slider::LinearHorizontal);c.slider.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);c.slider.setRange(0.,1.,0.);c.slider.setLookAndFeel(&sliderLook);c.slider.setColour(juce::Slider::trackColourId,juce::Colour(bandColours[0]));c.slider.setName("Dynamic EQ Band 01 "+fieldName(uint32_t(i)));c.label.setName("Dynamic EQ Band 01 "+fieldName(uint32_t(i))+" Label");c.readout.setName("Dynamic EQ Band 01 "+fieldName(uint32_t(i))+" Value");addAndMakeVisible(c.label);addAndMakeVisible(c.slider);addAndMakeVisible(c.readout);c.slider.onValueChange=[this,i]{updateReadout(i);repaint();};}
   selectBand(0);startTimerHz(30);
  }
  ~DynamicEqPanel()override{stopTimer();if(bandAttachment)bandAttachment.reset();for(auto& c:controls){c.attachment.reset();c.slider.setLookAndFeel(nullptr);}}
  void setFocused(bool value){focused=value;focusButton.setButtonText(focused?"EXIT FOCUS":"MODULE FOCUS");focusButton.setIndicator(focused?juce::Colour(0xffe3ad60):juce::Colour(0xff59656d));if(onFocus)onFocus(focused);}
  void resized()override{
   auto area=getLocalBounds().reduced(14,9);auto header=area.removeFromTop(36);removeButton.setBounds(header.removeFromRight(96).reduced(2,1));focusButton.setBounds(header.removeFromRight(116).reduced(2,1));title.setBounds(header);
   auto right=area.removeFromRight(juce::jlimit(330,430,area.getWidth()*30/100));area.removeFromRight(14);plot=area.reduced(0,0).toFloat();rightPanel=right.toFloat();
   auto controlArea=right.reduced(16,15);auto bandRow=controlArea.removeFromTop(38);bandSelector.setBounds(bandRow.removeFromLeft(bandRow.getWidth()*55/100).reduced(1,3));bandActive.setBounds(bandRow.reduced(4,3));
   controlArea.removeFromTop(18);
   const int rowHeight=controlArea.getHeight()/int(controls.size());
   for(size_t i=0;i<controls.size();++i){auto row=controlArea.removeFromTop(rowHeight).reduced(0,2);auto top=row.removeFromTop(19);controls[i].label.setBounds(top.removeFromLeft(row.getWidth()*58/100));controls[i].readout.setBounds(top);controls[i].slider.setBounds(row.reduced(2,0));}
   auto actionBounds=plot.toNearestInt().reduced(20,16).removeFromTop(23);actionReadout.setBounds(actionBounds.removeFromRight(285));
  }
  void paint(juce::Graphics& g)override{
   g.fillAll(juce::Colour(0xff101319));g.setColour(juce::Colour(0xff1a1e27));g.fillRoundedRectangle(plot,18.f);g.fillRoundedRectangle(rightPanel,18.f);
   auto graph=plot.reduced(30,54).withTrimmedBottom(86);if(graph.getWidth()<80||graph.getHeight()<80)return;
   constexpr float spanDb=12.f;auto yAt=[&](float db){return graph.getCentreY()-juce::jlimit(-spanDb,spanDb,db)*graph.getHeight()/(2.f*spanDb);};
   const double rate=std::clamp(p.getSampleRate(),8000.,768000.),nyquist=std::min(20000.,rate*.5);
   const auto xAt=[&](double hz){return graph.getX()+graph.getWidth()*float(std::log(std::clamp(hz,20.,nyquist)/20.)/std::log(nyquist/20.));};
   for(int db=-12;db<=12;db+=6){const float y=yAt(float(db));g.setColour(db==0?juce::Colour(0xff8793a0).withAlpha(.55f):juce::Colour(0xff8793a0).withAlpha(.20f));g.drawHorizontalLine(int(y),graph.getX(),graph.getRight());g.setColour(juce::Colour(0xffb2bdc8));g.setFont(juce::FontOptions(10.f));g.drawFittedText(juce::String(db),juce::Rectangle<int>(int(plot.getX()+5),int(y)-7,23,14),juce::Justification::centredRight,1);}
   constexpr std::array<double,10> ticks{20,50,100,200,500,1000,2000,5000,10000,20000};for(double hz:ticks)if(hz<=nyquist){const float x=xAt(hz);g.setColour(juce::Colour(0xff8793a0).withAlpha(.14f));g.drawVerticalLine(int(x),graph.getY(),graph.getBottom());g.setColour(juce::Colour(0xffb2bdc8));g.setFont(juce::FontOptions(10.f));g.drawFittedText(hz>=1000?juce::String(hz/1000.,hz>=10000?0:1)+" kHz":juce::String(int(hz))+" Hz",juce::Rectangle<int>(int(x)-28,int(graph.getBottom()+5),56,15),juce::Justification::centred,1);}
   g.setColour(juce::Colour(0xffabb6c3));g.setFont(juce::FontOptions(13.f));g.drawText("LIVE FILTER RESPONSE   /   GOLD: SELECTED BAND",int(plot.getX()+20),int(plot.getY()+14),int(plot.getWidth()-40),22,juce::Justification::left);
   juce::Path aggregate;std::array<juce::Path,bandCount> individual;constexpr int points=320;
   for(int point=0;point<points;++point){const double hz=20.*std::pow(nyquist/20.,double(point)/double(points-1));double totalDb=0.;
    for(size_t band=0;band<bandCount;++band){const uint32_t first=uint32_t(band*8);const bool enabled=physical(info.parameters[first+7])>.5f;const double frequency=physical(info.parameters[first]),q=physical(info.parameters[first+2]),staticGain=enabled?physical(info.parameters[first+1]):0.;const double gain=std::clamp(staticGain+double(liveAction[band]),-24.,24.);const auto coefficients=mlp::spectral_eq::design(rate,frequency,gain,q,MLP_SPECTRAL_EQ_BELL,false);const double db=20.*std::log10(std::max(1.e-9,mlp::spectral_eq::magnitude(coefficients,rate,hz)));totalDb+=db;const auto location=juce::Point<float>(xAt(hz),yAt(float(db)));if(point==0)individual[band].startNewSubPath(location);else individual[band].lineTo(location);}
    const auto location=juce::Point<float>(xAt(hz),yAt(float(totalDb)));if(point==0)aggregate.startNewSubPath(location);else aggregate.lineTo(location);
   }
   g.setColour(juce::Colour(0xff63d6c0));strokeContinuousTrace(g,aggregate,2.2f);
   for(size_t band=0;band<bandCount;++band){const bool selected=band==selectedBand;const bool enabled=physical(info.parameters[band*8+7])>.5f;const auto colour=selected?juce::Colour(0xffe7bb6a):juce::Colour(bandColours[band]);g.setColour(colour.withAlpha(selected?1.f:enabled?.74f:.27f));strokeContinuousTrace(g,individual[band],selected?2.f:1.2f);}
   auto legend=plot.toNearestInt().reduced(18,10);legend.removeFromTop(legend.getHeight()-48);for(size_t band=0;band<bandCount;++band){const int col=int(band%4),row=int(band/4);const auto cell=juce::Rectangle<int>(legend.getX()+col*legend.getWidth()/4,legend.getY()+row*22,legend.getWidth()/4,20);const auto color=juce::Colour(bandColours[band]);g.setColour(color);g.fillEllipse(float(cell.getX()+2),float(cell.getY()+7),6.f,6.f);g.setColour(color.withAlpha(.9f));g.setFont(juce::FontOptions(10.f));g.drawFittedText("BAND "+juce::String(int(band+1))+"  "+juce::String(liveAction[band],1)+" dB dynamic",cell.withTrimmedLeft(12),juce::Justification::centredLeft,1,.7f);}
   g.setColour(juce::Colour(0xffaeb9c4));g.setFont(juce::FontOptions(10.f));g.drawText("NYQUIST  "+juce::String(nyquist,0)+" Hz",int(graph.getRight()-140),int(graph.getBottom()+21),140,14,juce::Justification::right);
  }
 private:
  static juce::String fieldName(uint32_t index){static constexpr const char* names[]{"Frequency","Static Gain","Q","Threshold","Dynamic Range","Attack","Release"};return names[std::min(index,6u)];}
  static float physical(const PluginProcessor::EditorParameterInfo& parameter){MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.flags=parameter.flags;return float(automationValue(d,parameter.parameter->get()));}
  static float physical(const PluginProcessor::EditorParameterInfo& parameter,float normalized){MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.flags=parameter.flags;return float(automationValue(d,normalized));}
  static juce::String format(const PluginProcessor::EditorParameterInfo& parameter,float normalized){MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.flags=parameter.flags;const double value=automationValue(d,normalized);const int decimals=parameter.unit=="Hz"?0:parameter.name=="Q"?2:1;return juce::String(value,decimals)+(parameter.unit.isEmpty()?juce::String():" "+parameter.unit);}
  void selectBand(size_t band){selectedBand=std::min(band,bandCount-1);if(bandSelector.getSelectedId()!=int(selectedBand+1))bandSelector.setSelectedId(int(selectedBand+1),juce::dontSendNotification);bandActive.setAccent(juce::Colour(bandColours[selectedBand]));bandAttachment.reset();bandAttachment=std::make_unique<juce::ButtonParameterAttachment>(*info.parameters[selectedBand*8+7].parameter,bandActive);bandAttachment->sendInitialUpdate();for(size_t i=0;i<controls.size();++i){auto& c=controls[i];c.attachment.reset();const auto& parameter=info.parameters[selectedBand*8+i];const auto name="Dynamic EQ Band "+juce::String(int(selectedBand+1)).paddedLeft('0',2)+" "+fieldName(uint32_t(i));c.label.setText(fieldName(uint32_t(i)),juce::dontSendNotification);c.label.setName(name+" Label");c.readout.setName(name+" Value");c.slider.setName(name);c.slider.setColour(juce::Slider::trackColourId,juce::Colour(bandColours[selectedBand]));c.attachment=std::make_unique<juce::SliderParameterAttachment>(*parameter.parameter,c.slider);c.attachment->sendInitialUpdate();updateReadout(i);}actionReadout.setName("Dynamic EQ Band "+juce::String(int(selectedBand+1)).paddedLeft('0',2)+" Action Readout");actionReadout.setColour(juce::Label::textColourId,juce::Colour(bandColours[selectedBand]));updateBandEnabled();updateActionReadout();repaint();}
  void updateReadout(size_t index){if(index>=controls.size())return;const auto& parameter=info.parameters[selectedBand*8+index];controls[index].readout.setText(format(parameter,float(controls[index].slider.getValue())),juce::dontSendNotification);}
  void updateBandEnabled(){const bool enabled=physical(info.parameters[selectedBand*8+7])>.5f;bandActive.setToggleState(enabled,juce::dontSendNotification);bandActive.setIndicator(enabled?juce::Colours::limegreen:juce::Colours::red);bandActive.setTooltip(enabled?"Band active — click to disable":"Band inactive — click to enable");}
  void updateActionReadout(){const float action=liveAction[selectedBand];actionReadout.setText("BAND "+juce::String(int(selectedBand+1))+"  |  DYNAMIC ACTION  "+juce::String(action,2)+" dB",juce::dontSendNotification);}
  void timerCallback()override{for(size_t i=0;i<bandCount;++i)liveAction[i]=p.dynamicEqActivity(instance,uint32_t(i));updateBandEnabled();updateActionReadout();repaint();}
  PluginProcessor& p;uint64_t instance;PluginProcessor::EditorModuleInfo info;SliderLookAndFeel sliderLook;juce::Label title,actionReadout;juce::ComboBox bandSelector;StudioButton bandActive{"BAND ACTIVE"},focusButton{"MODULE FOCUS"},removeButton{"REMOVE"};std::array<SliderControl,7> controls{};std::unique_ptr<juce::ButtonParameterAttachment> bandAttachment;std::array<float,bandCount> liveAction{};size_t selectedBand=0;bool focused=false;std::function<void(bool)> onFocus;juce::Rectangle<float> plot{},rightPanel{};
 };
 class StereoPanel final:public juce::Component,private juce::Timer {
 public:
  StereoPanel(PluginProcessor& processor,uint64_t id,PluginProcessor::EditorModuleInfo descriptor,
              std::function<void()> remove,std::function<void(bool)> focus)
   :p(processor),instance(id),info(std::move(descriptor)),onFocus(std::move(focus)),
    bypassAttachment(*info.parameters[13].parameter,[this](float value){
     bypass.setToggleState(value>.5f,juce::dontSendNotification);
     bypass.setButtonText(value>.5f?"BYPASSED":"ACTIVE");
     bypass.setIndicator(value>.5f?juce::Colours::red:juce::Colours::limegreen);
    }){
   setName("Stereo Architect Panel");
   setOpaque(true);
   scopeBand.setButtonText("FULL");scopeBand.setClickingTogglesState(true);scopeBand.onClick=[this]{scopeBand.setButtonText(scopeBand.getToggleState()?"BAND":"FULL");repaint();};addAndMakeVisible(scopeBand);
   addAndMakeVisible(bypass);addAndMakeVisible(removeButton);addAndMakeVisible(modeButton);addAndMakeVisible(stereoizeButton);addAndMakeVisible(monoCompatibilityButton);
   modeButton.setName("Stereo Mode");stereoizeButton.setName("Stereoize Enable");monoCompatibilityButton.setName("Mono Compatibility");
   focusButton.setName("Stereo Architect Module Focus");
   focusButton.setTooltip("Open Stereo Architect across the full plug-in window.");
   focusButton.onClick=[this]{
    focused=!focused;
    focusButton.setButtonText(focused?"EXIT FOCUS":"FOCUS");
    focusButton.setIndicator(juce::Colour(focused?0xffe3ad60:0xff58bde8));
    if(onFocus)onFocus(focused);
   };
   focusButton.setIndicator(juce::Colour(0xff58bde8));
   addAndMakeVisible(focusButton);
   for(auto* button:{&scopeBand,&monoCompatibilityButton,&stereoizeButton,&modeButton,&bypass,&focusButton,&removeButton})
    button->loadSkins(p.dataRoot().getChildFile("assets"));
   if(info.parameters.size()>14){
    modeAttachment=std::make_unique<juce::ParameterAttachment>(*info.parameters[14].parameter,[this](float){
     static constexpr const char* labels[]{"NATURAL","WIDE","ULTRA"};
     const int mode=juce::jlimit(0,2,int(std::lround(physical(info.parameters[14]))));
     modeButton.setButtonText(labels[mode]);repaint();
    });
    modeAttachment->sendInitialUpdate();
   }else modeButton.setVisible(false);
   modeButton.onClick=[this]{
    if(modeAttachment){
     const int mode=int(std::lround(physical(info.parameters[14])));
     auto* parameter=info.parameters[14].parameter;
     parameter->beginChangeGesture();adjust(info.parameters[14],double((mode+1)%3));parameter->endChangeGesture();
    }
   };
   if(info.parameters.size()>=27){
    stereoizeAttachment=std::make_unique<juce::ParameterAttachment>(*info.parameters[22].parameter,[this](float value){
     stereoizeButton.setButtonText(value>.5f?"STEREOIZE ON":"STEREOIZE OFF");
     stereoizeButton.setToggleState(value>.5f,juce::dontSendNotification);
     stereoizeButton.setIndicator(value>.5f?juce::Colours::limegreen:juce::Colours::red);
    });
    stereoizeAttachment->sendInitialUpdate();
   }else stereoizeButton.setVisible(false);
   stereoizeButton.onClick=[this]{
    if(stereoizeAttachment){const auto value=physical(info.parameters[22]);stereoizeAttachment->setValueAsCompleteGesture(value>.5f?0.f:1.f);}
   };
   if(info.parameters.size()>=28){
    monoCompatibilityAttachment=std::make_unique<juce::ParameterAttachment>(*info.parameters[27].parameter,[this](float value){
     const bool mono=value>.5f;monoCompatibilityButton.setButtonText(mono?"MONO ON":"MONO OFF");monoCompatibilityButton.setToggleState(mono,juce::dontSendNotification);monoCompatibilityButton.setIndicator(mono?juce::Colours::limegreen:juce::Colours::red);
    });monoCompatibilityAttachment->sendInitialUpdate();
    monoCompatibilityButton.setTooltip("ON folds the module output to dual mono for a direct mono-compatibility check. OFF keeps the processed stereo output.");
    monoCompatibilityButton.onClick=[this]{if(monoCompatibilityAttachment){const auto value=physical(info.parameters[27]);monoCompatibilityAttachment->setValueAsCompleteGesture(value>.5f?0.f:1.f);}};
   }else monoCompatibilityButton.setVisible(false);
   removeButton.onClick=std::move(remove);
   bypass.onClick=[this]{bypassAttachment.setValueAsCompleteGesture(info.parameters[13].parameter->get()<.5f?1.f:0.f);};
   for(size_t i=0;i<7;++i){
    const auto v=info.parameters[i];
    auto control=std::make_unique<RotaryParameterControl>(*v.parameter,v.neutral,juce::ImageFileFormat::loadFrom(p.dataRoot().getChildFile("assets/knob_cap.png")),juce::ImageFileFormat::loadFrom(p.dataRoot().getChildFile("assets/knob_pointer.png")),bandAccent(int(i)),stereoBands[i],[](float n){return juce::String(n*200.f,0)+"%";});
    addAndMakeVisible(*control);widthKnobs.push_back(std::move(control));
   }
   if(info.parameters.size()>=27)for(size_t i=23;i<=26;++i){
    const auto v=info.parameters[i];
    auto control=std::make_unique<RotaryParameterControl>(*v.parameter,v.neutral,juce::ImageFileFormat::loadFrom(p.dataRoot().getChildFile("assets/knob_cap.png")),juce::ImageFileFormat::loadFrom(p.dataRoot().getChildFile("assets/knob_pointer.png")),juce::Colour(0xff58bde8),v.name,[v](float n){MlpParameterDescriptor d{};d.minimum=v.minimum;d.maximum=v.maximum;d.step=v.step;d.flags=v.flags;return juce::String(automationValue(d,n),0)+" %";});
    addAndMakeVisible(*control);widthKnobs.push_back(std::move(control));
   }
   bypassAttachment.sendInitialUpdate();startTimerHz(30);
  }
  ~StereoPanel()override{stopTimer();finishGesture();p.setStereoScope(0);}
  void resized()override{
   auto area=getLocalBounds().reduced(4);
   area.removeFromTop(22);
   auto header=area.removeFromTop(30);
   header.setWidth(std::min(header.getWidth(),750));
   constexpr int fullWidth=750;
   const auto place=[&header](juce::Button& button,int start,int end){
    const int left=header.getX()+start*header.getWidth()/fullWidth;
    const int right=header.getX()+end*header.getWidth()/fullWidth;
    button.setBounds(juce::Rectangle<int>(left,header.getY(),right-left,header.getHeight()).reduced(2,1));
   };
   place(scopeBand,0,85);
   place(monoCompatibilityButton,85,200);
   place(stereoizeButton,200,335);
   place(modeButton,335,430);
   place(bypass,430,535);
   place(focusButton,535,650);
   place(removeButton,650,750);
   area.removeFromBottom(29);
   auto controls=area.removeFromBottom(std::min(115,area.getHeight()/2));
   for(size_t i=0;i<widthKnobs.size();++i){const int left=controls.getX()+controls.getWidth()*int(i)/int(widthKnobs.size()),right=controls.getX()+controls.getWidth()*int(i+1)/int(widthKnobs.size());widthKnobs[i]->setBounds(left,controls.getY(),right-left,controls.getHeight());}
   auto plots=area.reduced(7,4);scopeArea=plots.removeFromRight(plots.getWidth()/3).reduced(4,0).toFloat();plot=plots.reduced(0,0).toFloat();
  }
  void paint(juce::Graphics& g)override {
   g.fillAll(juce::Colour(0xff0d151c));
   g.setColour(juce::Colour(0xff354755));
   g.drawRect(getLocalBounds());
   auto heading=getLocalBounds().reduced(8,4).removeFromTop(22);
   auto name=heading.removeFromLeft(155);
   g.setColour(juce::Colours::whitesmoke);g.setFont(12.f);
   g.drawFittedText("STEREO ARCHITECT",name,juce::Justification::centredLeft,1);
   g.setColour(juce::Colour(0xffaeb9c1));
   g.drawFittedText("Drag dividers or band handles",heading,juce::Justification::centredLeft,1);
   displayFrame(g,plot);
   drawScope(g);
   const auto cutoffs=splits();
   const auto graph=graphBounds();
   if(graph.isEmpty())return;
   const auto mode=info.parameters.size()>14?int(std::lround(physical(info.parameters[14]))):0;
   const float maximumWidth=mode==0?200.f:mode==1?300.f:400.f;
   int lastDividerLabelRight=0;
   for(size_t band=0;band<7;++band){
    const float start=band==0?20:cutoffs[band-1],end=band==6?20000:cutoffs[band];
    const auto x1=xAt(graph,start),x2=xAt(graph,end);
    const auto width=effectiveWidth(physical(info.parameters[band]),mode);
    const auto y=graph.getBottom()-width*graph.getHeight()/maximumWidth;
    const auto colour=bandAccent(int(band));
    g.setColour(colour.withAlpha(.13f));g.fillRect(x1,graph.getY(),x2-x1,graph.getHeight());
    g.setColour(colour);g.drawHorizontalLine(int(y),x1,x2);
    g.fillEllipse(juce::Rectangle<float>(8,8).withCentre({(x1+x2)*.5f,y}));
    auto label=juce::Rectangle<int>(int(x1),int(graph.getBottom()+3),int(x2-x1),16);
    const bool enabled=info.parameters.size()<22||physical(info.parameters[15+band])>.5f;
    g.setColour(enabled?colour:juce::Colour(0xff77838a));
    g.drawFittedText(juce::String(stereoBands[band])+(info.parameters.size()>=22?(enabled?"  ON":"  OFF"):""),label.reduced(2,0),juce::Justification::centred,1,.65f);
    if(band==6)continue;
    g.setColour(juce::Colours::white.withAlpha(.5f));g.drawVerticalLine(int(x2),graph.getY(),graph.getBottom());
    const auto dividerLabel=juce::String(cutoffs[band],0)+" Hz";
    const int dividerLabelWidth=juce::GlyphArrangement::getStringWidthInt(g.getCurrentFont(),dividerLabel)+2;
    const auto dividerLabelBounds=juce::Rectangle<int>(int(x2)-dividerLabelWidth/2,int(graph.getY())-17,dividerLabelWidth,16);
    if(dividerLabelBounds.getX()>lastDividerLabelRight){
     g.drawFittedText(dividerLabel,dividerLabelBounds,juce::Justification::centred,1,.75f);
     lastDividerLabelRight=dividerLabelBounds.getRight()+2;
    }
   }
   for(int level=0;level<=int(maximumWidth);level+=100){
    const float y=graph.getBottom()-graph.getHeight()*float(level)/maximumWidth;
    g.setColour(juce::Colours::white.withAlpha(level==100?.6f:.16f));g.drawHorizontalLine(int(y),graph.getX(),graph.getRight());
    g.setColour(juce::Colours::whitesmoke);g.drawFittedText(juce::String(level)+"%",juce::Rectangle<int>(int(plot.getX()+4),int(y)-7,40,14),juce::Justification::centredRight,1);
   }
   const auto data=p.moduleDynamics(instance,1);
   const auto corr=std::bit_cast<float>(uint32_t(p.moduleDynamics(instance,0)));
   const auto mid=peakDb(std::bit_cast<float>(uint32_t(data>>32))),side=peakDb(std::bit_cast<float>(uint32_t(data)));
   auto line=getLocalBounds().removeFromBottom(25).reduced(12,0);
   g.setColour(corr<0?juce::Colour(0xffec8d79):juce::Colours::whitesmoke);
   g.drawFittedText("CORRELATION  "+juce::String(corr,2)+"    MID  "+juce::String(mid,1)+" dBFS    SIDE  "+juce::String(side,1)+" dBFS",
                    line.removeFromRight(line.getWidth()/2),juce::Justification::centredRight,1,.72f);
   const auto limits=rangeLabel(cutoffs);
   g.setColour(bandAccent(int(selectedBand)));g.drawFittedText(limits,line,juce::Justification::centredLeft,1,.7f);
  }
  void mouseDown(const juce::MouseEvent& event)override{
   const auto graph=graphBounds();
   if(info.parameters.size()>=22&&event.position.y>=graph.getBottom()+2&&event.position.y<=graph.getBottom()+21){
    const auto cuts=splits();size_t band=6;
    for(size_t i=0;i<cuts.size();++i)if(event.position.x<xAt(graph,cuts[i])){band=i;break;}
    const auto value=physical(info.parameters[15+band]);
    auto* parameter=info.parameters[15+band].parameter;parameter->beginChangeGesture();adjust(info.parameters[15+band],value>.5f?0.:1.);parameter->endChangeGesture();repaint();return;
   }
   if(!graph.contains(event.position))return;
   finishGesture();
   const auto area=graphBounds();const auto cutoffs=splits();
   size_t index=6;
   for(size_t band=0;band<cutoffs.size();++band){
    const auto boundary=xAt(area,cutoffs[band]);
    if(std::abs(event.position.x-boundary)<8){index=7+band;break;}
    if(event.position.x<boundary){index=band;break;}
   }
   if(index<7)selectedBand=index;
   auto& param=info.parameters[index];dragIndex=index;
   param.parameter->beginChangeGesture();
   if(event.mods.isRightButtonDown()){param.parameter->setValueNotifyingHost(param.neutral);finishGesture();}
   else update(event.position);
  }
  void mouseDrag(const juce::MouseEvent& event)override{if(dragIndex)update(event.position);}
  void mouseUp(const juce::MouseEvent&)override{finishGesture();}
 private:
  juce::Rectangle<float> graphBounds()const{return plot.reduced(10,20).withTrimmedLeft(40);}
  std::array<float,6> splits()const{
   std::array<float,6> result{};
   for(size_t i=0;i<result.size();++i)result[i]=physical(info.parameters[7+i]);
   const float rate=float(p.getSampleRate());
   return orderedStereoSplits(result,rate>0?std::min(20000.f,rate*.45f):20000.f);
  }
  juce::String rangeLabel(const std::array<float,6>& cuts)const{
   const auto low=selectedBand==0?20.f:cuts[selectedBand-1],high=selectedBand==6?20000.f:cuts[selectedBand];
   const auto mode=info.parameters.size()>14?int(std::lround(physical(info.parameters[14]))):0;
   return juce::String(stereoBands[selectedBand])+"   "+juce::String(low,0)+"-"+juce::String(high,0)+" Hz   "+juce::String(physical(info.parameters[selectedBand]),0)+"%  /  SIDE "+juce::String(effectiveWidth(physical(info.parameters[selectedBand]),mode),0)+"%";
  }
  static float effectiveWidth(float width,int mode){const auto value=width*.01f;return 100.f*(value<=1.f?value:1.f+(value-1.f)*float(mode+1));}
  static float xAt(juce::Rectangle<float> area,float hz){return area.getX()+area.getWidth()*std::log(hz/20)/std::log(1000.f);}
  void update(juce::Point<float> point){
   const auto area=graphBounds();
   const size_t index=*dragIndex;
   if(index<7)adjust(info.parameters[index],std::clamp(double((area.getBottom()-point.y)/std::max(1.f,area.getHeight()))*200,0.,200.));
   else{
    const size_t crossing=index-7;
    const auto cutoffs=splits();
    const double fraction=std::clamp(double((point.x-area.getX())/std::max(1.f,area.getWidth())),0.,1.);
    const double lower=crossing?cutoffs[crossing-1]*1.05:20;
    const double upper=crossing+1<cutoffs.size()?cutoffs[crossing+1]/1.05:19000;
    adjust(info.parameters[index],std::clamp(20*std::pow(1000.,fraction),std::min(lower,upper),upper));
   }
   repaint();
  }
  void finishGesture(){if(dragIndex){info.parameters[*dragIndex].parameter->endChangeGesture();dragIndex.reset();}}
  void drawScope(juce::Graphics& g){
   displayFrame(g,scopeArea);
   auto area=scopeArea.reduced(8);
   auto legend=area.removeFromTop(15).toNearestInt();
   g.setFont(juce::FontOptions(10.f));g.setColour(juce::Colour(0xff58bde8));g.drawFittedText("BEFORE",legend.removeFromLeft(legend.getWidth()/2),juce::Justification::centred,1);
   g.setColour(juce::Colour(0xffe3ad60));g.drawFittedText("AFTER",legend,juce::Justification::centred,1);
   const float d=std::min(area.getWidth(),area.getHeight());
   if(d<12)return;
   auto square=juce::Rectangle<float>(d,d).withCentre(area.getCentre());
   const auto centre=square.getCentre();const float radius=d*.46f;
   g.setColour(juce::Colour(0xff334b58));g.drawEllipse(square.reduced(d*.04f),1);
   g.drawHorizontalLine(int(centre.y),centre.x-radius,centre.x+radius);
   g.drawVerticalLine(int(centre.x),centre.y-radius,centre.y+radius);
   if(scopeCount==0){g.setColour(juce::Colour(0xff81939e));g.drawFittedText("NO SIGNAL",square.toNearestInt(),juce::Justification::centred,1);return;}
   const auto cuts=splits();const bool filtered=scopeBand.getToggleState();
   const double now=juce::Time::getMillisecondCounterHiRes();
   for(size_t age=scopeCount;age>0;--age){
   const auto index=(scopeWrite+scopeTrail.size()-age)%scopeTrail.size();
   const auto& scopeFrame=scopeTrail[index];
   const float opacity=float(.65*std::exp(-(now-scopeTimes[index])/145.0));
   if(opacity<.015f)continue;
   const float rate=float(scopeFrame.sampleRate);
   if(rate<=0)continue;
   // Same first-order complementary band definition as the actual module.
   const auto coeff=[rate](float hz){const float x=std::tan(3.14159265358979323846f*std::min(hz,rate*.45f)/rate);return x/(1+x);};
   for(size_t trace=0;trace<2;++trace){
    float states[2][2]{};juce::Path path;bool first=true;
    for(size_t i=0;i<fftSize;++i){
     float channels[2]{scopeFrame.samples[trace][0][i],scopeFrame.samples[trace][1][i]};
     if(filtered)for(size_t c=0;c<2;++c){
      auto lp=[&](float hz,size_t stage){auto& state=states[c][stage];const float change=(channels[c]-state)*coeff(hz);const float out=state+change;state=out+change;return out;};
      const float low=selectedBand?lp(cuts[selectedBand-1],0):0;
      const float high=selectedBand<6?lp(cuts[selectedBand],1):channels[c];
      channels[c]=high-low;
     }
     if(i%4!=0)continue;
     const float mid=(channels[0]+channels[1])*.5f,side=(channels[0]-channels[1])*.5f;
     const auto point=centre+juce::Point<float>(std::clamp(side,-1.f,1.f)*radius,-std::clamp(mid,-1.f,1.f)*radius);
     if(first){path.startNewSubPath(point);first=false;}else path.lineTo(point);
    }
    g.setColour((trace==0?juce::Colour(0xff58bde8):filtered?bandAccent(int(selectedBand)):juce::Colour(0xffe3ad60)).withAlpha(opacity));strokeContinuousTrace(g,path,.8f);
   }
   }
  }
  void timerCallback()override{
   const double now=juce::Time::getMillisecondCounterHiRes();
   bool fresh=false;
   for(int i=0;i<5&&p.readStereoScope(scopeIncoming);++i)if(scopeIncoming.sourceId==instance){scopeTrail[scopeWrite]=scopeIncoming;fresh=true;}
   if(fresh){scopeTimes[scopeWrite]=now;scopeWrite=(scopeWrite+1)%scopeTrail.size();scopeCount=std::min(scopeCount+1,scopeTrail.size());}
   while(scopeCount&&now-scopeTimes[(scopeWrite+scopeTrail.size()-scopeCount)%scopeTrail.size()]>650.)--scopeCount;
   repaint();
  }
  PluginProcessor& p;uint64_t instance;PluginProcessor::EditorModuleInfo info;
  std::function<void(bool)> onFocus;
  StudioButton bypass,removeButton{"REMOVE"},modeButton{"NATURAL"},stereoizeButton{"STEREOIZE OFF"},monoCompatibilityButton{"MONO OFF"},focusButton{"FOCUS"};
  juce::ParameterAttachment bypassAttachment;
  std::unique_ptr<juce::ParameterAttachment> modeAttachment,stereoizeAttachment,monoCompatibilityAttachment;
  std::vector<std::unique_ptr<RotaryParameterControl>> widthKnobs;
  StudioButton scopeBand;AnalysisFrame scopeIncoming{};std::array<AnalysisFrame,20> scopeTrail{};std::array<double,20> scopeTimes{};size_t scopeWrite=0,scopeCount=0;
  juce::Rectangle<float> plot,scopeArea;std::optional<size_t> dragIndex;size_t selectedBand=0;bool focused=false;
 };
 class Panel final:public juce::Component{
  struct FaderLook final:juce::LookAndFeel_V4{
   juce::Image thumb;
   void drawLinearSlider(juce::Graphics& g,int x,int y,int width,int height,float position,
                         float,float,juce::Slider::SliderStyle,juce::Slider&)override{
    const auto track=juce::Rectangle<float>(float(x),float(y)+float(height)*.5f-3.f,float(width),6.f);
    g.setColour(juce::Colour(0xff070b0e));g.fillRoundedRectangle(track,3.f);
    g.setColour(juce::Colour(0xff65747c));g.drawRoundedRectangle(track,3.f,1.f);
    const auto lit=track.withRight(std::clamp(position,track.getX(),track.getRight()));
    g.setColour(juce::Colour(0xff15e6e2).withAlpha(.22f));g.fillRoundedRectangle(lit.expanded(1.f,2.f),4.f);
    g.setColour(juce::Colour(0xff60eeee));g.fillRoundedRectangle(lit.reduced(0.f,1.4f),2.f);
    if(thumb.isValid())g.drawImage(thumb,juce::Rectangle<float>(15.f,15.f).withCentre({position,track.getCentreY()}));
   }
  };
  struct Fader{
   juce::Label label,value;
   juce::Slider slider;
   std::unique_ptr<juce::SliderParameterAttachment> attachment;
  };
  struct Choice{
   juce::Label label;
   juce::ComboBox box;
   std::unique_ptr<juce::ParameterAttachment> attachment;
  };
 public:
  Panel(const PluginProcessor::EditorModuleInfo& info,juce::Image cap,juce::Image pointer,std::function<void()> remove,
        std::function<void(bool)> focusChanged={},std::function<void(bool)> deltaChanged={},std::function<void()> powerChanged={}){
   setName(info.maximizer?"Final Maximizer Panel":info.exciter?"Sound Exciter Panel":info.transient?"Transient Processor Panel":info.bass?"Bass Architect Panel":"MasterLabPro Module Panel");
   stabilizer=info.stabilizer;transient=info.transient;exciter=info.exciter;maximizer=info.maximizer;
   analyzer=stabilizer||info.bass||transient||exciter||maximizer;
   title.setText(info.name,juce::dontSendNotification);addAndMakeVisible(title);
   if(!analyzer)for(const auto& parameter:info.parameters)if(parameter.parameter){
    auto knob=std::make_unique<RotaryParameterControl>(*parameter.parameter,parameter.neutral,cap,pointer,juce::Colour(0xff58bde8),parameter.name,[parameter,isStabilizer=stabilizer](float normalized){
     MlpParameterDescriptor d{};d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.step=parameter.step;d.flags=parameter.flags;
     const double value=automationValue(d,normalized);
     if(isStabilizer&&parameter.name=="Mode")return juce::String(value>.5?"CUT":"SHAPE");
     if(isStabilizer&&parameter.name=="Bypass")return juce::String(value>.5?"BYPASSED":"ACTIVE");
     const int decimals=(d.flags&MLP_PARAMETER_INTEGER)?0:2;
     return juce::String(value,decimals)+(parameter.unit.isEmpty()?juce::String():" "+parameter.unit);
    });
    controlStrip.addAndMakeVisible(*knob);knobs.push_back(std::move(knob));
   }
   addAndMakeVisible(button);button.onClick=std::move(remove);
   if(analyzer){
    setInterceptsMouseClicks(false,true);
    faderLook.thumb=cap;
    title.setText(info.name.toUpperCase(),juce::dontSendNotification);
    title.setFont(juce::FontOptions(15.f,juce::Font::bold));
    constexpr std::array<size_t,8> stabilizerIndices{0,2,3,6,7,8,1,4};
    constexpr std::array<size_t,13> maximizerIndices{0,1,2,3,4,5,6,7,10,11,12,15,16};
    for(size_t i=0;i<faderCount();++i){
     const auto parameter=info.parameters[stabilizer?stabilizerIndices[i]:maximizer?maximizerIndices[i]:i];
     auto& f=faders[i];
     f.label.setText(parameter.name,juce::dontSendNotification);
     f.label.setFont(juce::FontOptions(12.f));
     f.value.setFont(juce::FontOptions(12.f));
     f.value.setJustificationType(juce::Justification::centredRight);
     f.slider.setName(parameter.name);
     f.slider.setSliderStyle(juce::Slider::LinearHorizontal);
     f.slider.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
     f.slider.setLookAndFeel(&faderLook);
     f.slider.setDoubleClickReturnValue(true,parameter.neutral);
     f.slider.onValueChange=[this,&f,parameter]{
      MlpParameterDescriptor d{};
      d.minimum=parameter.minimum;d.maximum=parameter.maximum;d.step=parameter.step;d.flags=parameter.flags;
      const auto value=automationValue(d,f.slider.getValue());
      if(maximizer&&parameter.name=="Ceiling"){maximizerCeiling=float(value);visualizer.repaint();}
      f.value.setText(juce::String(value,1)+" "+parameter.unit,juce::dontSendNotification);
     };
     addAndMakeVisible(f.label);addAndMakeVisible(f.value);addAndMakeVisible(f.slider);
     f.attachment=std::make_unique<juce::SliderParameterAttachment>(*parameter.parameter,f.slider);
     f.slider.onValueChange();
    }
    if(stabilizer){
     bindChoice(choices[0],info.parameters[5],{"Shape","Cut"});
     bindChoice(choices[1],info.parameters[10],{"Neutral","Electronic","Acoustic"});
     bindChoice(choices[2],info.parameters[11],{"Legacy","Clean","Strong","Extreme"});
     tame.setClickingTogglesState(true);addAndMakeVisible(tame);
     tameAttachment=std::make_unique<juce::ButtonParameterAttachment>(*info.parameters[12].parameter,tame);
    }
    if(exciter){
     bindChoice(choices[0],info.parameters[9],{"Tape","Tube","Transformer","FET","Digital"});
     tame.setName("Auto Gain");
     tame.setClickingTogglesState(true);addAndMakeVisible(tame);
     tameAttachment=std::make_unique<juce::ButtonParameterAttachment>(*info.parameters[10].parameter,tame);
    }
    if(maximizer){
     bindChoice(choices[0],info.parameters[13],{"1x SP","2x TP","4x TP","8x TP"});
     choices[0].box.setTooltip("1x measures sample peak. 2x, 4x and 8x reconstruct inter-sample peaks.");
     bindChoice(choices[1],info.parameters[14],{"Transparent","Punch","Aggressive"});
     assist.setName("Loudness Assist");
     assist.setClickingTogglesState(true);addAndMakeVisible(assist);
     assistAttachment=std::make_unique<juce::ButtonParameterAttachment>(*info.parameters[17].parameter,assist);
     advancedButton.setName("Maximizer Advanced");
     addAndMakeVisible(advancedButton);
     advancedButton.onClick=[this]{
      showAdvanced=!showAdvanced;
      advancedButton.setButtonText(showAdvanced?"CORE":"ADV");
      resized();
     };
     tame.setName("Adaptive Release");
     tame.setClickingTogglesState(true);addAndMakeVisible(tame);
     tameAttachment=std::make_unique<juce::ButtonParameterAttachment>(*info.parameters[8].parameter,tame);
     traceButtons[0].setButtonText("INPUT TP");
     traceButtons[1].setButtonText("OUTPUT TP");
     traceButtons[2].setButtonText("LIMITER GR");
    }
    bypass.setClickingTogglesState(true);addAndMakeVisible(bypass);
    bypassAttachment=std::make_unique<juce::ParameterAttachment>(*info.parameters[exciter?11u:(stabilizer||maximizer)?9u:8u].parameter,[this](float value){
     localOff=value>.5f;
     updatePower();
    });
    bypass.onClick=[this,callback=std::move(powerChanged)]{
     if((maximizer||exciter)&&callback)callback();
     else bypassAttachment->setValueAsCompleteGesture(bypass.getToggleState()?1.f:0.f);
    };
    bypassAttachment->sendInitialUpdate();
    deltaListen.setClickingTogglesState(true);addAndMakeVisible(deltaListen);
    deltaListen.onClick=[this,callback=std::move(deltaChanged)]{if(callback)callback(deltaListen.getToggleState());};
    for(size_t i=0;i<traceButtons.size();++i){
     auto& trace=traceButtons[i];trace.setClickingTogglesState(true);trace.setToggleState(true,juce::dontSendNotification);
     trace.onClick=[this]{visualizer.repaint();};addAndMakeVisible(trace);
    }
    visualizer.setName(maximizer?"Final Maximizer Visualizer":stabilizer?"Stabilizer Visualizer":transient?"Transient Visualizer":exciter?"Sound Exciter Visualizer":"Bass Architect Visualizer");
    visualizer.setComponentID(maximizer?"maximizer-visualizer-waiting":stabilizer?"stabilizer-visualizer-waiting":transient?"transient-visualizer-waiting":exciter?"exciter-visualizer-waiting":"bass-visualizer-waiting");
    addAndMakeVisible(visualizer);visualizer.toBack();addAndMakeVisible(focusButton);
    focusButton.onClick=[this,callback=std::move(focusChanged)]{
     focused=!focused;
     focusButton.setButtonText(focused?"BACK TO RACK":"MODULE FOCUS");
     if(callback)callback(focused);
    };
   }
   if(!analyzer){addAndMakeVisible(viewport);viewport.setViewedComponent(&controlStrip,false);viewport.setScrollBarsShown(false,true);}
  }
  ~Panel()override{for(auto& f:faders)f.slider.setLookAndFeel(nullptr);}
  void setDelta(bool value){deltaListen.setToggleState(value,juce::dontSendNotification);}
  void setRackOff(bool off){if(rackOff!=off){rackOff=off;updatePower();}}
  void resized()override{
   if(analyzer){
    const auto nominalChart=signalRailLayout[1];
    const auto nominalBay=signalRailLayout[6];
    const int split=juce::roundToInt(double(getWidth())*(nominalBay.x-nominalChart.x)/(nominalBay.x+nominalBay.w-nominalChart.x));
    const int height=focused?getHeight():getHeight()*nominalChart.h/nominalBay.h;
    const int glassInset=getWidth()<800?6:9;
    visualizer.setBounds(glassInset,glassInset,std::max(0,split-2*glassInset),std::max(0,height-2*glassInset));
    auto toggles=visualizer.getBounds().reduced(34,1);
    const int toggleWidth=std::min(148,toggles.getWidth()*22/100);
    toggles=toggles.withTrimmedTop(toggles.getHeight()/(maximizer?12:10))
                   .removeFromTop(std::clamp(toggles.getHeight()/18,18,35));
    toggles=toggles.withSizeKeepingCentre(toggleWidth*3,toggles.getHeight());
    for(auto& trace:traceButtons)trace.setBounds(toggles.removeFromLeft(toggleWidth).reduced(2,0));
    auto bay=getLocalBounds().withTrimmedLeft(split).reduced(std::min(12,getWidth()/60),5);
    auto header=bay.removeFromTop(30);
    bypass.setBounds(header.removeFromRight(std::min(60,header.getWidth()/3)).reduced(2,1));
    title.setBounds(header);
    if(maximizer)advancedButton.setBounds(bay.removeFromBottom(24).reduced(2,1));
    auto actionRow=bay.removeFromBottom(26);
    button.setBounds(actionRow.removeFromRight(actionRow.getWidth()/2).reduced(2,1));
    focusButton.setBounds(actionRow.reduced(2,1));
    if(!focused)focusButton.setButtonText(split<390?"FOCUS":"MODULE FOCUS");
    auto switches=bay.removeFromBottom(28);
    if(stabilizer||exciter||maximizer){
     const auto toggleArea=switches.removeFromLeft(switches.getWidth()*62/100).reduced(2,1);
     tame.setVisible(!showAdvanced);
     tame.setBounds(toggleArea);
     if(maximizer){assist.setVisible(showAdvanced);assist.setBounds(toggleArea);}
     tame.setButtonText(maximizer?(tame.getWidth()<116?"ADAPT":"ADAPTIVE RELEASE"):exciter?"AUTO GAIN":tame.getWidth()<116?"TAME":"TAME TRANSIENTS");
    }
    deltaListen.setBounds(switches.reduced(2,1));
    const size_t choiceCount=stabilizer?choices.size():exciter?1u:showAdvanced?2u:0u;
    const size_t faderBegin=showAdvanced?10u:0u;
    const size_t faderEnd=maximizer&&!showAdvanced?10u:faderCount();
    int rows=int(faderEnd-faderBegin+choiceCount);
    for(size_t i=0;i<choices.size();++i){
     choices[i].label.setVisible(i<choiceCount);
     choices[i].box.setVisible(i<choiceCount);
    }
    for(size_t i=0;i<choiceCount;++i){
     auto& c=choices[i];
     auto row=bay.removeFromTop(bay.getHeight()/rows--).reduced(0,1);
     c.label.setBounds(row.removeFromLeft(row.getWidth()*36/100));
     c.box.setBounds(row.reduced(1,std::max(0,(row.getHeight()-25)/2)));
    }
    for(size_t i=0;i<faders.size();++i){
     auto& f=faders[i];
     const bool visible=i>=faderBegin&&i<faderEnd;
     f.label.setVisible(visible);f.value.setVisible(visible);f.slider.setVisible(visible);
     if(!visible)continue;
     auto row=bay.removeFromTop(bay.getHeight()/rows--);
     auto label=row.removeFromTop(row.getHeight()/2);
     f.value.setBounds(label.removeFromRight(label.getWidth()*40/100));
     f.label.setBounds(label);
     f.slider.setBounds(row.reduced(4,0));
    }
    return;
   }
   auto area=getLocalBounds().reduced(4);
   auto header=area.removeFromTop(26);
   button.setBounds(header.removeFromRight(96));
   title.setBounds(header.reduced(6,0));
   viewport.setBounds(area);
   const auto count=std::max(1,int(knobs.size()));
   const auto cell=juce::jlimit(96,180,area.getHeight()+12);
   const auto width=std::max(area.getWidth(),cell*count);
   const auto height=std::max(1,area.getHeight()-(width>area.getWidth()?viewport.getScrollBarThickness():0));
   controlStrip.setSize(width,height);
   auto controls=controlStrip.getLocalBounds();
   for(auto& knob:knobs)knob->setBounds(controls.removeFromLeft(cell).reduced(3,0));
  }
  void setResponse(const std::array<float,MLP_STABILIZER_RESPONSE_SIZE>& value){
   response=value;haveResponse=true;visualizer.repaint();
  }
  bool displaysMaximizer() const noexcept {return maximizer;}
  void setMaximizerLast(bool last){
   if(maximizerLast!=last){maximizerLast=last;visualizer.repaint();}
  }
  void acceptMaximizerReadings(uint64_t peaks,uint64_t reduction,uint64_t loudness,uint32_t factor,double seconds,uint64_t epoch){
   auto unpack=[](uint64_t value){return std::bit_cast<float>(uint32_t(value));};
   if(maximizerEpoch!=epoch||peakFactor!=factor){maximizerNext=maximizerCount=0;maximizerEpoch=epoch;}
   if(factor==1||factor==2||factor==4||factor==8)peakFactor=factor;
   traceButtons[0].setButtonText(peakFactor==1?"INPUT SP":"INPUT TP");
   traceButtons[1].setButtonText(peakFactor==1?"OUTPUT SP":"OUTPUT TP");
   outputLoudness=unpack(loudness>>32);
   assistGain=unpack(loudness);
   maximizerHistory[maximizerNext]={unpack(peaks>>32),unpack(peaks),unpack(reduction>>32),seconds};
   maximizerNext=(maximizerNext+1)%maximizerHistory.size();
   maximizerCount=std::min(maximizerCount+1,maximizerHistory.size());
   visualizer.setComponentID("maximizer-visualizer-live");
   visualizer.repaint();
  }
  void acceptAnalysis(const AnalysisFrame& frame){
   if(maximizer)return;
   if(transient){
    constexpr std::size_t bins=256,samplesPerBin=fftSize/bins;
    for(size_t trace=0;trace<envelope.size();++trace)for(size_t bin=0;bin<bins;++bin){
     float peak=0.f;
     for(size_t sample=bin*samplesPerBin;sample<(bin+1)*samplesPerBin;++sample)
      for(size_t channel=0;channel<2;++channel)peak=std::max(peak,std::abs(frame.samples[trace][channel][sample]));
     envelope[trace][bin]=peak;
    }
    timeWindowMs=1000.*fftSize/frame.sampleRate;
    haveSpectrum=true;
    visualizer.setComponentID("transient-visualizer-live");
    visualizer.repaint();
    return;
   }
   if(analyzer&&moduleHistory.accept(frame)){
    haveSpectrum=true;
    visualizer.setComponentID(stabilizer?"stabilizer-visualizer-live":exciter?"exciter-visualizer-live":"bass-visualizer-live");
    visualizer.repaint();
   }
  }
 private:
  void updatePower(){
   const bool off=rackOff||localOff;
   bypass.setEnabled(!rackOff);
   bypass.setToggleState(off,juce::dontSendNotification);
   bypass.setButtonText(rackOff?"RACK OFF":off?"OFF":"ON");
   bypass.setIndicator(juce::Colour(off?0xffef4545:0xff65e476));
  }
  size_t faderCount() const noexcept {return maximizer?13u:exciter?9u:8u;}
  void bindChoice(Choice& control,const PluginProcessor::EditorParameterInfo& parameter,const juce::StringArray& values){
   control.label.setText(parameter.name,juce::dontSendNotification);control.label.setFont(juce::FontOptions(12.f));
   control.box.setName(parameter.name);control.box.addItemList(values,1);
   control.box.setColour(juce::ComboBox::backgroundColourId,juce::Colour(0xff131c21));
   control.box.setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff59666e));
   addAndMakeVisible(control.label);addAndMakeVisible(control.box);
   const int steps=values.size()-1;
   control.attachment=std::make_unique<juce::ParameterAttachment>(*parameter.parameter,[&control,steps](float value){
    control.box.setSelectedId(1+juce::roundToInt(value*float(steps)),juce::dontSendNotification);
   });
   control.box.onChange=[&control,steps]{
    if(control.box.getSelectedId()>0)control.attachment->setValueAsCompleteGesture(float(control.box.getSelectedId()-1)/float(steps));
   };
   control.attachment->sendInitialUpdate();
  }
  class SpectrumView final:public juce::Component{
  public:
   explicit SpectrumView(Panel& owner):panel(owner){}
   void paint(juce::Graphics& g)override{
    auto area=getLocalBounds().toFloat().reduced(1.f);g.setColour(juce::Colour(0xff111a22));g.fillRoundedRectangle(area,7.f);g.setColour(juce::Colour(0xff465663));g.drawRoundedRectangle(area,7.f,1.f);
    auto graph=area.reduced(43.f,0.f).withTrimmedTop(area.getHeight()*.21f).withTrimmedBottom(area.getHeight()*.145f);
    if(graph.getWidth()<20.f||graph.getHeight()<20.f)return;
    const float labelSize=std::clamp(graph.getWidth()/52.f,8.f,12.f);
    g.setFont(juce::FontOptions(std::min(15.f,labelSize+2.f)));
    g.setColour(juce::Colour(0xffd2e3e7));
    auto heading=area.toNearestInt().reduced(12,4).removeFromTop(15);
    if(panel.exciter||panel.maximizer){
     auto status=heading.removeFromRight(panel.maximizer?std::min(185,heading.getWidth()/2):70);
     const auto peak=juce::String(panel.peakFactor)+(panel.peakFactor==1?"x SP":"x TP");
     const auto level=panel.outputLoudness> -100.f?" / "+juce::String(panel.outputLoudness,1)+" LUFS-S":"";
     g.drawFittedText(panel.maximizer?peak+level:"4x OS",status,juce::Justification::centredRight,1,.65f);
    }
    g.drawFittedText(panel.stabilizer?"STABILIZER  -  ADAPTIVE CORRECTION":panel.transient?"TRANSIENT PROCESSOR  -  PEAK ENVELOPE":
                     panel.maximizer?"FINAL MAXIMIZER":panel.exciter?"SOUND EXCITER  -  HARMONIC ANALYSIS":"BASS ARCHITECT  -  SIGNAL ANALYSIS",
                     heading,juce::Justification::centredLeft,1);
    if(panel.transient){drawTransientEnvelope(g,graph,labelSize);return;}
    if(panel.maximizer){drawMaximizerHistory(g,graph,labelSize);return;}
    g.setFont(juce::FontOptions(labelSize));
    g.setColour(juce::Colour(0xffb3bec6));
    g.drawFittedText(panel.stabilizer?"dB":"dBFS",{int(area.getX()+3),int(graph.getY())-17,34,13},
                     juce::Justification::right,1);
    if(panel.stabilizer)g.drawText("dBFS",int(graph.getRight()+4),int(graph.getY())-17,33,13,juce::Justification::left);
    constexpr float responseRange=12.f;
    for(int row=0;row<=8;++row){
     const int db=panel.stabilizer?12-3*row:-9*row;
     const float y=graph.getY()+graph.getHeight()*float(row)/8.f;
     g.setColour(db==0?juce::Colour(0xff526c75):juce::Colour(0xff283a43));
     g.drawHorizontalLine(int(y),graph.getX(),graph.getRight());
     g.setColour(juce::Colour(0xffb3bec6));
     g.drawText(juce::String(db),int(area.getX()+10),int(y)-7,25,14,juce::Justification::right);
    }
    constexpr std::array<float,8> ticks{20.f,40.f,100.f,300.f,1000.f,3000.f,10000.f,20000.f};
    const double hi=std::min(20000.,panel.moduleHistory.sampleRate()*.5),den=std::log(std::max(hi,21.)/20.);
    for(const float hz:ticks)if(hz<=hi){const float x=graph.getX()+graph.getWidth()*float(std::log(double(hz)/20.)/den);g.setColour(juce::Colour(0xff283a43));g.drawVerticalLine(int(x),graph.getY(),graph.getBottom());g.setColour(juce::Colour(0xffb3bec6));g.drawFittedText(hz>=1000.f?juce::String(hz/1000.f,0)+"k":juce::String(int(hz)),juce::Rectangle<int>(int(x)-20,int(graph.getBottom()+4),40,14),juce::Justification::centred,1,.7f);}
    if(!panel.haveSpectrum){g.setColour(juce::Colour(0xff9aabb5));g.setFont(juce::FontOptions(11.f));g.drawFittedText("PLAY AUDIO TO ANALYZE",graph.toNearestInt(),juce::Justification::centred,1);return;}
    std::array<juce::Path,2> traces;
    juce::Path deltaTrace,responseTrace;
    constexpr int points=320;
    const double rate=panel.moduleHistory.sampleRate();
    for(int i=0;i<points;++i){
     const double fraction=double(i)/double(points-1);
     const double bin=20.*std::pow(hi/20.,fraction)*fftSize/rate;
     const float x=graph.getX()+graph.getWidth()*float(fraction);
     const float inDb=stabilizerDisplayDb(panel.moduleHistory.spectra[0],bin);
     const float outDb=stabilizerDisplayDb(panel.moduleHistory.spectra[1],bin);
     const auto append=[&](juce::Path& path,float y){
      if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
     };
     const auto spectrumY=[&](float db){
      return graph.getBottom()-graph.getHeight()*(std::clamp(db,-72.f,0.f)+72.f)/72.f;
     };
     append(traces[0],spectrumY(inDb));
     append(traces[1],spectrumY(outDb));
     append(deltaTrace,spectrumY(stabilizerDisplayDb(panel.moduleHistory.spectra[2],bin)));
     if(panel.haveResponse){
      const auto z=std::polar(1.,-2.*std::numbers::pi*bin/fftSize);
      const auto z2=z*z;
      std::complex<double> transfer{1.};
      for(size_t band=0;band<MLP_STABILIZER_BAND_COUNT;++band){
       const auto* c=panel.response.data()+5*band;
       transfer*=(double(c[0])+double(c[1])*z+double(c[2])*z2)/
                 (1.+double(c[3])*z+double(c[4])*z2);
      }
      const double dry=panel.response.back();
      const float db=float(20.*std::log10(std::max(1.e-9,std::abs(dry+(1.-dry)*transfer))));
      append(responseTrace,graph.getCentreY()-graph.getHeight()*db/(2.f*responseRange));
     }
    }
    g.setColour(juce::Colour(0xff91a2ad));
    if(panel.stabilizer)for(int db:{0,-18,-36,-54,-72}){
     const float y=graph.getY()-graph.getHeight()*float(db)/72.f;
     g.drawText(juce::String(db),int(graph.getRight()+4),int(y)-7,33,14,juce::Justification::left);
    }
    juce::Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(graph.getSmallestIntegerContainer().expanded(0,1));
    g.setColour(juce::Colour(0xff73d6ac).withAlpha(.08f));
    auto fill=makeContinuousTrace(traces[1]);
    fill.lineTo(graph.getBottomRight());fill.lineTo(graph.getBottomLeft());fill.closeSubPath();
    if(panel.traceButtons[1].getToggleState())g.fillPath(fill);
    if(panel.traceButtons[0].getToggleState()){g.setColour(juce::Colour(0xffb7bdc1).withAlpha(.68f));strokeContinuousTrace(g,traces[0],1.2f);}
    if(panel.traceButtons[1].getToggleState()){g.setColour(juce::Colour(0xff73d6ac).withAlpha(.63f));strokeContinuousTrace(g,traces[1],1.4f);}
    if(panel.traceButtons[2].getToggleState()){g.setColour(juce::Colour(0xffd7a7f5));strokeContinuousTrace(g,deltaTrace,1.15f);}
    if(panel.haveResponse){
     const auto smoothResponse=makeContinuousTrace(responseTrace);
     const auto cyan=juce::Colour(0xff59eeec);
     auto correctionFill=smoothResponse;
     correctionFill.lineTo(graph.getRight(),graph.getCentreY());
     correctionFill.lineTo(graph.getX(),graph.getCentreY());correctionFill.closeSubPath();
     g.setColour(cyan.withAlpha(.08f));g.fillPath(correctionFill);
     g.setColour(cyan.withAlpha(.08f));
     g.strokePath(smoothResponse,juce::PathStrokeType(10.f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
     g.setColour(cyan.withAlpha(.24f));
     g.strokePath(smoothResponse,juce::PathStrokeType(5.f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
     g.setColour(cyan);
     g.strokePath(smoothResponse,juce::PathStrokeType(2.f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
    }
   }
  private:
   void drawMaximizerHistory(juce::Graphics& g,juce::Rectangle<float> graph,float labelSize){
    const std::array colours{juce::Colour(0xff9abae4),juce::Colour(0xff50e9d8),juce::Colour(0xffffad6f)};
    const auto peakY=[&](float db){return graph.getY()+graph.getHeight()*(6.f-std::clamp(db,-54.f,6.f))/60.f;};
    const auto reductionY=[&](float db){return graph.getY()+graph.getHeight()*std::clamp(db,0.f,18.f)/18.f;};
    g.setFont(juce::FontOptions(labelSize));
    for(int tick=0;tick<=6;++tick){
     const float y=graph.getY()+graph.getHeight()*float(tick)/6.f;
     g.setColour(juce::Colour(0xff283a43));g.drawHorizontalLine(int(y),graph.getX(),graph.getRight());
     g.setColour(colours[0]);g.drawText(juce::String(6-tick*10),int(graph.getX())-34,int(y)-7,28,14,juce::Justification::right);
     g.setColour(colours[2]);g.drawText(juce::String(tick*3),int(graph.getRight())+5,int(y)-7,28,14,juce::Justification::left);
    }
    for(int tick=0;tick<=3;++tick){
     const float x=graph.getX()+graph.getWidth()*float(tick)/3.f;
     g.setColour(juce::Colour(0xff283a43));g.drawVerticalLine(int(x),graph.getY(),graph.getBottom());
     g.setColour(juce::Colour(0xffb3bec6));g.drawText(juce::String((tick-3)*2)+" s",int(x)-17,int(graph.getBottom()+4),34,13,juce::Justification::centred);
    }
    const auto ceilingY=peakY(panel.maximizerCeiling);
    g.setColour(colours[1].withAlpha(.46f));
    g.drawHorizontalLine(int(ceilingY),graph.getX(),graph.getRight());
    if(panel.maximizerCount==0){
     g.setColour(juce::Colour(0xffb3bec6));g.drawFittedText("PLAY AUDIO TO ANALYZE",graph.toNearestInt(),juce::Justification::centred,1);
    }else{
     const auto capacity=panel.maximizerHistory.size();
     const auto& reading=panel.maximizerHistory[(panel.maximizerNext+capacity-1)%capacity];
     auto readout=graph.toNearestInt().translated(0,-20).withHeight(16);
     for(size_t trace=0;trace<3;++trace){
      const auto unit=panel.peakFactor==1?" dBFS":" dBTP";
      const auto text=trace==0?"IN "+juce::String(reading.input,1)+unit:
                      trace==1?"OUT "+juce::String(reading.output,1)+unit:"GR "+juce::String(reading.reduction,1)+" dB";
      g.setColour(colours[trace]);
      g.drawFittedText(text,readout.removeFromLeft(int(graph.getWidth())/3),juce::Justification::centred,1,.65f);
      if(!panel.traceButtons[trace].getToggleState())continue;
      juce::Graphics::ScopedSaveState clipping(g);
      g.reduceClipRegion(graph.getSmallestIntegerContainer().expanded(0,1));
      juce::Path path;
      juce::Point<float> first,previous;
      bool started=false;
      for(size_t i=0;i<panel.maximizerCount;++i){
       const auto& point=panel.maximizerHistory[(panel.maximizerNext+capacity-panel.maximizerCount+i)%capacity];
       if(reading.seconds-point.seconds>6.)continue;
       const auto x=graph.getRight()-graph.getWidth()*float((reading.seconds-point.seconds)/6.);
       const auto y=trace==0?peakY(point.input):trace==1?peakY(point.output):reductionY(point.reduction);
       if(!started){first={x,y};path.startNewSubPath(first);started=true;}
       else{
        const auto control=(x-previous.x)*.34f;
        path.cubicTo(previous.x+control,previous.y,x-control,y,x,y);
       }
       previous={x,y};
      }
      if(trace==2){
       auto fill=path;
       fill.lineTo(graph.getRight(),graph.getY());
       fill.lineTo(first.x,graph.getY());
       fill.closeSubPath();
       g.setColour(colours[trace].withAlpha(.13f));g.fillPath(fill);
      }
      g.setColour(colours[trace]);g.strokePath(path,juce::PathStrokeType(trace==1?1.8f:1.2f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
     }
    }
    if(!panel.maximizerLast){
     auto notice=graph.toNearestInt().withY(int(graph.getBottom()+18)).withHeight(14);
     g.setColour(colours[2]);g.drawFittedText("PLACE LAST FOR FINAL PEAK CONTROL",notice,juce::Justification::centred,1,.75f);
    }else if(std::abs(panel.assistGain)>=.05f){
     auto notice=graph.toNearestInt().withY(int(graph.getBottom()+18)).withHeight(14);
     g.setColour(colours[1]);g.drawFittedText("LUFS ASSIST  "+juce::String(panel.assistGain,1)+" dB",notice,juce::Justification::centred,1,.75f);
    }
   }
   void drawTransientEnvelope(juce::Graphics& g,juce::Rectangle<float> graph,float labelSize){
    g.setFont(juce::FontOptions(labelSize));
    for(int db:{0,-12,-24,-36,-48,-60}){
     const float y=graph.getY()-graph.getHeight()*float(db)/60.f;
     g.setColour(juce::Colour(0xff283a43));g.drawHorizontalLine(int(y),graph.getX(),graph.getRight());
     g.setColour(juce::Colour(0xffb3bec6));
     g.drawText(juce::String(db),int(graph.getX())-34,int(y)-7,28,14,juce::Justification::right);
    }
    for(int tick=0;tick<=4;++tick){
     const float x=graph.getX()+graph.getWidth()*float(tick)/4.f;
     g.setColour(juce::Colour(0xff283a43));g.drawVerticalLine(int(x),graph.getY(),graph.getBottom());
     g.setColour(juce::Colour(0xffb3bec6));
     g.drawText(juce::String(panel.timeWindowMs*tick/4.,1)+" ms",int(x)-24,int(graph.getBottom()+4),48,14,juce::Justification::centred);
    }
    if(!panel.haveSpectrum){
     g.setColour(juce::Colour(0xffb3bec6));g.drawFittedText("PLAY AUDIO TO ANALYZE",graph.toNearestInt(),juce::Justification::centred,1);
     return;
    }
    const std::array colours{juce::Colour(0xffaeb9be),juce::Colour(0xff59eeec),juce::Colour(0xffd7a7f5)};
    juce::Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(graph.getSmallestIntegerContainer().expanded(0,1));
    for(size_t trace=0;trace<panel.envelope.size();++trace){
     if(!panel.traceButtons[trace].getToggleState())continue;
     const auto& samples=panel.envelope[trace];
     juce::Path path;
     for(size_t i=0;i<samples.size();++i){
      const float x=graph.getX()+graph.getWidth()*float(i)/float(samples.size()-1);
      const float db=juce::Decibels::gainToDecibels(samples[i],-60.f);
      const float y=graph.getY()-graph.getHeight()*std::clamp(db,-60.f,0.f)/60.f;
      if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
     }
     if(trace==1){g.setColour(colours[trace].withAlpha(.13f));strokeContinuousTrace(g,path,5.f);}
     g.setColour(colours[trace]);strokeContinuousTrace(g,path,trace==1?1.8f:1.2f);
    }
   }
   Panel& panel;
  };
  bool stabilizer=false,transient=false,exciter=false,maximizer=false,analyzer=false,haveSpectrum=false,haveResponse=false,focused=false;
  bool localOff=false,rackOff=false;
  struct MaximizerReading{float input=-120.f,output=-120.f,reduction=0.f;double seconds=0.;};
  std::array<MaximizerReading,300> maximizerHistory{};
  size_t maximizerNext=0,maximizerCount=0;
  uint64_t maximizerEpoch=0;
  float maximizerCeiling=-1.f,outputLoudness=-120.f,assistGain=0.f;
  uint32_t peakFactor=4;
  bool maximizerLast=true,showAdvanced=false;
  std::array<std::array<float,256>,3> envelope{};
  double timeWindowMs=1000.*fftSize/48000.;
  std::array<float,MLP_STABILIZER_RESPONSE_SIZE> response{};
  FaderLook faderLook;
  std::array<Fader,13> faders;
  std::array<Choice,3> choices;
  std::array<StudioButton,3> traceButtons{StudioButton{"BEFORE"},StudioButton{"AFTER"},StudioButton{"DELTA"}};
  StudioPillSwitch tame{"Tame Transients"},deltaListen{"Delta"},assist{"LUFS Assist"};
  StudioButton bypass{"ON"},advancedButton{"ADV"};
  std::unique_ptr<juce::ButtonParameterAttachment> tameAttachment,assistAttachment;
  std::unique_ptr<juce::ParameterAttachment> bypassAttachment;
  AnalysisHistory moduleHistory;juce::Label title;StudioButton button{"REMOVE"},focusButton{"MODULE FOCUS"};
  SpectrumView visualizer{*this};juce::Component controlStrip;juce::Viewport viewport;std::vector<std::unique_ptr<RotaryParameterControl>> knobs;
 };
public:
 explicit PluginRackEditor(PluginProcessor& processor):AudioProcessorEditor(processor),p(processor),assets(p.dataRoot().getChildFile("assets")),order(p.editorOrder()),cap(assets.loadKnobCap()),pointer(assets.loadKnobPointer()),
 rack(order,assets.loadBands(),{
 [this](int a,int b){if(p.moveModule(a,b))refresh();},
 [this](uint64_t id,int pos){if(id)select(id);else menu(pos);},
 [this](uint64_t id){return p.editorLabel(id);},
 [](uint64_t,int){}
 },assets.loadPanel()){
  rack.useSignalRail();rack.setRackSkin(assets.loadSlot());
  rack.setOption02Artwork(assets.loadOption02Frames(),assets.loadOption02Slot());
  rack.setFooter({});addAndMakeVisible(rack);addAndMakeVisible(scope);addAndMakeVisible(delta);
  rack.bindSlotPower([this](auto id){return p.editorSlotBypassed(id);},[this](auto id){p.toggleSlotBypass(id);});
  for(auto* control:{&compareA,&compareB,&rackBypass,&preset}){
   control->loadSkins(p.dataRoot().getChildFile("assets"));addAndMakeVisible(*control);
  }
  compareA.setToggleState(true,juce::dontSendNotification);
  compareA.onClick=[this]{selectSnapshot(0);};
  compareB.onClick=[this]{selectSnapshot(1);};
  rackBypass.setClickingTogglesState(true);
  rackBypass.setToggleState(p.getRackBypass(),juce::dontSendNotification);updateRackBypass();
  rackBypass.onClick=[this]{
   const bool off=rackBypass.getToggleState();
   p.setRackBypass(off);updateRackBypass();rack.refreshRack();
   if(stabilizerPanel)stabilizerPanel->setRackOff(off);
  };
  preset.onClick=[this]{presetMenu();};
  scope.loadSkins(p.dataRoot().getChildFile("assets"));delta.loadSkins(p.dataRoot().getChildFile("assets"));
  scope.setIndicator(juce::Colour(0xff58bde8));delta.setAccent(juce::Colour(0xffcb9cea));
  scope.setClickingTogglesState(true);delta.setClickingTogglesState(true);scope.onClick=[this]{scope.setButtonText(scope.getToggleState()?"MODULE":"GLOBAL");scope.setIndicator(scope.getToggleState()?juce::Colour(0xffe3ad60):juce::Colour(0xff58bde8));sourceChanged();};delta.onClick=[this]{sourceChanged();};
  setResizable(true,false);setResizeLimits(800,500,3200,2000);if(auto* c=getConstrainer())c->setFixedAspectRatio(1.6);setSize(1200,750);seenEpoch=p.editorEpoch();startTimerHz(30);
 }
 ~PluginRackEditor()override{stopTimer();p.analysisSource(0,false,false);}
 void resized()override{
  rack.setBounds(getLocalBounds());
  const auto place=[this](Rect nominal){const auto r=scale(nominal,getWidth(),getHeight());return juce::Rectangle<int>{r.x,r.y,r.w,r.h};};
  preset.setBounds(place({552,22,423,42}));
  compareA.setBounds(place({1048,22,57,42}));compareB.setBounds(place({1110,22,56,42}));
  rackBypass.setBounds(place({1230,22,130,42}));
  scope.setBounds(place({1371,22,102,42}));delta.setBounds(place({1477,22,108,42}));
  delta.setButtonText(getWidth()<1000?"DELTA":"DELTA LISTEN");
 }
private:
 void updateRackBypass(){
  const bool off=rackBypass.getToggleState();
  rackBypass.setButtonText(off?"RACK OFF":"RACK ON");
  rackBypass.setIndicator(juce::Colour(off?0xffef4545:0xff65e476));
 }
 void selectSnapshot(size_t target){
  if(target==activeSnapshot)return;
  p.getStateInformation(snapshots[activeSnapshot]);
  if(snapshots[target].getSize()==0)snapshots[target]=snapshots[activeSnapshot];
  else p.setStateInformation(snapshots[target].getData(),int(snapshots[target].getSize()));
  activeSnapshot=target;
  compareA.setToggleState(target==0,juce::dontSendNotification);
  compareB.setToggleState(target==1,juce::dontSendNotification);
 }
 void presetMenu(){
  juce::PopupMenu options;
  options.addItem(1,"Load preset file...");options.addItem(2,"Save preset file...");
  juce::Component::SafePointer<PluginRackEditor> safe(this);
  options.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&preset),[safe](int choice){
   if(safe==nullptr||choice==0)return;
   const bool writing=choice==2;
   safe->presetFile=std::make_unique<juce::FileChooser>(writing?"Save MasterLabPro preset":"Load MasterLabPro preset",
      juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),"*.mlpreset");
   const int flags=juce::FileBrowserComponent::canSelectFiles|
      (writing?(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::warnAboutOverwriting):juce::FileBrowserComponent::openMode);
   safe->presetFile->launchAsync(flags,[safe,writing](const juce::FileChooser& chooser){
    if(safe==nullptr)return;
    auto file=chooser.getResult();
    if(file==juce::File{})return;
    juce::MemoryBlock bytes;
    bool ok=false;
    if(writing){
     file=file.withFileExtension("mlpreset");
     safe->p.getStateInformation(bytes);ok=bytes.getSize()>0&&file.replaceWithData(bytes.getData(),bytes.getSize());
    }else if(file.getSize()>0&&file.getSize()<16*1024*1024&&file.loadFileAsData(bytes)){
     RackState validation;
     ok=RackStateCodec::decode(static_cast<const uint8_t*>(bytes.getData()),bytes.getSize(),validation);
     if(ok)safe->p.setStateInformation(bytes.getData(),int(bytes.getSize()));
    }
    if(ok)safe->preset.setButtonText(file.getFileNameWithoutExtension());
    else juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,"MasterLabPro","Could not read or write this preset.");
   });
  });
 }
 void refresh(){order=p.editorOrder();rack.refreshRack();}
 void sourceChanged(){history.clear();spectralDisplay.clear();rack.setSpectrum({},20000);rack.setHeatmaps({},{},{});p.analysisSource(selected,scope.getToggleState(),delta.getToggleState());}
 void updateRackHeaderVisibility(){
  const bool visible=!rack.isModuleFocus();
  for(auto* control:{&compareA,&compareB,&rackBypass,&preset})control->setVisible(visible);
  scope.setVisible(visible&&!stabilizerPanel);
  delta.setVisible(visible&&!stabilizerPanel);
 }
 void setModuleFocus(bool focus){rack.setModuleFocus(focus);updateRackHeaderVisibility();}
 void select(uint64_t id){
  compressorPanel=nullptr;spectralPanel=nullptr;dynamicEqPanel=nullptr;stabilizerPanel=nullptr;
  selected=id;rack.setSelection(id);rack.setBandFromController(7);rack.setBandSelectionEnabled(false);auto info=p.editorModule(id);
  if(!info){scope.setToggleState(false,juce::dontSendNotification);scope.setButtonText("GLOBAL");scope.setIndicator(juce::Colour(0xff58bde8));rack.setModuleEditor(nullptr);updateRackHeaderVisibility();sourceChanged();return;}
  juce::Component::SafePointer<PluginRackEditor> safe(this);
  auto remove=[safe,id]{juce::MessageManager::callAsync([safe,id]{if(safe!=nullptr&&safe->p.removeModule(id)){safe->select(0);safe->refresh();}});};
  if(info->compressor){
   scope.setToggleState(true,juce::dontSendNotification);scope.setButtonText("MODULE");scope.setIndicator(juce::Colour(0xffe3ad60));
   auto panel=std::make_unique<CompressorPanel>(p,id,std::move(*info),cap,pointer,std::move(remove),
    delta.getToggleState(),
    [safe](bool focus){if(safe!=nullptr)safe->setModuleFocus(focus);},
    [safe](bool enabled){if(safe==nullptr)return;safe->delta.setToggleState(enabled,juce::dontSendNotification);safe->sourceChanged();});
   compressorPanel=panel.get();rack.setModuleEditor(std::move(panel),true);compressorPanel->setFocused(true);
  }
  else if(info->stereo){
   auto panel=std::make_unique<StereoPanel>(p,id,std::move(*info),std::move(remove),
    [safe](bool focus){if(safe!=nullptr)safe->setModuleFocus(focus);});
   rack.setModuleEditor(std::move(panel),true,RackEditor::ModuleLayout::analyzerOverSpectrum);
   p.setStereoScope(id);
  }
  else if(info->spectralEq){
   scope.setToggleState(true,juce::dontSendNotification);scope.setButtonText("MODULE");scope.setIndicator(juce::Colour(0xffe3ad60));
   auto panel=std::make_unique<SpectralEqPanel>(p,std::move(*info),cap,pointer,std::move(remove),
    [safe](bool focus){if(safe!=nullptr)safe->setModuleFocus(focus);});
   spectralPanel=panel.get();rack.setModuleEditor(std::move(panel),true);spectralPanel->setFocused(true);
  }
  else if(info->dynamicEq){
   scope.setToggleState(true,juce::dontSendNotification);scope.setButtonText("MODULE");scope.setIndicator(juce::Colour(0xffe3ad60));
   auto panel=std::make_unique<DynamicEqPanel>(p,id,std::move(*info),cap,pointer,std::move(remove),
    [safe](bool focus){if(safe!=nullptr)safe->setModuleFocus(focus);});
   dynamicEqPanel=panel.get();rack.setModuleEditor(std::move(panel),true);dynamicEqPanel->setFocused(true);
  }
  else if(info->stabilizer||info->bass||info->transient||info->exciter||info->maximizer){
   scope.setToggleState(true,juce::dontSendNotification);scope.setButtonText("MODULE");scope.setIndicator(juce::Colour(0xffe3ad60));
   auto panel=std::make_unique<Panel>(*info,cap,pointer,std::move(remove),[safe](bool focus){
    if(safe==nullptr)return;
    if(focus&&!safe->scope.getToggleState()){
     safe->scope.setToggleState(true,juce::dontSendNotification);
     safe->scope.setButtonText("MODULE");
     safe->scope.setIndicator(juce::Colour(0xffe3ad60));
     safe->sourceChanged();
    }
    safe->setModuleFocus(focus);
   },[safe](bool enabled){
    if(safe==nullptr)return;
    safe->delta.setToggleState(enabled,juce::dontSendNotification);
    safe->sourceChanged();
   },[safe,id]{if(safe!=nullptr){safe->p.toggleSlotBypass(id);safe->rack.refreshRack();}});
   stabilizerPanel=panel.get();stabilizerPanel->setDelta(delta.getToggleState());
   stabilizerPanel->setRackOff(rackBypass.getToggleState());
   rack.setModuleEditor(std::move(panel),true,RackEditor::ModuleLayout::analyzerAndBay);
  }
  else rack.setModuleEditor(std::make_unique<Panel>(*info,cap,pointer,std::move(remove)));
  updateRackHeaderVisibility();
  sourceChanged();
 }
 void menu(int slot){select(0);auto names=p.moduleNames();juce::PopupMenu m;for(int i=0;i<names.size();++i)m.addItem(i+1,"Add "+names[i]);if(names.isEmpty())m.addItem(999,"No compatible modules installed",false,false);juce::Component::SafePointer<PluginRackEditor> safe(this);m.showMenuAsync(juce::PopupMenu::Options(),[safe,slot](int choice){if(safe!=nullptr&&choice>0&&choice<999&&safe->p.addModule(slot,size_t(choice-1))){safe->refresh();safe->select(safe->order.slots()[size_t(slot)]);}});}
 void timerCallback()override{
  if(seenEpoch!=p.editorEpoch()){
   seenEpoch=p.editorEpoch();refresh();
   const auto& slots=order.slots();
   select(selected&&std::find(slots.begin(),slots.end(),selected)!=slots.end()?selected:0);
  }
  ModuleRackMeters m;for(int i=0;i<7&&p.readMeters(m);++i)rack.setGlobalLevels(m.input,m.output);
  if(stabilizerPanel){
   if(stabilizerPanel->displaysMaximizer()){
    const auto& slots=order.slots();
    const auto last=std::find_if(slots.rbegin(),slots.rend(),[](auto id){return id!=0;});
    stabilizerPanel->setMaximizerLast(last==slots.rend()||*last==selected);
   }else{
    std::array<float,MLP_STABILIZER_RESPONSE_SIZE> response{};
    if(p.stabilizerResponse(selected,response))stabilizerPanel->setResponse(response);
   }
  }
  bool got=false;
  double maximizerSeconds=0.;
  uint64_t analysisEpoch=0;
  for(int i=0;i<4&&p.readAnalysis(frame);++i)if(frame.sourceId==(scope.getToggleState()?selected:0)){
   const bool accepted=history.accept(frame);got=accepted||got;
   if(accepted&&compressorPanel)compressorPanel->acceptAnalysis(frame);
   if(accepted&&spectralPanel)spectralPanel->acceptAnalysis(frame);
   if(accepted&&stabilizerPanel&&frame.sourceId==selected){
    if(stabilizerPanel->displaysMaximizer()){
     maximizerSeconds=double(frame.endSample)/frame.sampleRate;
     analysisEpoch=frame.epoch;
    }else stabilizerPanel->acceptAnalysis(frame);
   }
  }
  if(!got)return;
  if(maximizerSeconds>0.){
   stabilizerPanel->acceptMaximizerReadings(p.moduleDynamics(selected,MLP_MAXIMIZER_PEAKS_FIELD),
                                           p.moduleDynamics(selected,MLP_MAXIMIZER_REDUCTION_FIELD),
                                           p.moduleDynamics(selected,MLP_MAXIMIZER_LOUDNESS_FIELD),
                                           uint32_t(p.moduleDynamics(selected,MLP_MAXIMIZER_DETECTION_FIELD)),
                                           maximizerSeconds,analysisEpoch);
  }
  rack.setSpectrum(spectralDisplay.traces(history,1./30.),float(std::min(20000.,history.sampleRate()*.5)));
  auto images=renderSpectralCurtain(history,true);
  rack.setHeatmaps(images[0],images[1],images[2]);
 }
 PluginProcessor& p;AssetLoader assets;RackOrder order;juce::Image cap,pointer;RackEditor rack;StudioButton scope{"GLOBAL"},delta{"DELTA LISTEN"};CompressorPanel* compressorPanel=nullptr;SpectralEqPanel* spectralPanel=nullptr;DynamicEqPanel* dynamicEqPanel=nullptr;Panel* stabilizerPanel=nullptr;uint64_t selected=0,seenEpoch=0;AnalysisHistory history;AnalysisFrame frame;SpectralDisplay spectralDisplay;
 StudioButton preset{"PRESETS"},compareA{"A"},compareB{"B"},rackBypass{"RACK ON"};
 std::array<juce::MemoryBlock,2> snapshots;
 size_t activeSnapshot=0;
 std::unique_ptr<juce::FileChooser> presetFile;
};
juce::AudioProcessorEditor* PluginProcessor::createEditor(){return new PluginRackEditor(*this);}
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new ml::PluginProcessor();}
#if defined(MLP_EDITOR_TEST)
juce::AudioProcessor* createMasterLabProEditorFixture(const juce::File& root){return new ml::PluginProcessor(root);}
#endif
