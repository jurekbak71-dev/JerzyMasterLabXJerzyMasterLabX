#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

namespace ml {
// Turn each sampled visualization trace into a Catmull-Rom interpolated curve.
// This is intentionally a paint-only operation: the measured audio and DSP data
// remain untouched. Existing subpaths are kept separate.
inline juce::Path makeContinuousTrace(const juce::Path& source){
 juce::Path result;
 juce::PathFlatteningIterator iterator(source,juce::AffineTransform(),0.25f);
 std::vector<juce::Point<float>> points;
 auto appendSmoothSubpath=[&]{
  if(points.empty())return;
  result.startNewSubPath(points.front());
  if(points.size()>1){
   for(size_t i=0;i+1<points.size();++i){
    const auto& p1=points[i];
    const auto& p2=points[i+1];
    const auto& p0=i>0?points[i-1]:p1;
    const auto& p3=i+2<points.size()?points[i+2]:p2;
    const auto c1=p1+(p2-p0)*(1.f/6.f);
    const auto c2=p2-(p3-p1)*(1.f/6.f);
    result.cubicTo(c1,c2,p2);
   }
  }
  points.clear();
 };
 while(iterator.next()){
  if(iterator.subPathIndex==0){
   appendSmoothSubpath();
   points.push_back({iterator.x1,iterator.y1});
  }
  points.push_back({iterator.x2,iterator.y2});
  if(iterator.closesSubPath)appendSmoothSubpath();
 }
 appendSmoothSubpath();
 return result;
}

// All module plots use the same smooth interpolation, rounded joins and caps.
inline void strokeContinuousTrace(juce::Graphics& graphics,const juce::Path& path,float thickness){
 const auto smooth=makeContinuousTrace(path);
 graphics.strokePath(smooth,juce::PathStrokeType(thickness,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
}
}
