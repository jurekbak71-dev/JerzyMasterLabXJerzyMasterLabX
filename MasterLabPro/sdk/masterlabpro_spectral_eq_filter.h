#ifndef MASTERLABPRO_SPECTRAL_EQ_FILTER_H
#define MASTERLABPRO_SPECTRAL_EQ_FILTER_H

#include "masterlabpro_spectral_eq.h"
#include <algorithm>
#include <cmath>

namespace mlp::spectral_eq {

struct Coefficients {
 double b0=1.,b1=0.,b2=0.,a1=0.,a2=0.;
};

inline Coefficients design(double rate,double frequency,double gainDb,double q,
                           int type,bool analogCharacter) noexcept {
 constexpr double pi=3.1415926535897932384626433832795;
 rate=std::isfinite(rate)?std::clamp(rate,8000.,768000.):48000.;
 frequency=std::isfinite(frequency)?std::clamp(frequency,20.,std::min(20000.,rate*.45)):1000.;
 gainDb=std::isfinite(gainDb)?std::clamp(gainDb,-18.,18.):0.;
 q=std::isfinite(q)?std::clamp(q,.1,12.):.7071067811865476;
 type=std::clamp(type,int(MLP_SPECTRAL_EQ_BELL),int(MLP_SPECTRAL_EQ_NOTCH));
 if(analogCharacter &&
    (type==MLP_SPECTRAL_EQ_BELL || type==MLP_SPECTRAL_EQ_LOW_SHELF || type==MLP_SPECTRAL_EQ_HIGH_SHELF))
  q*=std::pow(10.,std::abs(gainDb)/40.);

 const double w=2.*pi*frequency/rate,c=std::cos(w),alpha=std::sin(w)/(2.*q),A=std::pow(10.,gainDb/40.);
 Coefficients out;double a0=1.+alpha;
 out.a1=-2.*c;out.a2=1.-alpha;
 switch(type){
  case MLP_SPECTRAL_EQ_LOW_PASS:out.b0=(1.-c)*.5;out.b1=1.-c;out.b2=out.b0;break;
  case MLP_SPECTRAL_EQ_HIGH_PASS:out.b0=(1.+c)*.5;out.b1=-(1.+c);out.b2=out.b0;break;
  case MLP_SPECTRAL_EQ_NOTCH:out.b0=1.;out.b1=-2.*c;out.b2=1.;break;
  case MLP_SPECTRAL_EQ_LOW_SHELF:{const double t=2.*std::sqrt(A)*alpha;a0=(A+1.)+(A-1.)*c+t;out.b0=A*((A+1.)-(A-1.)*c+t);out.b1=2.*A*((A-1.)-(A+1.)*c);out.b2=A*((A+1.)-(A-1.)*c-t);out.a1=-2.*((A-1.)+(A+1.)*c);out.a2=(A+1.)+(A-1.)*c-t;break;}
  case MLP_SPECTRAL_EQ_HIGH_SHELF:{const double t=2.*std::sqrt(A)*alpha;a0=(A+1.)-(A-1.)*c+t;out.b0=A*((A+1.)+(A-1.)*c+t);out.b1=-2.*A*((A-1.)+(A+1.)*c);out.b2=A*((A+1.)+(A-1.)*c-t);out.a1=2.*((A-1.)-(A+1.)*c);out.a2=(A+1.)-(A-1.)*c-t;break;}
  default:{const double scale=1.+alpha/A;out.b0=(1.+alpha*A)/scale;out.b1=-2.*c/scale;out.b2=(1.-alpha*A)/scale;out.a1=out.b1;out.a2=(1.-alpha/A)/scale;return out;}
 }
 out.b0/=a0;out.b1/=a0;out.b2/=a0;out.a1/=a0;out.a2/=a0;
 return out;
}

inline double magnitude(const Coefficients& c,double rate,double hz) noexcept {
 constexpr double pi=3.1415926535897932384626433832795;
 const double w=2.*pi*hz/rate,co=std::cos(w),si=std::sin(w),co2=std::cos(2.*w),si2=std::sin(2.*w);
 const double nr=c.b0+c.b1*co+c.b2*co2,ni=c.b1*si+c.b2*si2;
 const double dr=1.+c.a1*co+c.a2*co2,di=c.a1*si+c.a2*si2;
 return std::sqrt((nr*nr+ni*ni)/std::max(1e-30,dr*dr+di*di));
}

} // namespace mlp::spectral_eq
#endif
