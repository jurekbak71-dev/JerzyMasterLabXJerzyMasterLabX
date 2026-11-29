#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace ml {
// Shared rounded joins/caps keep spectra, response plots, and time traces visually continuous.
inline void strokeContinuousTrace(juce::Graphics& graphics,const juce::Path& path,float thickness){
 graphics.strokePath(path,juce::PathStrokeType(thickness,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
}
}
