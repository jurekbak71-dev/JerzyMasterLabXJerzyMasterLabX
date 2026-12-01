#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace ml::fir4 {
inline constexpr uint32_t oversampling=4, firLength=129, latencySamples=(firLength-1)/oversampling;
inline constexpr size_t phaseLength=(firLength+oversampling-1)/oversampling;

template <size_t length> struct History {
 std::array<float,length*2> samples{};
 size_t index=0;
 void push(float sample) noexcept {
  index=index==0?length-1:index-1;
  samples[index]=samples[index+length]=sample;
 }
 const float* ordered() const noexcept {return samples.data()+index;}
};

inline const auto& kernel() {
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

inline const auto& phases() {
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

} // namespace ml::fir4
