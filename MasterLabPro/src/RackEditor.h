#pragma once
#include "RackLayout.h"
#include "RackTiles.h"
#include "FrequencyBandSelector.h"
#include "MeasurementViews.h"
#include <functional>
namespace ml {
// Message-thread integration surface. Controller and model must outlive editor.
// No DSP mutation, fabricated telemetry, or module instances created here.
class RackEditor final : public juce::Component {
public:
 enum class ModuleLayout { standard, analyzerOverSpectrum, analyzerAndBay };
 struct Callbacks {
  std::function<void(int,int)> move;
  std::function<void(RackOrder::Id,int)> select;
  std::function<juce::String(RackOrder::Id)> label;
  std::function<void(RackOrder::Id,int)> band;
 };
 RackEditor(const RackOrder& order,FrequencyBandSelector::Skins skins,Callbacks cb,
            juce::Image panel = {}): callbacks(std::move(cb)),tiles(order),bands(std::move(skins)),panelSkin(std::move(panel)) {
  addAndMakeVisible(spectrum);addAndMakeVisible(heatmap);
  addAndMakeVisible(input);addAndMakeVisible(output);
  addAndMakeVisible(tiles);addChildComponent(bands);
  bands.setEnabled(false);
  tiles.label=callbacks.label;
  tiles.onMove=[this](int a,int b){if(callbacks.move)callbacks.move(a,b);};
  tiles.onSelect=[this](RackOrder::Id id,int pos){
   selected=id;bands.setEnabled(id!=0);
   if(callbacks.select)callbacks.select(id,pos);
   repaint();
  };
  bands.onSelection=[this](int n){if(selected&&callbacks.band)callbacks.band(selected,n);};
  setSize(1600,1000);
 }
 void setSelection(RackOrder::Id id){selected=id;tiles.setSelection(id);bands.setEnabled(id!=0);repaint();}
 void setModuleFocus(bool enabled){
  moduleFocus=enabled&&bool(module);
  for(auto* c:std::array<juce::Component*,6>{&spectrum,&heatmap,&input,&output,&tiles,&bands})c->setVisible(!moduleFocus);
  bands.setVisible(!moduleFocus&&!moduleOwnsBandArea);
  if(module)module->setVisible(true);
  resized();repaint();
 }
 bool isModuleFocus()const noexcept{return moduleFocus;}
 void setRackSkin(juce::Image skin){tiles.setSkin(std::move(skin));}
 void setOption02Artwork(std::array<juce::Image,8> frames,juce::Image slot){
  option02Frames=std::move(frames);tiles.setRailPlate(std::move(slot));repaint();
 }
 void useSignalRail(){
  signalRail=true;tiles.setVertical(true);
  input.setAccent(juce::Colour(0xff36dadd));output.setAccent(juce::Colour(0xff36dadd));
  input.useSharedScale();output.useSharedScale();
  resized();repaint();
 }
 void bindSlotPower(std::function<bool(RackOrder::Id)> state,std::function<void(RackOrder::Id)> toggle){
  tiles.bypassed=std::move(state);tiles.onToggle=std::move(toggle);
 }
 void refreshRack(){tiles.repaintTiles();}
 void setBandSelectionEnabled(bool enabled){bands.setEnabled(enabled && selected!=0);}
 void setBandFromController(int n){bands.setSelected(n);}
 void setGlobalLevels(StereoLevels in,StereoLevels out){input.setLevels(in);output.setLevels(out);}
 void setSpectrum(std::array<std::vector<SpectrumBin>,3> measured,float maxHz){spectrum.setTraces(std::move(measured),maxHz);}
 void setHeatmaps(juce::Image before,juce::Image after,juce::Image delta){heatmap.setImages(std::move(before),std::move(after),std::move(delta));}
 void setAnalysisMode(juce::String mode){analysisMode=std::move(mode);repaint();}
 void setFooter(juce::String text){footer=std::move(text);repaint();}
 // Editor ownership is transferred; host binds real parameters before calling.
 void setModuleEditor(std::unique_ptr<juce::Component> next,bool ownsBandArea=false,ModuleLayout layout=ModuleLayout::standard){
  setModuleFocus(false);
  if(module)removeChildComponent(module.get());
  module=std::move(next);
  moduleOwnsBandArea=module&&ownsBandArea;
  moduleLayout=module?layout:ModuleLayout::standard;
  bands.setVisible(false);
  if(module)addAndMakeVisible(*module);
  resized();
 }
 void resized()override{
  if(moduleFocus){if(module)module->setBounds(getLocalBounds().reduced(10));return;}
  auto interior=[this](int i){
   auto a=box(i).reduced(signalRail?((i==3||i==4)?5:10):22,signalRail?5:10);
   a.removeFromTop(signalRail?25:27);
   return a.reduced(2,1);
  };
  spectrum.setVisible(!signalRail||moduleLayout==ModuleLayout::standard);
  spectrum.setBounds(interior(1));heatmap.setBounds(interior(2));
  if(signalRail){input.setBounds(scaled(signalRailMeterWells[0]));output.setBounds(scaled(signalRailMeterWells[1]));}
  else{input.setBounds(interior(3));output.setBounds(interior(4));}
  auto slots=box(5).reduced(signalRail?10:22,8);slots.removeFromTop(27);
  if(signalRail)slots.removeFromBottom(slots.getHeight()*6/100);
  tiles.setBounds(slots);bands.setBounds({});
  if(module){
   if(signalRail&&moduleLayout==ModuleLayout::analyzerAndBay)module->setBounds(box(1).getUnion(box(6)));
   else if(signalRail)module->setBounds(box(1).getUnion(box(6)).withBottom(box(1).getBottom()).reduced(8,3));
   else module->setBounds(interior(6));
  }
 }
 void paint(juce::Graphics& g)override{
  g.fillAll(juce::Colour(signalRail?0xff101115:0xff171b21));
  if(moduleFocus){auto r=getLocalBounds().reduced(4).toFloat();g.setColour(juce::Colour(0xff6a7b85));g.drawRoundedRectangle(r,8,2);return;}
  for(int i=0;i<8;++i){
   if(signalRail&&i==4)continue;
   if(signalRail&&i==7&&option02Frames[7].isValid()){
    g.drawImage(option02Frames[7],getLocalBounds().withTrimmedTop(box(7).getY()).toFloat());
    continue;
   }
   if(signalRail&&i==7&&footer.isEmpty())continue;
   auto r=signalRail&&i==3?box(3).getUnion(box(4)):box(i);
   if(signalRail&&i<int(option02Frames.size())&&option02Frames[std::size_t(i)].isValid()){
    g.setColour(juce::Colour(i==0?0xff202326:0xff0d1217));
    g.fillRoundedRectangle(r.toFloat(),9.f);
    if(i==0&&option02Frames[7].isValid()){
     juce::Graphics::ScopedSaveState save(g);
     g.setOpacity(.60f);
     g.drawImage(option02Frames[7],r.reduced(10,6).toFloat());
    }
    g.drawImage(option02Frames[std::size_t(i)],r.toFloat());
    continue;
   }
   if(panelSkin.isValid()&&panelSkin.getWidth()==406&&panelSkin.getHeight()==178){
    for(const auto& slice:nineSlice({0,0,406,178},{r.getX(),r.getY(),r.getWidth(),r.getHeight()},36,30,36,30))
     if(slice.source.w>0&&slice.source.h>0&&slice.target.w>0&&slice.target.h>0)
      g.drawImage(panelSkin,slice.target.x,slice.target.y,slice.target.w,slice.target.h,
                  slice.source.x,slice.source.y,slice.source.w,slice.source.h);
   }else{g.setColour(juce::Colour(0xff272d34));g.fillRoundedRectangle(r.toFloat(),5);g.setColour(juce::Colour(0xff65717c));g.drawRoundedRectangle(r.toFloat(),5,1);}}
  const char* names[]{"JERZY MASTERLAB PRO","SPECTRAL MONITOR","SPECTRAL HEAT MAP","INPUT","OUTPUT","SIGNAL ROUTING","MODULE EDITOR"};
  g.setColour(juce::Colours::whitesmoke);g.setFont(14.f);
  for(int i=0;i<7;++i){
   if(signalRail&&module&&(i==1||i==6))continue;
   auto header=box(i).reduced(24,9).removeFromTop(23);
   if(signalRail&&(i==3||i==4||i==5))header=box(i).reduced(10,9).removeFromTop(23);
   if(i==0)header=header.withWidth(header.getWidth()*40/100);
   if(header.isEmpty())continue;
   if(!signalRail){
    g.setColour(juce::Colour(0xff11181e));g.fillRoundedRectangle(header.toFloat(),2);
    g.setColour(juce::Colour(0xff47515a));g.drawRoundedRectangle(header.toFloat(),2,1);
   }
   g.setColour(juce::Colour(0xffc4cbd0));g.setFont(juce::FontOptions(12.f,juce::Font::bold));
   if(i==0&&signalRail){
    auto brand=box(i).reduced(42,6).removeFromLeft(box(i).getWidth()*28/100);
    g.setColour(juce::Colour(0xff050608));g.setFont(juce::FontOptions(23.f,juce::Font::bold));
    g.drawFittedText(names[i],brand.translated(0,2),juce::Justification::centredLeft,1,.62f);
    g.setColour(juce::Colour(0xffe6ecef));g.setFont(juce::FontOptions(23.f,juce::Font::bold));
    g.drawFittedText(names[i],brand,juce::Justification::centredLeft,1,.62f);
   }else if(i==0){auto brand=header.reduced(8,1);auto pro=brand.removeFromRight(45);g.setFont(juce::FontOptions(17.f,juce::Font::bold|juce::Font::italic));g.drawFittedText("JERZY MASTERLAB",brand,juce::Justification::centredLeft,1,.65f);g.setColour(juce::Colour(0xffff5344));g.drawFittedText("PRO",pro,juce::Justification::centred,1,.75f);}
   else{
    const auto* label=signalRail&&i==5?"SIGNAL CHAIN":signalRail&&header.getWidth()<55&&i==3?"IN":signalRail&&header.getWidth()<55&&i==4?"OUT":names[i];
    g.drawFittedText(label,header.reduced(5,2),juce::Justification::centredLeft,1,.68f);
   }
  }
  if(signalRail){
   const auto bounds=scaled(signalRailMeterScale);
   const auto bar=StereoLevelMeter::sharedBarArea(bounds.toFloat());
   g.setColour(juce::Colour(0xffc4ced4));
   g.setFont(juce::FontOptions(getWidth()<1000?8.f:10.f));
   g.drawFittedText("dB",bounds.withHeight(17),juce::Justification::centred,1);
   for(const int db:StereoLevelMeter::scaleTicks){
    const int y=juce::roundToInt(bar.getY()-float(db)*bar.getHeight()/60.f);
    g.drawFittedText(juce::String(db),bounds.withY(y-5).withHeight(10),juce::Justification::centred,1);
   }
  }
  g.setColour(juce::Colour(0xffaeb9c1));g.setFont(juce::FontOptions(10.f));
  g.drawFittedText(footer,box(7).reduced(40,5),juce::Justification::centredLeft,1,.72f);
  if(analysisMode.isNotEmpty())g.drawText(analysisMode,box(0).reduced(36,10),juce::Justification::centredRight,true);
  if(!module){auto r=box(6);r.removeFromTop(76*getHeight()/1000);g.drawText(selected?"MODULE EDITOR NOT CONNECTED":"SELECT A MODULE",r,juce::Justification::centred);}
 }
private:
 juce::Rectangle<int> scaled(Rect nominal)const{
  const auto r=scale(nominal,getWidth(),getHeight());return {r.x,r.y,r.w,r.h};
 }
 juce::Rectangle<int> box(int i)const{
  if(signalRail)return scaled(signalRailLayout[static_cast<std::size_t>(i)]);
  auto raw=rackLayout[static_cast<std::size_t>(i)];
  if(i==1)raw={12,72,619,270};
  if(i==2)raw={641,72,619,270};
  if(i==3||i==4)raw.h=270;
  if(i==5)raw={12,352,1576,146};
  if(i==6)raw={12,508,1576,442};
  const auto r=scale(raw,getWidth(),getHeight());return {r.x,r.y,r.w,r.h};
 }
 Callbacks callbacks;RackTiles tiles;FrequencyBandSelector bands;SpectrumView spectrum;HeatMapView heatmap;StereoLevelMeter input,output;
 juce::Image panelSkin;juce::String analysisMode,footer{"DEVELOPMENT / GAIN TEST RACK"};RackOrder::Id selected=0;std::unique_ptr<juce::Component> module;
 std::array<juce::Image,8> option02Frames;
 bool moduleOwnsBandArea=false,moduleFocus=false,signalRail=false;
 ModuleLayout moduleLayout=ModuleLayout::standard;
};
}
