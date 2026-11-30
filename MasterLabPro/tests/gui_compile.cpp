#include "FrequencyBandSelector.h"
#include "RackTiles.h"
#include "RotaryParameterControl.h"
#include "MeasurementViews.h"
#include "RackEditor.h"
#include "AssetLoader.h"
#include "SpectralAnalysis.h"
#include <cmath>
// Compile-only gate; not an interactive GUI test.
static_assert(sizeof(ml::FrequencyBandSelector)>0);
static_assert(sizeof(ml::RackTiles)>0);
static_assert(sizeof(ml::RotaryParameterControl)>0);
static_assert(sizeof(ml::StereoLevelMeter)>0);
static_assert(sizeof(ml::SpectrumView)>0);
static_assert(sizeof(ml::HeatMapView)>0);
static_assert(sizeof(ml::RackEditor)>0);
int main(){
 ml::Spectrum isolated{};isolated.fill(-120.f);isolated[99]=isolated[101]=-18.f;isolated[100]=0.f;
 const float binBefore=ml::spectrumDbForDisplay(isolated,99.99),binAfter=ml::spectrumDbForDisplay(isolated,100.01);
 if(!std::isfinite(binBefore)||!std::isfinite(binAfter)||std::abs(binAfter-binBefore)>.2f)return 2;
 juce::Path sampled;
 sampled.startNewSubPath(0.f,0.f);
 sampled.lineTo(10.f,8.f);
 sampled.lineTo(20.f,0.f);
 sampled.startNewSubPath(30.f,0.f);
 sampled.lineTo(40.f,-8.f);
 const auto smooth=ml::makeContinuousTrace(sampled);
 int starts=0,curves=0;
 bool finite=true;
 juce::Path::Iterator it(smooth);
 while(it.next()){
  if(it.elementType==juce::Path::Iterator::startNewSubPath)++starts;
  if(it.elementType==juce::Path::Iterator::cubicTo)++curves;
  const float values[]{it.x1,it.y1,it.x2,it.y2,it.x3,it.y3};
  for(const float value:values)finite=finite&&std::isfinite(value);
 }
 return starts==2&&curves==3&&finite?0:1;
}
