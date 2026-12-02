#include <juce_audio_processors/juce_audio_processors.h>
#include "RackTiles.h"
#include "RackState.h"
#include "MeasurementViews.h"
#include "RotaryParameterControl.h"
#include "StudioControls.h"
#include "masterlabpro_input_compressor.h"
#include "StereoArchitectSettings.h"
#include "masterlabpro_spectral_eq.h"
#include "masterlabpro_dynamic_eq.h"
#include "masterlabpro_stabilizer.h"
#include "masterlabpro_bass_architect.h"
#include "masterlabpro_transient_processor.h"
#include "masterlabpro_sound_exciter.h"
#include "masterlabpro_final_maximizer.h"
#include <memory>
#include <vector>
#include <iostream>
#include <numbers>
#include <tuple>
extern juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
extern juce::AudioProcessor* createMasterLabProEditorFixture(const juce::File&);
namespace {
template<class T> T* find(juce::Component& c){
 if(auto* result=dynamic_cast<T*>(&c))return result;
 for(int i=0;i<c.getNumChildComponents();++i)if(auto* result=find<T>(*c.getChildComponent(i)))return result;
 return nullptr;
}
juce::Component* named(juce::Component& c,const juce::String& name){
 if(c.getName()==name)return &c;
 for(int i=0;i<c.getNumChildComponents();++i)if(auto* result=named(*c.getChildComponent(i),name))return result;
 return nullptr;
}
juce::MouseEvent mouse(juce::Component& c,juce::ModifierKeys mods,juce::Point<float> pos={10.f,10.f}){
 const auto now=juce::Time::getCurrentTime();
 return {juce::Desktop::getInstance().getMainMouseSource(),pos,mods,1.f,0.f,0.f,0.f,0.f,&c,&c,now,pos,now,1,false};
}
void click(juce::Component& c){juce::Component* component=&c;const auto point=c.getLocalBounds().toFloat().getCentre();component->mouseDown(mouse(c,juce::ModifierKeys::leftButtonModifier,point));component->mouseUp(mouse(c,juce::ModifierKeys{},point));}
bool saveSnapshot(juce::AudioProcessorEditor& editor,const juce::String& name,float scale=1.f){
 const auto snapshot=editor.createComponentSnapshot(editor.getLocalBounds(),true,scale);
 auto file=juce::File::getCurrentWorkingDirectory().getChildFile(name);
 if(!file.deleteFile())return false;
 juce::FileOutputStream stream(file);
 return snapshot.isValid()&&stream.openedOk()&&juce::PNGImageFormat().writeImageToStream(snapshot,stream);
}
}
int main(int argc,char** argv){
 std::cout<<std::unitbuf;std::cerr<<std::unitbuf;
 std::cout<<"Starting native editor fixture\n";
 juce::ScopedJuceInitialiser_GUI gui;
 auto create=[&]{return std::unique_ptr<juce::AudioProcessor>(argc==2?createMasterLabProEditorFixture(juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[1]))):createPluginFilter());};
 auto p=create();p->prepareToPlay(48000,256);
 std::cout<<"Gain processor prepared\n";
 ml::RackState state;ml::SavedModule m;m.instance=1;m.typeHi=0x4d4c505445434800ull;m.typeLo=0x6761696e00000002ull;m.version=1;m.lane=0;m.slot=0;m.parameters.push_back({1,6});state.modules.push_back(m);
 std::vector<uint8_t> bytes;if(!ml::RackStateCodec::encode(state,bytes))return 1;p->setStateInformation(bytes.data(),int(bytes.size()));
 std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());if(!editor)return 2;
 auto* tiles=find<ml::RackTiles>(*editor);if(!tiles||tiles->getNumChildComponents()!=10)return 3;
 for(int i=0;i<10;++i){auto* card=tiles->getChildComponent(i);if(card->getHeight()<35||card->getX()!=0||(i&&card->getY()<tiles->getChildComponent(i-1)->getBottom())){std::cerr<<"Signal rail slot layout invalid\n";return 24;}}
 for(int i=0;i<100;++i){
  auto* tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
  auto* panel=named(*editor,"MasterLabPro Module Panel");if(!panel)return 4;
  auto* knob=find<ml::RotaryParameterControl>(*panel);if(!knob)return 5;
  if(knob->getName()!="Gain"||!knob->valueText().endsWith(" dB")||knob->dialDiameter()<65.f){
   std::cerr<<"Gain knob: "<<knob->getName()<<" / "<<knob->valueText()<<" / "<<knob->dialDiameter()<<'\n';return 7;
  }
  knob->mouseDown(mouse(*knob,juce::ModifierKeys::rightButtonModifier));
  if(knob->valueText()!="0.00 dB"){std::cerr<<"Reset: "<<knob->valueText()<<'\n';return 8;}
 }
 // Empty tile must clear selection and open a menu without dereferencing ID zero.
 if(argc==1){
  auto* empty=tiles->getChildComponent(1);empty->mouseDown(mouse(*empty,juce::ModifierKeys::leftButtonModifier));
  if(named(*editor,"MasterLabPro Module Panel"))return 6;
  juce::PopupMenu::dismissAllActiveMenus();
  std::cout<<"PASS native empty-slot popup\n";
 }
 editor.reset();p->releaseResources();p.reset();
 std::cout<<"Gain processor destroyed before compressor fixture\n";
 std::cout<<"PASS actual plugin editor: 100 selections and knob resets\n";
 std::cout<<"Creating compressor fixture\n";
 auto compressor=create();
 std::cout<<"Compressor processor created\n";
 compressor->prepareToPlay(48000,256);
 state.modules[0].typeHi=MLP_INPUT_COMPRESSOR_HI;
 state.modules[0].typeLo=MLP_INPUT_COMPRESSOR_LO;
 state.modules[0].parameters={{103,-20},{113,3}};
 std::cout<<"Encoding compressor state\n";
 if(!ml::RackStateCodec::encode(state,bytes))return 9;
 std::cout<<"Compressor state encoded\n";
 compressor->setStateInformation(bytes.data(),int(bytes.size()));
 std::cout<<"Compressor state restored\n";
 editor.reset(compressor->createEditor());
 std::cout<<"Compressor editor created\n";
 tiles=find<ml::RackTiles>(*editor);
 if(!tiles)return 10;
 std::cout<<"Compressor rack tiles found\n";
 auto* tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 std::cout<<"Compressor rack tile selected\n";
 std::cout<<"Searching compressor panel name\n";
 auto* panel=named(*editor,"Input Compressor Panel");
 std::cout<<"Compressor panel name search complete: "<<(panel?"found":"missing")<<"\n";
 if(panel)std::cout<<"Searching compressor Stereo Link control\n";
 auto* stereoLink=panel?named(*panel,"STEREO LINK"):nullptr;
 std::cout<<"Compressor Stereo Link search complete: "<<(stereoLink?"found":"missing")<<"\n";
 if(!panel||!stereoLink)return 11;
 std::cout<<"Compressor panel acquired\n";
 const juce::Component* firstHeaderButton=nullptr;
 for(const auto* name:{"Compressor LOW","Compressor MID","Compressor HIGH","Compressor SUM","Compressor CROSSOVER","Compressor Mode","Compressor Bypass","Compressor Delta Listen","Compressor Module Focus","Compressor Remove"}){
  auto* button=named(*panel,name);
  if(!button){std::cerr<<"Missing compressor header button: "<<name<<'\n';return 29;}
  const auto bounds=button->getBounds();
  if(bounds.isEmpty()||!panel->getLocalBounds().contains(bounds)||bounds.getWidth()<70){
   std::cerr<<"Compressor header button clipped or too small: "<<name<<" bounds="<<bounds.toString()<<'\n';return 30;
  }
  if(!firstHeaderButton)firstHeaderButton=button;
  else if(bounds.getY()!=firstHeaderButton->getY()||bounds.getHeight()!=firstHeaderButton->getHeight()){
   std::cerr<<"Compressor header is not a single aligned row\n";return 31;
  }
 }
 std::cout<<"Compressor header layout verified\n";
 for(const auto* name:{"LOW compression enable","MID compression enable","HIGH compression enable","SUM compression enable"})if(named(*panel,name)){std::cerr<<"Separate ON/OFF button remains: "<<name<<'\n';return 32;}
 auto* lowButton=dynamic_cast<juce::Button*>(named(*panel,"Compressor LOW"));
 const auto compressorParameters=compressor->getParameters();
 auto* lowEnable=compressorParameters.getUnchecked(38);
 if(!lowButton||!lowEnable)return 33;
 juce::Component* lowComponent=lowButton;
 const auto lowButtonPoint=lowButton->getLocalBounds().toFloat().getCentre();
 const auto lowMouseDown=mouse(*lowButton,juce::ModifierKeys::leftButtonModifier,lowButtonPoint);
 const auto lowMouseUp=mouse(*lowButton,juce::ModifierKeys{},lowButtonPoint);
 lowComponent->mouseDown(lowMouseDown);lowComponent->mouseUp(lowMouseUp);
 if(!lowButton->getToggleState()){std::cerr<<"Single click failed to select compressor band\n";return 34;}
 std::cout<<"Compressor band click verified\n";
 auto* threshold=dynamic_cast<juce::RangedAudioParameter*>(compressorParameters.getUnchecked(6));auto* thresholdControl=named(*panel,"THRESHOLD");
 auto* thresholdKnob=dynamic_cast<ml::RotaryParameterControl*>(thresholdControl);
 std::cout<<"Threshold control lookup: "<<(threshold&&thresholdKnob?"found":"missing")<<"\n";
 if(!threshold||!thresholdKnob)return 56;
 // Compressor parameters are exposed to JUCE as normalized 0..1 lanes; 0 dB
 // is the maximum (normalized 1) for the -60..0 dB threshold range.
 constexpr float thresholdNeutral=1.f;threshold->setValue(.65f);
 std::cout<<"Threshold set for reset check: "<<threshold->getValue()<<"\n";
 const auto knobPoint=thresholdKnob->getLocalBounds().toFloat().getCentre();
 thresholdKnob->mouseDown(mouse(*thresholdKnob,juce::ModifierKeys::rightButtonModifier,knobPoint));
 std::cout<<"Threshold reset gesture complete: "<<threshold->getValue()<<" expected "<<thresholdNeutral<<"\n";
 if(std::abs(threshold->getValue()-thresholdNeutral)>.001f)return 57;
 threshold->setValue(.5f);
 const auto beforeAutomation=threshold->getValue();
 std::cout<<"Threshold automation gesture begin\n";
 thresholdKnob->mouseDown(mouse(*thresholdKnob,juce::ModifierKeys::leftButtonModifier,knobPoint));
 thresholdKnob->mouseDrag(mouse(*thresholdKnob,juce::ModifierKeys::leftButtonModifier,{knobPoint.x,knobPoint.y-24.f}));
 thresholdKnob->mouseUp(mouse(*thresholdKnob,juce::ModifierKeys{},knobPoint));
 std::cout<<"Threshold automation gesture complete: "<<threshold->getValue()<<"\n";
 if(std::abs(threshold->getValue()-beforeAutomation)<.001f){std::cerr<<"Compressor knob gesture did not update its host parameter\n";return 58;}
 std::cout<<"Compressor knob automation verified\n";
 const auto enabledBeforeDoubleClick=lowEnable->getValue();
 const auto doubleClick=mouse(*lowButton,juce::ModifierKeys::leftButtonModifier,lowButton->getLocalBounds().toFloat().getCentre());
 lowComponent->mouseDoubleClick(doubleClick);
 if(lowEnable->getValue()==enabledBeforeDoubleClick){std::cerr<<"Double click failed to toggle compressor band DSP\n";return 35;}
 for(const auto* name:{"Transfer Analyzer Expand","Spectrum Analyzer Expand","Oscilloscope Analyzer Expand"})if(!named(*panel,name))return 36;
 // Exercise mode, delta, and focus controls before rendering from the live signal.
 auto* analogButton=named(*panel,"Compressor Mode");auto* deltaButton=named(*panel,"Compressor Delta Listen");auto* focusButton=named(*panel,"Compressor Module Focus");
 if(!analogButton||!deltaButton||!focusButton)return 43;
 click(*analogButton);if(compressorParameters.getUnchecked(4)->getValue()<.99f)return 44;
 if(!saveSnapshot(*editor,"input-compressor-ANALOG-control.png"))return 45;
 click(*analogButton);if(compressorParameters.getUnchecked(4)->getValue()>.01f)return 46;
 click(*deltaButton);if(dynamic_cast<juce::Button*>(deltaButton)->getButtonText()!="DELTA ON")return 47;
 click(*deltaButton); // keep the signal path out of delta monitoring during the DSP check
 // Selecting the compressor opens its editor in focus so the controls are immediately usable.
 if(panel->getHeight()<500||panel->getY()>12){std::cerr<<"Compressor editor did not open in Module Focus: "<<panel->getBounds().toString()<<'\n';return 49;}
 if(auto* dial=find<ml::RotaryParameterControl>(*panel);!dial||dial->dialDiameter()<75.f){std::cerr<<"Focused compressor dial diameter: "<<(dial?dial->dialDiameter():0.f)<<'\n';return 15;}
 click(*focusButton);
 if(panel->getHeight()>=500){std::cerr<<"Module Focus exit did not return to rack view\n";return 53;}
 click(*focusButton);
 if(panel->getHeight()<500)return 49;
 for(const auto [w,h,label]:{std::tuple<int,int,const char*>{1200,750,"100"},{960,600,"150"},{800,500,"200"}}){
  editor->setSize(w,h);juce::Timer::callPendingTimersSynchronously();
  if(panel->getHeight()<h-25)return 59;
  for(const auto* name:{"Compressor LOW","Compressor MID","Compressor HIGH","Compressor SUM","Compressor CROSSOVER"}){
   auto* button=named(*panel,name);
   if(!button||button->getWidth()<70||button->getY()!=firstHeaderButton->getY())return 67;
  }
  if(auto* control=find<ml::RotaryParameterControl>(*panel);!control||control->dialDiameter()<50.f)return 60;
  if(!saveSnapshot(*editor,juce::String("input-compressor-resize-")+label+".png"))return 61;
 }
 editor->setSize(1200,750);
 click(*focusButton);
 if(panel->getHeight()>=500){std::cerr<<"Module Focus did not return to rack view\n";return 53;}
 juce::AudioBuffer<float> audio(2,256);juce::MidiBuffer midi;
 for(int block=0;block<120;++block){
  for(int ch=0;ch<2;++ch)for(int i=0;i<256;++i)audio.setSample(ch,i,0.5f);
  compressor->processBlock(audio,midi);
 }
 if(audio.getSample(0,255)>.2f)return 12;
 for(int block=0;block<64;++block){
  for(int i=0;i<256;++i){
   const auto time=double(block*256+i)/48000.;
   const auto value=float(.55*std::sin(2*std::numbers::pi*997*time)+.15*std::sin(2*std::numbers::pi*120*time));
   audio.setSample(0,i,value);audio.setSample(1,i,value*.85f);
  }
  compressor->processBlock(audio,midi);
  if(block%8==7){juce::Thread::sleep(35);juce::Timer::callPendingTimersSynchronously();}
 }
 juce::Timer::callPendingTimersSynchronously();
 for(const auto* name:{"Compressor LOW","Compressor MID","Compressor HIGH","Compressor SUM","Compressor CROSSOVER"}){
  auto* button=named(*panel,name);if(!button)return 41;click(*button);
  auto* bandButton=dynamic_cast<juce::Button*>(button);if(!bandButton||!bandButton->getToggleState())return 62;
  const auto bandName=juce::String(name).fromLastOccurrenceOf(" ",false,false);
  if(bandName!="CROSSOVER"){
   const size_t index=bandName=="LOW"?38:bandName=="MID"?39:bandName=="HIGH"?40:41;
   auto* enable=compressorParameters.getUnchecked(int(index));const auto before=enable->getValue();juce::Component* c=button;
   c->mouseDoubleClick(mouse(*button,juce::ModifierKeys::leftButtonModifier,button->getLocalBounds().toFloat().getCentre()));
   if(enable->getValue()==before)return 63;
   if(bandName=="LOW"&&enable->getValue()>.5f&&!saveSnapshot(*editor,"input-compressor-LOW-ON.png"))return 64;
   if(bandName!="LOW"&&!saveSnapshot(*editor,"input-compressor-"+bandName+"-OFF.png"))return 66;
   c->mouseDoubleClick(mouse(*button,juce::ModifierKeys::leftButtonModifier,button->getLocalBounds().toFloat().getCentre()));
   if(enable->getValue()!=before)return 65;
  }
  if(!saveSnapshot(*editor,"input-compressor-"+bandName+".png"))return 42;
 }
 click(*analogButton);if(!saveSnapshot(*editor,"input-compressor-ANALOG.png"))return 45;click(*analogButton);
 if(!saveSnapshot(*editor,"input-compressor-DIGITAL.png"))return 48;
 click(*deltaButton);
 for(int block=0;block<20;++block){for(int i=0;i<256;++i){const auto value=float(.4*std::sin(2*std::numbers::pi*997.*double(block*256+i)/48000.));audio.setSample(0,i,value);audio.setSample(1,i,value*.9f);}compressor->processBlock(audio,midi);if(block%4==3){juce::Thread::sleep(35);juce::Timer::callPendingTimersSynchronously();}}
 if(!saveSnapshot(*editor,"input-compressor-DELTA.png"))return 55;click(*deltaButton);
 click(*focusButton);
 if(!saveSnapshot(*editor,"input-compressor-MODULE-FOCUS-100.png")||!saveSnapshot(*editor,"input-compressor-MODULE-FOCUS-150.png",1.5f)||!saveSnapshot(*editor,"input-compressor-MODULE-FOCUS-200.png",2.f))return 50;
 click(*named(*panel,"Spectrum Analyzer Expand"));if(!saveSnapshot(*editor,"input-compressor-SPECTRUM-ZOOM.png"))return 51;click(*named(*panel,"Spectrum Analyzer Expand"));
 click(*named(*panel,"Oscilloscope Analyzer Expand"));if(!saveSnapshot(*editor,"input-compressor-OSCILLOSCOPE-ZOOM.png"))return 52;click(*named(*panel,"Oscilloscope Analyzer Expand"));
 click(*focusButton);
 if(panel->getHeight()>=500)return 53;
 for(int scale:{100,150,200}){
  auto snapshot=editor->createComponentSnapshot(editor->getLocalBounds(),true,float(scale)/100);
  auto file=juce::File::getCurrentWorkingDirectory().getChildFile("input-compressor-"+juce::String(scale)+".png");
  if(!file.deleteFile())return 13;
  juce::FileOutputStream stream(file);
  if(!snapshot.isValid()||!stream.openedOk()||!juce::PNGImageFormat().writeImageToStream(snapshot,stream))return 14;
 }
 editor.reset();compressor->releaseResources();
 std::cout<<"PASS Input Compressor editor and three scaled renders\n";
 std::cout<<"Creating Stereo Architect fixture processor\n";
 auto stereo=create();
 std::cout<<"Stereo Architect processor created\n";
 stereo->prepareToPlay(48000,256);
 std::cout<<"Stereo Architect processor prepared\n";
 state.modules[0].typeHi=ml::stereoTypeHi;state.modules[0].typeLo=ml::stereoTypeLo;
 state.modules[0].parameters={{1,0},{2,75},{6,140},{7,125}};
 if(!ml::RackStateCodec::encode(state,bytes))return 16;
 std::cout<<"Stereo Architect state encoded\n";
 stereo->setStateInformation(bytes.data(),int(bytes.size()));
 std::cout<<"Stereo Architect state restored\n";
 editor.reset(stereo->createEditor());
 std::cout<<"Stereo Architect editor created\n";
 tiles=find<ml::RackTiles>(*editor);
 if(!tiles)return 17;
 tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 // Replacing an already selected Stereo panel must keep the new scope tap active.
 tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 std::cout<<"Stereo Architect module selected\n";
 auto* stereoPanel=named(*editor,"Stereo Architect Panel");if(!stereoPanel)return 18;
 auto* modeButton=dynamic_cast<juce::Button*>(named(*stereoPanel,"Stereo Mode"));
 auto* stereoizeButton=dynamic_cast<juce::Button*>(named(*stereoPanel,"Stereoize Enable"));
 auto* monoCompatibilityButton=dynamic_cast<juce::Button*>(named(*stereoPanel,"Mono Compatibility"));
 if(!modeButton||!stereoizeButton||!monoCompatibilityButton||stereo->getParameters().size()<28)return 25;
 juce::Component* modeComponent=modeButton;
 const auto modePoint=modeButton->getLocalBounds().toFloat().getCentre();
 const auto modeDown=mouse(*modeButton,juce::ModifierKeys::leftButtonModifier,modePoint);
 const auto modeUp=mouse(*modeButton,juce::ModifierKeys{},modePoint);
 modeComponent->mouseDown(modeDown);modeComponent->mouseUp(modeUp);
 std::cout<<"Stereo Architect mode button clicked\n";
 auto stereoParameters=stereo->getParameters();
 std::cout<<"Stereo host parameter count: "<<stereoParameters.size()<<"\n";
 if(stereoParameters.size()<27)return 33;
 auto* modeParameter=stereoParameters.getUnchecked(14);
 if(!modeParameter)return 34;
 const auto modeHostValue=modeParameter->getValue();
 std::cout<<"Stereo host mode value: "<<modeHostValue<<"\n";
 if(modeHostValue<.49f||modeHostValue>.51f)return 26;
 auto* monoStudio=dynamic_cast<ml::StudioButton*>(monoCompatibilityButton);auto* stereoizeStudio=dynamic_cast<ml::StudioButton*>(stereoizeButton);
 if(!monoStudio||!stereoizeStudio||stereoParameters.getUnchecked(27)->getValue()>.01f||monoCompatibilityButton->getButtonText()!="MONO OFF"||monoStudio->indicatorColour()!=juce::Colours::red)return 87;
 click(*monoCompatibilityButton);
 if(stereoParameters.getUnchecked(27)->getValue()<.99f||monoCompatibilityButton->getButtonText()!="MONO ON"||monoStudio->indicatorColour()!=juce::Colours::limegreen)return 88;
 click(*monoCompatibilityButton);
 if(stereoParameters.getUnchecked(27)->getValue()>.01f||monoCompatibilityButton->getButtonText()!="MONO OFF")return 89;
 juce::Component* stereoizeComponent=stereoizeButton;
 const auto stereoizePoint=stereoizeButton->getLocalBounds().toFloat().getCentre();
 const auto stereoizeDown=mouse(*stereoizeButton,juce::ModifierKeys::leftButtonModifier,stereoizePoint);
 const auto stereoizeUp=mouse(*stereoizeButton,juce::ModifierKeys{},stereoizePoint);
 stereoizeComponent->mouseDown(stereoizeDown);stereoizeComponent->mouseUp(stereoizeUp);
 if(stereoParameters.getUnchecked(22)->getValue()<.99f)return 27;
 if(stereoizeButton->getButtonText()!="STEREOIZE ON"||stereoizeStudio->indicatorColour()!=juce::Colours::limegreen)return 90;
 click(*stereoizeButton);if(stereoParameters.getUnchecked(22)->getValue()>.01f||stereoizeStudio->indicatorColour()!=juce::Colours::red)return 91;click(*stereoizeButton);
 std::cout<<"Stereoize button clicked\n";
 const auto bandStateBefore=stereoParameters.getUnchecked(15)->getValue();
 const int stereoAreaHeight=stereoPanel->getHeight()-8;
 const int stereoPlotHeight=stereoAreaHeight-30-29;
 const int stereoControlsHeight=std::min(115,stereoPlotHeight/2);
 const float bandLabelY=float(stereoPanel->getHeight()-57-stereoControlsHeight+10);
 const auto bandTogglePoint=juce::Point<float>(float(stereoPanel->getWidth())*.2f,bandLabelY);
 const auto bandToggle=mouse(*stereoPanel,juce::ModifierKeys::leftButtonModifier,bandTogglePoint);
 stereoPanel->mouseDown(bandToggle);stereoPanel->mouseUp(bandToggle);
 if(stereoParameters.getUnchecked(15)->getValue()==bandStateBefore){std::cerr<<"Stereo per-band switch did not change its host parameter\n";return 28;}
 // Exercise real editor gesture, not just screenshot creation.
 std::array<float,7> widthsBefore{};for(int i=0;i<7;++i)widthsBefore[size_t(i)]=stereoParameters.getUnchecked(i)->getValue();
 const auto point=juce::Point<float>(float(stereoPanel->getWidth())*.20f,float(stereoPanel->getHeight())*.24f);
 const auto down=mouse(*stereoPanel,juce::ModifierKeys::leftButtonModifier,point);
 stereoPanel->mouseDown(down);stereoPanel->mouseUp(down);
 bool changed=false;for(int i=0;i<7;++i)if(stereoParameters.getUnchecked(i)->getValue()!=widthsBefore[size_t(i)])changed=true;
 if(!changed){std::cerr<<"Stereo band mouse gesture did not change a parameter\n";return 21;}
 std::cout<<"PASS Stereo band gesture\n";
 for(int block=0;block<64;++block){
  for(int i=0;i<256;++i){
   const auto time=double(block*256+i)/48000.;
   const auto mid=float(.25*std::sin(2*std::numbers::pi*200*time));
   const auto side=float(.18*std::sin(2*std::numbers::pi*4500*time));
   audio.setSample(0,i,mid+side);audio.setSample(1,i,mid-side);
  }
  stereo->processBlock(audio,midi);
  if(block%8==7){juce::Thread::sleep(35);juce::Timer::callPendingTimersSynchronously();}
 }
 auto* rackSpectrum=find<ml::SpectrumView>(*editor);
 auto* rackHeatmap=find<ml::HeatMapView>(*editor);
 auto* stereoFocus=dynamic_cast<juce::Button*>(named(*stereoPanel,"Stereo Architect Module Focus"));
 const bool hasBleed=!rackSpectrum||rackSpectrum->isVisible();
 const bool lacksFocus=!stereoFocus||!stereoFocus->isVisible();
 if(hasBleed||lacksFocus){
  if(hasBleed)std::cerr<<"Rack spectrum still visible behind Stereo Architect\n";
  if(lacksFocus)std::cerr<<"Stereo Architect Module Focus is missing\n";
  saveSnapshot(*editor,"stereo-architect-regression-before.png");
  return 148;
 }
 if(!rackHeatmap||!rackHeatmap->isVisible()||!tiles->isVisible())return 149;
 auto* presetButton=named(*editor,"PRESETS");
 if(!presetButton||!presetButton->isVisible())return 155;
 const auto rackBounds=stereoPanel->getBounds();
 click(*stereoFocus);
 if(tiles->isVisible()||rackHeatmap->isVisible()||rackSpectrum->isVisible()||
    stereoPanel->getWidth()<=rackBounds.getWidth()||!stereoFocus->isVisible())return 150;
 if(presetButton->isVisible()){std::cerr<<"Rack header overlaps Stereo Architect Focus\n";return 156;}
 if(!saveSnapshot(*editor,"stereo-architect-module-focus.png"))return 151;
 click(*stereoFocus);
 if(!tiles->isVisible()||!rackHeatmap->isVisible()||rackSpectrum->isVisible()||
    stereoPanel->getBounds()!=rackBounds||!presetButton->isVisible())return 152;
 const auto originalSize=editor->getLocalBounds();
 editor->setSize(800,500);
 for(auto* control:{modeButton,stereoizeButton,monoCompatibilityButton,stereoFocus}){
  const auto bounds=control->getBounds();
  if(bounds.getWidth()<60||!stereoPanel->getLocalBounds().contains(bounds)||
     stereoPanel->getComponentAt(bounds.getCentre())!=control)return 153;
 }
 if(!saveSnapshot(*editor,"stereo-architect-compact.png"))return 154;
 editor->setSize(originalSize.getWidth(),originalSize.getHeight());
 for(int scale:{100,150,200}){
  const auto snapshot=editor->createComponentSnapshot(editor->getLocalBounds(),true,float(scale)/100);
  auto file=juce::File::getCurrentWorkingDirectory().getChildFile("stereo-architect-"+juce::String(scale)+".png");
  if(!file.deleteFile())return 19;
  juce::FileOutputStream stream(file);
  if(!snapshot.isValid()||!stream.openedOk()||!juce::PNGImageFormat().writeImageToStream(snapshot,stream))return 20;
 }
 editor.reset();stereo->releaseResources();
 std::cout<<"PASS Stereo Architect editor and three scaled renders\n";
 std::cout<<"Creating Spectral EQ fixture processor\n";
 auto spectral=create();spectral->prepareToPlay(48000,256);
 state.modules[0].typeHi=MLP_SPECTRAL_EQ_TYPE_HI;state.modules[0].typeLo=MLP_SPECTRAL_EQ_TYPE_LO;
 state.modules[0].parameters={{2,6},{49,0}};
 if(!ml::RackStateCodec::encode(state,bytes))return 68;
 spectral->setStateInformation(bytes.data(),int(bytes.size()));editor.reset(spectral->createEditor());
 tiles=find<ml::RackTiles>(*editor);if(!tiles)return 69;
 tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 auto* eqPanel=named(*editor,"Spectral EQ Panel");if(!eqPanel)return 70;
 const juce::Component* firstBand=nullptr;
 for(int band=1;band<=16;++band){
  const auto name=juce::String("Spectral EQ Band ")+juce::String(band).paddedLeft('0',2);auto* button=named(*eqPanel,name);
  if(!button||button->getWidth()<30||button->getHeight()<20||!eqPanel->getLocalBounds().contains(button->getBounds())){std::cerr<<"Spectral EQ band button missing or clipped: "<<name<<'\n';return 71;}
  if(!firstBand)firstBand=button;else if(button->getY()!=firstBand->getY()||button->getHeight()!=firstBand->getHeight())return 72;
 }
 auto* focus=dynamic_cast<juce::Button*>(named(*eqPanel,"Spectral EQ Module Focus"));if(!focus||eqPanel->getHeight()<500)return 81;
 click(*focus);if(eqPanel->getHeight()>=500)return 82;click(*focus);if(eqPanel->getHeight()<500)return 83;
 auto* mode=dynamic_cast<juce::Button*>(named(*eqPanel,"Spectral EQ Channel Mode"));if(!mode)return 73;
 auto* character=dynamic_cast<juce::Button*>(named(*eqPanel,"Spectral EQ Analog Character"));auto* filterType=dynamic_cast<juce::ComboBox*>(named(*eqPanel,"Spectral EQ Filter Type"));if(!character||!filterType||filterType->getNumItems()!=6||filterType->getWidth()<150)return 84;
 const auto eqParameters=spectral->getParameters();if(eqParameters.size()<MLP_SPECTRAL_EQ_PARAMETER_COUNT)return 74;
 auto* hostMode=eqParameters.getUnchecked(MLP_SPECTRAL_EQ_MODE_PARAMETER-1);const auto modeBefore=hostMode->getValue();click(*mode);
 if(hostMode->getValue()==modeBefore)return 75;
 auto* bandOne=dynamic_cast<juce::Button*>(named(*eqPanel,"Spectral EQ Band 01"));if(!bandOne)return 76;click(*bandOne);
 filterType->setSelectedId(5,juce::sendNotificationSync);
 if(eqParameters.getUnchecked(49)->getValue()<.79f){std::cerr<<"Spectral EQ low-pass selector failed to update its host parameter\n";return 85;}
 juce::Timer::callPendingTimersSynchronously();
 auto* disabledGain=dynamic_cast<ml::RotaryParameterControl*>(named(*eqPanel,"Gain not used"));if(!disabledGain||disabledGain->isEnabled())return 92;
 filterType->setSelectedId(1,juce::sendNotificationSync);if(eqParameters.getUnchecked(49)->getValue()>.01f)return 93;
 const auto characterBefore=eqParameters.getUnchecked(641)->getValue();click(*character);
 if(eqParameters.getUnchecked(641)->getValue()<.99f||characterBefore>.01f){std::cerr<<"Spectral EQ Analog character failed to update host state\n";return 86;}
 click(*character);
 auto* gainControl=dynamic_cast<ml::RotaryParameterControl*>(named(*eqPanel,"Band 01 Gain"));if(!gainControl)return 77;
 auto* hostGain=eqParameters.getUnchecked(1);const auto gainBefore=hostGain->getValue();const auto gainPoint=gainControl->getLocalBounds().toFloat().getCentre();
 gainControl->mouseDown(mouse(*gainControl,juce::ModifierKeys::leftButtonModifier,gainPoint));
 gainControl->mouseDrag(mouse(*gainControl,juce::ModifierKeys::leftButtonModifier,{gainPoint.x,gainPoint.y-22.f}));
 gainControl->mouseUp(mouse(*gainControl,juce::ModifierKeys{},gainPoint));
 if(std::abs(hostGain->getValue()-gainBefore)<.001f){std::cerr<<"Spectral EQ band control failed to update host parameter\n";return 78;}
 if(named(*eqPanel,"Dynamic Amount")||named(*eqPanel,"Dynamic Threshold")||named(*eqPanel,"Dynamic Attack")||named(*eqPanel,"Dynamic Release"))return 79;
 juce::AudioBuffer<float> eqAudio(2,256);juce::MidiBuffer eqMidi;
 for(int block=0;block<48;++block){
  for(int i=0;i<eqAudio.getNumSamples();++i){const float sample=.3f*std::sin(float(2.*std::numbers::pi*1000.*double(block*eqAudio.getNumSamples()+i)/48000.));eqAudio.setSample(0,i,sample);eqAudio.setSample(1,i,sample);}
  spectral->processBlock(eqAudio,eqMidi);juce::Timer::callPendingTimersSynchronously();
 }
 juce::Thread::sleep(40);juce::Timer::callPendingTimersSynchronously();
 if(!saveSnapshot(*editor,"spectral-eq-module-focus.png"))return 80;
 editor.reset();spectral->releaseResources();
 std::cout<<"PASS Spectral EQ GUI controls, parameter gestures and render\n";
 std::cout<<"Creating Dynamic EQ fixture processor\n";
 auto dynamic=create();dynamic->prepareToPlay(48000,256);
 state.modules[0].typeHi=MLP_DYNAMIC_EQ_TYPE_HI;state.modules[0].typeLo=MLP_DYNAMIC_EQ_TYPE_LO;
 state.modules[0].parameters={{1,800},{2,0},{3,1},{4,-24},{5,-6},{6,10},{7,120},{8,0},{16,0}};
 if(!ml::RackStateCodec::encode(state,bytes))return 94;
 dynamic->setStateInformation(bytes.data(),int(bytes.size()));editor.reset(dynamic->createEditor());
 tiles=find<ml::RackTiles>(*editor);if(!tiles)return 95;
 tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 auto* dynamicPanel=named(*editor,"Dynamic EQ Panel");if(!dynamicPanel||dynamicPanel->getHeight()<500)return 96;
 auto* bandSelector=dynamic_cast<juce::ComboBox*>(named(*dynamicPanel,"Dynamic EQ Band Selector"));if(!bandSelector||bandSelector->getNumItems()!=8||bandSelector->getWidth()<130)return 97;
 auto* bandTwoEnableButton=dynamic_cast<ml::StudioButton*>(named(*dynamicPanel,"Dynamic EQ Band Active"));if(!bandTwoEnableButton)return 98;
 bandSelector->setSelectedId(2,juce::sendNotificationSync);
 if(bandTwoEnableButton->indicatorColour()!=juce::Colours::red)return 99;
 auto* bandTwoEnable=dynamic->getParameters().getUnchecked(15);if(!bandTwoEnable||bandTwoEnable->getValue()>.01f)return 100;
 click(*bandTwoEnableButton);if(bandTwoEnable->getValue()<.99f||bandTwoEnableButton->indicatorColour()!=juce::Colours::limegreen)return 101;
 auto* frequency=dynamic_cast<juce::Slider*>(named(*dynamicPanel,"Dynamic EQ Band 02 Frequency"));
 if(!frequency||frequency->getSliderStyle()!=juce::Slider::LinearHorizontal||!dynamicPanel->getLocalBounds().contains(frequency->getBounds()))return 102;
 auto* frequencyHost=dynamic->getParameters().getUnchecked(8);const auto frequencyBefore=frequencyHost->getValue();
 frequency->setValue(.65,juce::sendNotificationSync);
 if(std::abs(frequencyHost->getValue()-frequencyBefore)<.001f){std::cerr<<"Dynamic EQ frequency control did not update host automation\n";return 103;}
 frequencyHost->setValueNotifyingHost(float(std::log(800./20.)/std::log(1000.)));
 juce::AudioBuffer<float> dynamicAudio(2,256);juce::MidiBuffer dynamicMidi;
 double dynamicInputEnergy=0.,dynamicOutputEnergy=0.;for(int block=0;block<48;++block){for(int i=0;i<dynamicAudio.getNumSamples();++i){const float sample=.25f*std::sin(float(2.*std::numbers::pi*800.*double(block*dynamicAudio.getNumSamples()+i)/48000.));dynamicAudio.setSample(0,i,sample);dynamicAudio.setSample(1,i,sample);}dynamic->processBlock(dynamicAudio,dynamicMidi);if(block>=16)for(int i=0;i<dynamicAudio.getNumSamples();++i){const float reference=.25f*std::sin(float(2.*std::numbers::pi*800.*double(block*dynamicAudio.getNumSamples()+i)/48000.));dynamicInputEnergy+=double(reference)*reference;dynamicOutputEnergy+=double(dynamicAudio.getSample(0,i))*dynamicAudio.getSample(0,i);}juce::Timer::callPendingTimersSynchronously();}
 if(std::sqrt(dynamicOutputEnergy/dynamicInputEnergy)>.9){std::cerr<<"Dynamic EQ host automation did not produce the expected audible center-frequency reduction\n";return 106;}
 juce::Thread::sleep(120);for(int block=0;block<16;++block){for(int i=0;i<dynamicAudio.getNumSamples();++i){const float sample=.25f*std::sin(float(2.*std::numbers::pi*800.*double(block*dynamicAudio.getNumSamples()+i)/48000.));dynamicAudio.setSample(0,i,sample);dynamicAudio.setSample(1,i,sample);}dynamic->processBlock(dynamicAudio,dynamicMidi);juce::Timer::callPendingTimersSynchronously();}juce::Thread::sleep(50);juce::Timer::callPendingTimersSynchronously();
 auto* actionReadout=named(*dynamicPanel,"Dynamic EQ Band 02 Action Readout");if(!actionReadout)return 107;
 if(!saveSnapshot(*editor,"dynamic-eq-module-focus.png"))return 104;
 editor.reset();dynamic->releaseResources();
 std::cout<<"PASS Dynamic EQ eight-band response GUI, selected-band controls, automation, audio reduction and render\n";
 std::cout<<"Creating Stabilizer fixture processor\n";
 auto stabilizer=create();stabilizer->prepareToPlay(48000,256);
 state.modules[0].typeHi=MLP_STABILIZER_TYPE_HI;state.modules[0].typeLo=MLP_STABILIZER_TYPE_LO;
 state.modules[0].parameters={{1,0.},{6,0.},{10,0.}};
 if(!ml::RackStateCodec::encode(state,bytes))return 108;
 stabilizer->setStateInformation(bytes.data(),int(bytes.size()));editor.reset(stabilizer->createEditor());
 tiles=find<ml::RackTiles>(*editor);if(!tiles)return 109;
 tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 auto* stabilizerPanel=named(*editor,"MasterLabPro Module Panel");if(!stabilizerPanel)return 110;
 const auto stabilizerParameters=stabilizer->getParameters();if(stabilizerParameters.size()<MLP_STABILIZER_PARAMETER_COUNT)return 111;
 auto* amount=dynamic_cast<juce::Slider*>(named(*stabilizerPanel,"Amount"));if(!amount||amount->getSliderStyle()!=juce::Slider::LinearHorizontal)return 112;
 const auto amountHost=stabilizerParameters.getUnchecked(0);amountHost->setValueNotifyingHost(.8f);juce::Timer::callPendingTimersSynchronously();
 if(std::abs(amount->getValue()-.8)>.001){std::cerr<<"Stabilizer fader did not follow host automation\n";return 114;}
 amount->setValue(0.,juce::sendNotificationSync);
 if(std::abs(amountHost->getValue())>.001f){std::cerr<<"Stabilizer Amount neutral reset did not update its host parameter\n";return 115;}
 stabilizerParameters.getUnchecked(1)->setValueNotifyingHost(0.f);
 stabilizerParameters.getUnchecked(4)->setValueNotifyingHost(.5f);
 juce::AudioBuffer<float> stabilizerAudio(2,256);juce::MidiBuffer stabilizerMidi;
 double dryRms=0.,wetRms=0.;
 for(int block=0;block<240;++block){
  if(block==120)amount->setValue(1.,juce::sendNotificationSync);
  for(int i=0;i<stabilizerAudio.getNumSamples();++i){
   const double time=double(block*stabilizerAudio.getNumSamples()+i)/48000.;
   float sample=0.f;
   for(double hz:{70.,125.,220.,400.,700.,1250.,2500.,4000.,7000.,12000.})
    sample+=(hz==2500.?.24f:.025f)*float(std::sin(2.*std::numbers::pi*hz*time));
   stabilizerAudio.setSample(0,i,sample);stabilizerAudio.setSample(1,i,sample);
  }
  stabilizer->processBlock(stabilizerAudio,stabilizerMidi);if(block%8==7)juce::Timer::callPendingTimersSynchronously();
  if((block>=96&&block<120)||block>=216){
   auto& energy=block<120?dryRms:wetRms;
   for(int i=0;i<stabilizerAudio.getNumSamples();++i){const double x=stabilizerAudio.getSample(0,i);energy+=x*x;}
  }
 }
 if(!(dryRms>0.&&wetRms<dryRms*.95)){std::cerr<<"Stabilizer Amount fader failed to change measured audio\n";return 123;}
 std::cout<<"Stabilizer Amount 0% -> 100%, measured output RMS change: "<<10.*std::log10(wetRms/dryRms)<<" dB\n";
 for(int i=0;i<5;++i){juce::Thread::sleep(40);juce::Timer::callPendingTimersSynchronously();}
 auto* visualizer=named(*stabilizerPanel,"Stabilizer Visualizer");if(!visualizer||visualizer->getComponentID()!="stabilizer-visualizer-live"){std::cerr<<"Stabilizer visualizer did not receive the module's live input/output analysis\n";return 117;}
 const auto compactHeight=visualizer->getHeight();
 if(visualizer->getRight()>=amount->getX()||tiles->getRight()>=stabilizerPanel->getX())return 124;
 editor->setSize(1586,992);
 if(!saveSnapshot(*editor,"masterlabpro-option-02-stabilizer.png"))return 125;
 editor->setSize(800,500);
 if(!stabilizerPanel->getLocalBounds().contains(amount->getBounds())||amount->getHeight()<8||
    !saveSnapshot(*editor,"masterlabpro-option-02-compact.png"))return 126;
 editor->setSize(1200,750);
 ml::StudioButton* stabilizerFocus=nullptr;
 for(int i=0;i<stabilizerPanel->getNumChildComponents();++i)
  if(auto* control=dynamic_cast<ml::StudioButton*>(stabilizerPanel->getChildComponent(i));
     control&&control->getButtonText()=="MODULE FOCUS")stabilizerFocus=control;
 if(!stabilizerFocus)return 118;
 click(*stabilizerFocus);
 if(visualizer->getHeight()<=compactHeight||tiles->isVisible())return 119;
 if(!saveSnapshot(*editor,"stabilizer-module-focus.png"))return 116;
 click(*stabilizerFocus);
 if(!tiles->isVisible())return 120;
 editor.reset();stabilizer->releaseResources();
 std::cout<<"PASS Stabilizer editor, host automation, neutral reset and render\n";

 auto bass=create();bass->prepareToPlay(48000,256);
 state.modules[0].typeHi=MLP_BASS_ARCHITECT_TYPE_HI;
 state.modules[0].typeLo=MLP_BASS_ARCHITECT_TYPE_LO;
 state.modules[0].parameters={{1,0.},{8,100.}};
 if(!ml::RackStateCodec::encode(state,bytes))return 130;
 bass->setStateInformation(bytes.data(),int(bytes.size()));
 editor.reset(bass->createEditor());tiles=find<ml::RackTiles>(*editor);
 if(!tiles)return 131;
 tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 auto* bassPanel=named(*editor,"Bass Architect Panel");
 if(!bassPanel)return 132;
 auto* sub=dynamic_cast<juce::Slider*>(named(*bassPanel,"Sub Bass"));
 if(!sub||sub->getSliderStyle()!=juce::Slider::LinearHorizontal||std::abs(sub->getValue()-.5)>.001)return 133;
 juce::AudioBuffer<float> bassAudio(2,256);juce::MidiBuffer bassMidi;
 double neutralPower=0.,boostedPower=0.;
 for(int block=0;block<192;++block){
  if(block==96)sub->setValue(5./6.,juce::sendNotificationSync);
  for(int i=0;i<256;++i){
   const float value=.22f*float(std::sin(2.*std::numbers::pi*60.*double(block*256+i)/48000.));
   bassAudio.setSample(0,i,value);bassAudio.setSample(1,i,value);
  }
  bass->processBlock(bassAudio,bassMidi);
  if(block%8==7){juce::Thread::sleep(4);juce::Timer::callPendingTimersSynchronously();}
  if((block>=64&&block<96)||block>=160){
   auto& measuredPower=block<96?neutralPower:boostedPower;
   for(int i=0;i<256;++i){
    const double value=bassAudio.getSample(0,i);
    measuredPower+=value*value;
   }
  }
 }
 if(!(neutralPower>0.&&boostedPower>1.8*neutralPower))return 134;
 for(int i=0;i<5;++i){juce::Thread::sleep(40);juce::Timer::callPendingTimersSynchronously();}
 auto* bassVisual=named(*bassPanel,"Bass Architect Visualizer");
 if(!bassVisual||bassVisual->getComponentID()!="bass-visualizer-live")return 135;
 editor->setSize(1586,992);
 if(!saveSnapshot(*editor,"bass-architect-rack.png"))return 136;
 editor->setSize(800,500);
 if(!bassPanel->getLocalBounds().contains(sub->getBounds())||sub->getHeight()<8||
    !saveSnapshot(*editor,"bass-architect-compact.png"))return 137;
 editor.reset();bass->releaseResources();
 std::cout<<"PASS Bass Architect rack, live analyzer and Sub Bass control: "
          <<10.*std::log10(boostedPower/neutralPower)<<" dB RMS at 60 Hz\n";

 auto transient=create();transient->prepareToPlay(48000,256);
 state.modules[0].typeHi=MLP_TRANSIENT_PROCESSOR_TYPE_HI;
 state.modules[0].typeLo=MLP_TRANSIENT_PROCESSOR_TYPE_LO;
 state.modules[0].parameters={{3,0.},{8,100.}};
 if(!ml::RackStateCodec::encode(state,bytes))return 140;
 transient->setStateInformation(bytes.data(),int(bytes.size()));
 editor.reset(transient->createEditor());tiles=find<ml::RackTiles>(*editor);
 if(!tiles)return 141;
 tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 auto* transientPanel=named(*editor,"Transient Processor Panel");
 if(!transientPanel)return 142;
 auto* attackControl=dynamic_cast<juce::Slider*>(named(*transientPanel,"Mid Attack"));
 if(!attackControl||attackControl->getSliderStyle()!=juce::Slider::LinearHorizontal||
    std::abs(attackControl->getValue()-.5)>.001)return 143;
 juce::AudioBuffer<float> transientAudio(2,256);juce::MidiBuffer transientMidi;
 double dryAttackPower=0.,wetAttackPower=0.;
 for(int block=0;block<192;++block){
  if(block==96)attackControl->setValue(1.,juce::sendNotificationSync);
  for(int i=0;i<256;++i){
   const auto at=(block*256+i)%4096;
   const float gain=at<480?.22f:at<2100?.12f*float(std::exp(-double(at-480)/840.)):0.f;
   const float value=gain*float(std::sin(2.*std::numbers::pi*1000.*at/48000.));
   transientAudio.setSample(0,i,value);transientAudio.setSample(1,i,value);
  }
  transient->processBlock(transientAudio,transientMidi);
  if(block%8==7){juce::Thread::sleep(4);juce::Timer::callPendingTimersSynchronously();}
  if((block>=64&&block<96)||block>=160){
   auto& measuredPower=block<96?dryAttackPower:wetAttackPower;
   for(int i=0;i<256;++i)if((block*256+i)%4096<480){
    const double value=transientAudio.getSample(0,i);measuredPower+=value*value;
   }
  }
 }
 if(!(dryAttackPower>0.&&wetAttackPower>1.3*dryAttackPower))return 144;
 for(int i=0;i<5;++i){juce::Thread::sleep(40);juce::Timer::callPendingTimersSynchronously();}
 auto* transientVisual=named(*transientPanel,"Transient Visualizer");
 if(!transientVisual||transientVisual->getComponentID()!="transient-visualizer-live")return 145;
 editor->setSize(1586,992);
 if(!saveSnapshot(*editor,"transient-processor-rack.png"))return 146;
 editor->setSize(800,500);
 if(!transientPanel->getLocalBounds().contains(attackControl->getBounds())||attackControl->getHeight()<8||
    !saveSnapshot(*editor,"transient-processor-compact.png"))return 147;
 editor.reset();transient->releaseResources();
 std::cout<<"PASS Transient Processor envelope and Mid Attack control: "
          <<10.*std::log10(wetAttackPower/dryAttackPower)<<" dB onset RMS\n";

 auto exciter=create();exciter->prepareToPlay(48000,256);
 state.modules[0].typeHi=MLP_SOUND_EXCITER_TYPE_HI;
 state.modules[0].typeLo=MLP_SOUND_EXCITER_TYPE_LO;
 state.modules[0].parameters.clear();
 if(!ml::RackStateCodec::encode(state,bytes))return 157;
 exciter->setStateInformation(bytes.data(),int(bytes.size()));
 editor.reset(exciter->createEditor());tiles=find<ml::RackTiles>(*editor);
 if(!tiles)return 158;
 tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 auto* exciterPanel=named(*editor,"Sound Exciter Panel");
 if(!exciterPanel)return 159;
 auto* mid=dynamic_cast<juce::Slider*>(named(*exciterPanel,"Mid"));
 auto* exciterDrive=dynamic_cast<juce::Slider*>(named(*exciterPanel,"Drive"));
 auto* exciterBus=dynamic_cast<juce::Slider*>(named(*exciterPanel,"Bus"));
 auto* voice=dynamic_cast<juce::ComboBox*>(named(*exciterPanel,"Character"));
 auto* autoGain=dynamic_cast<juce::Button*>(named(*exciterPanel,"Auto Gain"));
 if(!mid||!exciterDrive||!exciterBus||!voice||!autoGain||exciterBus->getValue()<.50||
    voice->getNumItems()!=5||!autoGain->getToggleState())return 160;
 const auto powerPoint=juce::Point<float>(float(tile->getWidth()-10),float(tile->getHeight())*.5f);
 tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier,powerPoint));
 juce::Thread::sleep(60);juce::Timer::callPendingTimersSynchronously();
 auto* effectiveBypass=dynamic_cast<juce::Button*>(named(*exciterPanel,"ON"));
 if(!effectiveBypass||effectiveBypass->getButtonText()!="OFF"){
  std::cerr<<"Sound Exciter still indicates ON after rack slot bypass\n";return 180;
 }
 click(*effectiveBypass);
 if(effectiveBypass->getButtonText()!="ON")return 181;
 auto* rackPower=dynamic_cast<juce::Button*>(named(*editor,"RACK ON"));
 if(!rackPower)return 182;
 click(*rackPower);
 if(effectiveBypass->getButtonText()!="RACK OFF"||effectiveBypass->isEnabled())return 183;
 click(*rackPower);
 if(effectiveBypass->getButtonText()!="ON"||!effectiveBypass->isEnabled())return 184;
 voice->setSelectedId(3,juce::sendNotificationSync);
 if(std::abs(exciter->getParameters().getUnchecked(9)->getValue()-.5f)>.001f)return 161;
 voice->setSelectedId(1,juce::sendNotificationSync);
 juce::AudioBuffer<float> exciterAudio(2,256);juce::MidiBuffer exciterMidi;
 std::array<double,2> cosine{},sine{};
 for(int block=0;block<192;++block){
  if(block==84)exciterDrive->setValue(1.,juce::sendNotificationSync);
  for(int i=0;i<256;++i){
   const auto at=block*256+i;
   const float value=.25f*float(std::sin(2.*std::numbers::pi*1000.*at/48000.));
   exciterAudio.setSample(0,i,value);exciterAudio.setSample(1,i,value);
  }
  exciter->processBlock(exciterAudio,exciterMidi);
  if(block%8==7){juce::Thread::sleep(5);juce::Timer::callPendingTimersSynchronously();}
  if((block>=60&&block<84)||block>=168){
   const std::size_t stage=block<84?0u:1u;
   for(int i=0;i<256;++i){
    const double phase=2.*std::numbers::pi*2000.*(block*256+i)/48000.;
    const auto value=double(exciterAudio.getSample(0,i));
    cosine[stage]+=value*std::cos(phase);sine[stage]+=value*std::sin(phase);
   }
  }
 }
 const auto h2Before=std::hypot(cosine[0],sine[0])*2./(24*256);
 const auto h2After=std::hypot(cosine[1],sine[1])*2./(24*256);
 if(!(h2Before>.001&&h2After>1.10*h2Before&&exciter->getLatencySamples()==32)){
  std::cerr<<"Sound Exciter rack H2 "<<h2Before<<" -> "<<h2After<<", latency "<<exciter->getLatencySamples()<<'\n';return 162;
 }
 for(int i=0;i<5;++i){juce::Thread::sleep(40);juce::Timer::callPendingTimersSynchronously();}
 auto* exciterVisual=named(*exciterPanel,"Sound Exciter Visualizer");
 if(!exciterVisual||exciterVisual->getComponentID()!="exciter-visualizer-live")return 163;
 editor->setSize(1586,992);
 if(!saveSnapshot(*editor,"sound-exciter-rack.png"))return 164;
 editor->setSize(800,500);
 if(!exciterPanel->getLocalBounds().contains(mid->getBounds())||mid->getHeight()<8||
    !saveSnapshot(*editor,"sound-exciter-compact.png"))return 165;
 editor.reset();exciter->releaseResources();
 std::cout<<"PASS Sound Exciter factory state, Drive, Character attachment and PDC, H2 amplitude "
          <<h2Before<<" -> "<<h2After<<'\n';

 auto maximizer=create();maximizer->prepareToPlay(48000,256);
 state.modules[0].typeHi=MLP_FINAL_MAXIMIZER_TYPE_HI;
 state.modules[0].typeLo=MLP_FINAL_MAXIMIZER_TYPE_LO;
 state.modules[0].parameters={{2,-1.},{3,0.},{4,0.}};
 if(!ml::RackStateCodec::encode(state,bytes))return 166;
 maximizer->setStateInformation(bytes.data(),int(bytes.size()));
 editor.reset(maximizer->createEditor());tiles=find<ml::RackTiles>(*editor);
 if(!tiles)return 167;
 tile=tiles->getChildComponent(0);tile->mouseDown(mouse(*tile,juce::ModifierKeys::leftButtonModifier));
 auto* maximizerPanel=named(*editor,"Final Maximizer Panel");
 if(!maximizerPanel)return 168;
 auto* drive=dynamic_cast<juce::Slider*>(named(*maximizerPanel,"Input Gain"));
 auto* ceiling=dynamic_cast<juce::Slider*>(named(*maximizerPanel,"Ceiling"));
 auto* upwardControl=dynamic_cast<juce::Slider*>(named(*maximizerPanel,"Upward Compress"));
 auto* emphasisControl=dynamic_cast<juce::Slider*>(named(*maximizerPanel,"Transient Emphasis"));
 if(!drive||!ceiling||!upwardControl||!emphasisControl||drive->getValue()!=0.||
    drive->getSliderStyle()!=juce::Slider::LinearHorizontal)return 169;
 juce::AudioBuffer<float> maxAudio(2,256);juce::MidiBuffer maxMidi;
 double dryMaxPower=0.,drivenMaxPower=0.;
 float limitedPeak=0.f;
 for(int block=0;block<1200;++block){
  if(block==64)drive->setValue(.75,juce::sendNotificationSync);
  for(int i=0;i<256;++i){
   const auto at=block*256+i;
   const float gain=block<160?.08f:(block%12<8?.43f:.08f);
   const float value=gain*float(std::sin(2.*std::numbers::pi*1000.*at/48000.));
   maxAudio.setSample(0,i,value);maxAudio.setSample(1,i,value);
  }
  maximizer->processBlock(maxAudio,maxMidi);
  if(block%6==5){juce::Thread::sleep(8);juce::Timer::callPendingTimersSynchronously();}
  for(int i=0;i<256;++i){
   const auto sample=maxAudio.getSample(0,i);
   if(block>=32&&block<64)dryMaxPower+=double(sample)*sample;
   if(block>=128&&block<160)drivenMaxPower+=double(sample)*sample;
   if(block>=192)limitedPeak=std::max(limitedPeak,std::abs(sample));
  }
 }
 if(!(dryMaxPower>0.&&drivenMaxPower>45.*dryMaxPower&&limitedPeak>.71f&&limitedPeak<=.8913f&&maximizer->getLatencySamples()==570)){
  std::cerr<<"Final Maximizer power "<<dryMaxPower<<" -> "<<drivenMaxPower<<", peak "<<limitedPeak<<", PDC "<<maximizer->getLatencySamples()<<'\n';
  return 170;
 }
 auto* maxVisual=named(*maximizerPanel,"Final Maximizer Visualizer");
 if(!maxVisual||maxVisual->getComponentID()!="maximizer-visualizer-live")return 171;
 drive->setValue(0.,juce::sendNotificationSync);
 upwardControl->setValue(.75,juce::sendNotificationSync);
 emphasisControl->setValue(.65,juce::sendNotificationSync);
 if(std::abs(maximizer->getParameters().getUnchecked(10)->getValue()-.75f)>.001f||
    std::abs(maximizer->getParameters().getUnchecked(11)->getValue()-.65f)>.001f)return 177;
 double liftedPower=0.;
 for(int block=0;block<130;++block){
  for(int i=0;i<256;++i){
   const float value=.08f*float(std::sin(2.*std::numbers::pi*1000.*(block*256+i)/48000.));
   maxAudio.setSample(0,i,value);maxAudio.setSample(1,i,value);
  }
  maximizer->processBlock(maxAudio,maxMidi);
  if(block>=98)for(int i=0;i<256;++i){
   const auto value=double(maxAudio.getSample(0,i));liftedPower+=value*value;
  }
 }
 if(liftedPower<2.*dryMaxPower){
  std::cerr<<"Maximizer Upward Compress slider did not lift quiet audio: "<<liftedPower<<'\n';return 178;
 }
 editor->setSize(1586,992);
 if(!saveSnapshot(*editor,"final-maximizer-rack.png"))return 172;
 editor->setSize(800,500);
 for(auto* slider:{ceiling,upwardControl,emphasisControl})
  if(!maximizerPanel->getLocalBounds().contains(slider->getBounds())||slider->getHeight()<8)return 173;
 if(!saveSnapshot(*editor,"final-maximizer-compact.png"))return 179;
 auto* advanced=named(*maximizerPanel,"Maximizer Advanced");
 auto* lookahead=dynamic_cast<juce::Slider*>(named(*maximizerPanel,"Lookahead"));
 auto* tpMode=dynamic_cast<juce::ComboBox*>(named(*maximizerPanel,"TP Detection"));
 auto* maximizerCharacter=dynamic_cast<juce::ComboBox*>(named(*maximizerPanel,"Character"));
 auto* target=dynamic_cast<juce::Slider*>(named(*maximizerPanel,"Target LUFS"));
 auto* assist=dynamic_cast<juce::Button*>(named(*maximizerPanel,"Loudness Assist"));
 if(!advanced||!lookahead||!tpMode||!maximizerCharacter||!target||!assist||lookahead->isVisible())return 185;
 click(*advanced);
 if(drive->isVisible()||!lookahead->isVisible()||!tpMode->isVisible()||!maximizerCharacter->isVisible()||!assist->isVisible())return 186;
 lookahead->setValue(1.,juce::sendNotificationSync);
 tpMode->setSelectedId(4,juce::sendNotificationSync);
 maximizerCharacter->setSelectedId(2,juce::sendNotificationSync);
 target->setValue(.5,juce::sendNotificationSync);
 click(*assist);
 const auto& maxParams=maximizer->getParameters();
 if(maxParams[12]->getValue()<.99f||maxParams[13]->getValue()<.99f||
    std::abs(maxParams[14]->getValue()-.5f)>.001f||std::abs(maxParams[16]->getValue()-.5f)>.001f||
    maxParams[17]->getValue()<.99f||maximizer->getLatencySamples()!=570)return 187;
 if(!saveSnapshot(*editor,"final-maximizer-advanced-compact.png"))return 188;
 editor->setSize(1586,992);
 if(!saveSnapshot(*editor,"final-maximizer-advanced.png"))return 189;
 click(*advanced);
 auto* maxFocus=named(*maximizerPanel,"MODULE FOCUS");
 if(!maxFocus)return 174;
 click(*maxFocus);
 if(tiles->isVisible()||!saveSnapshot(*editor,"final-maximizer-focus.png"))return 175;
 click(*maxFocus);
 if(!tiles->isVisible())return 176;
 editor.reset();maximizer->releaseResources();
 std::cout<<"PASS Final Maximizer rack and PDC, input gain "
          <<10.*std::log10(drivenMaxPower/dryMaxPower)<<" dB RMS, peak "
          <<20.*std::log10(limitedPeak)<<" dBFS\n";
}
