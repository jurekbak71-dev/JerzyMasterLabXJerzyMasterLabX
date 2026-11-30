#pragma once
#include <array>
#include <complex>
#include <cmath>
#include <numbers>
#include <algorithm>
#include <cstddef>
namespace ml {
inline constexpr std::size_t fftSize=4096, fftBins=fftSize/2+1, fftHop=1024;
using Samples=std::array<float,fftSize>;
using Spectrum=std::array<float,fftBins>;
// GUI-only spectrum sampling: interpolate FFT bins in linear power and apply
// a short binomial kernel so a moving narrow peak does not render as steps.
inline float spectrumDbForDisplay(const Spectrum& spectrum,double bin) noexcept {
 if(!std::isfinite(bin))return -120.f;
 bin=std::clamp(bin,1.,double(fftBins-1));
 constexpr double weights[]{1./16.,4./16.,6./16.,4./16.,1./16.};
 const auto powerAt=[&](int index){const auto k=std::clamp(index,1,int(fftBins-1));return std::pow(10.,std::clamp(double(spectrum[size_t(k)]),-160.,24.)*.1);};
 const auto smoothAt=[&](int centre){double power=0.;for(int tap=-2;tap<=2;++tap)power+=weights[tap+2]*powerAt(centre+tap);return power;};
 const int first=int(std::floor(bin));const double fraction=bin-first;
 const double power=std::lerp(smoothAt(first),smoothAt(std::min(first+1,int(fftBins-1))),fraction);
 return float(10.*std::log10(std::max(power,1.e-16)));
}
// Display-only 1/6-octave triangular smoothing, in linear power.
inline float stabilizerDisplayDb(const Spectrum& spectrum,double bin) noexcept {
 if(!std::isfinite(bin))return -120.f;
 bin=std::clamp(bin,1.,double(fftBins-1));
 const double radius=bin*0.05776;
 if(radius<2.)return spectrumDbForDisplay(spectrum,bin);
 const int first=std::max(1,int(std::ceil(bin-radius)));
 const int last=std::min(int(fftBins-1),int(std::floor(bin+radius)));
 double power=0.,weightSum=0.;
 for(int k=first;k<=last;++k){
  const double weight=1.-std::abs(bin-k)/radius;
  power+=weight*std::pow(10.,std::clamp(double(spectrum[size_t(k)]),-160.,24.)*.1);
  weightSum+=weight;
 }
 const float smoothed=float(10.*std::log10(power/weightSum));
 if(radius>=4.)return smoothed;
 return std::lerp(spectrumDbForDisplay(spectrum,bin),smoothed,float((radius-2.)*.5));
}
struct AnalysisFrame {
 std::array<std::array<Samples,2>,3> samples{};
 double sampleRate=44100;
 unsigned long long sourceId=0, endSample=0, epoch=0;
};
// Consumer-side only: FFT never executes on audio callback.
class SpectralAnalysis {
 std::array<std::complex<double>,fftSize> work{};
 std::array<double,fftSize> window{};
 std::array<std::size_t,fftSize> reversed{};
 std::array<std::complex<double>,fftSize/2> roots{};
 double windowSum=0;
public:
 SpectralAnalysis(){
  for(std::size_t i=0;i<fftSize;++i){
   window[i]=.5-.5*std::cos(2*std::numbers::pi*double(i)/double(fftSize));windowSum+=window[i];
   std::size_t x=i,r=0;for(std::size_t n=fftSize;n>1;n>>=1){r=(r<<1)|(x&1);x>>=1;}reversed[i]=r;
  }
  for(std::size_t k=0;k<roots.size();++k)roots[k]=std::polar(1.,-2*std::numbers::pi*double(k)/double(fftSize));
 }
 Spectrum power(const Samples& input) noexcept {
  for(std::size_t i=0;i<fftSize;++i)work[reversed[i]]={std::isfinite(input[i])?input[i]*window[i]:0.,0.};
  for(std::size_t len=2;len<=fftSize;len*=2){
   const auto stride=fftSize/len;
   for(std::size_t i=0;i<fftSize;i+=len)for(std::size_t j=0;j<len/2;++j){auto u=work[i+j],v=work[i+j+len/2]*roots[j*stride];work[i+j]=u+v;work[i+j+len/2]=u-v;}
  }
  Spectrum out{};for(std::size_t k=0;k<fftBins;++k){double scale=(k==0||k==fftSize/2?1.:2.)/windowSum;out[k]=float(std::norm(work[k])*scale*scale);}return out;
 }
 Spectrum stereoDb(const std::array<Samples,2>& input) noexcept {
  auto l=power(input[0]),r=power(input[1]);
  for(std::size_t k=0;k<fftBins;++k)l[k]=float(10*std::log10(std::max(1e-12,(double(l[k])+r[k])*.5)));
  return l;
 }
};
}
