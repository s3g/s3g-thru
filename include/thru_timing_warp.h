#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

// Clip-owned timing ramps. A ramp maps elapsed cycle time to sequence phase;
// events use its inverse. No sample reader, pitch or gate envelope is warped.
namespace s3g_thru_warp {
constexpr int passes = 4, fields = 8, size = 512;
constexpr std::array<double,6> cycles{1,2,4,8,16,32};
constexpr std::array<const char*,4> referenceCycles{"lane-a","lane-b","lane-c","lane-d"};
constexpr int cycleCount=cycles.size()+referenceCycles.size();
constexpr int referenceLane(int cycle){
 return cycle>=int(cycles.size())&&cycle<cycleCount?cycle-int(cycles.size()):-1;
}
constexpr double fixedBeats(int cycle){return referenceLane(cycle)>=0?4:cycles[std::clamp(cycle,0,int(cycles.size())-1)];}
struct Pass {
  int type=0; // Off / Curve / Euclidean
  float from=0,to=1,div=2,shape=1.36f,grid=8,pulses=5,mix=1;
};
struct Config { bool enabled=false; int cycle=2; std::array<Pass,passes> stages{}; };
inline float value(const Pass& p,int field){
 const float v[]{float(p.type),p.from,p.to,p.div,p.shape,p.grid,p.pulses,p.mix};return v[field];
}
inline bool valid(const Pass& p){
 for(int f=0;f<fields;++f)if(!std::isfinite(value(p,f)))return false;
 return p.type>=0&&p.type<=2&&p.from>=0&&p.to<=1&&p.to-p.from>=.00999f
     &&p.div>=1&&p.div<=16&&p.div==std::floor(p.div)
     &&p.shape>=.33f&&p.shape<=3&&p.grid>=2&&p.grid<=64&&p.grid==std::floor(p.grid)
     &&p.pulses>=1&&p.pulses<=p.grid&&p.pulses==std::floor(p.pulses)&&p.mix>=0&&p.mix<=1;
}
inline bool valid(const Config& c){if(c.cycle<0||c.cycle>=cycleCount)return false;for(const auto& p:c.stages)if(!valid(p))return false;return true;}
inline void set(Pass& p,int field,float v){
 switch(field){case 0:p.type=int(std::round(std::clamp(v,0.f,2.f)));break;
 case 1:p.from=std::clamp(v,0.f,p.to-.01f);break;
 case 2:p.to=std::clamp(v,p.from+.01f,1.f);break;
 case 3:p.div=std::round(std::clamp(v,1.f,16.f));break;
 case 4:p.shape=std::clamp(v,.33f,3.f);break;
 case 5:p.grid=std::round(std::clamp(v,2.f,64.f));p.pulses=std::min(p.pulses,p.grid);break;
 case 6:p.pulses=std::round(std::clamp(v,1.f,p.grid));break;
 case 7:p.mix=std::clamp(v,0.f,1.f);break;default:break;}
}
inline bool enabled(const Config& c){
 return c.enabled&&std::any_of(c.stages.begin(),c.stages.end(),[](const Pass& p){return p.type!=0&&p.mix>0;});
}
// Evenly spaced integer pulse counts. Interpolate cell endpoints instead of
// discontinuous jumps: strong settings stay useful without same-frame storms.
inline double euclidean(double x,int grid,int pulses){
 if(x>=1)return 1;
 if(x<=0)return 0;
 const double cell=x*grid;const int i=int(cell);
 const double a=std::ceil(double(i)*pulses/grid),b=std::ceil(double(i+1)*pulses/grid);
 return (a+(b-a)*(cell-i))/pulses;
}
struct Map {
 std::array<float,size+1> ramp{};
 bool active=false;
 double beats=4;
 static double sample(const std::array<float,size+1>& a,double x){
  const double at=std::clamp(x,0.,1.)*size;const int i=std::min(size-1,int(at));
  return a[i]+(a[i+1]-a[i])*(at-i);
 }
 void compile(const Config& c){
  active=false;beats=fixedBeats(c.cycle);
  for(int i=0;i<=size;++i)ramp[i]=float(i)/size;
  if(!enabled(c))return;
  for(const auto& p:c.stages){
   if(!p.type||p.mix==0)continue;
   active=true;
   const double low=sample(ramp,p.from),high=sample(ramp,p.to),span=p.to-p.from;
   for(int i=0;i<=size;++i){const double x=double(i)/size;if(x<=p.from||x>=p.to)continue;
    const double local=(x-p.from)/span;double shaped=0;
    if(p.type==1){const double v=local*p.div,k=std::floor(v);shaped=(k+std::pow(v-k,p.shape))/p.div;}
    else shaped=euclidean(local,int(p.grid),int(p.pulses));
    ramp[i]=float((1-p.mix)*ramp[i]+p.mix*(low+(high-low)*shaped));
   }
  }
  // Keep a small straight component. A strictly increasing ramp has a unique
  // inverse and a bounded instantaneous event density at maximum settings.
  if(active)for(int i=0;i<=size;++i)ramp[i]=.9375f*ramp[i]+.0625f*float(i)/size;
 }
 double phase(double physical)const{return active?sample(ramp,physical):physical;}
 double time(double authored)const{
  if(!active)return authored;
  authored=std::clamp(authored,0.,1.);
  int a=0,b=size;while(b-a>1){const int m=(a+b)/2;if(ramp[m]<authored)a=m;else b=m;}
  return (a+(authored-ramp[a])/std::max(1.e-12,double(ramp[b]-ramp[a])))/size;
 }
 double map(double beat,bool inverse=false,double period=0)const{
  if(!active)return beat;
  const double span=period>0?period:beats;
  const double cycle=std::floor(beat/span),x=beat/span-cycle;
  return (cycle+(inverse?phase(x):time(x)))*span;
 }
 // Bound the final incomplete cycle to the clip endpoint, just like Swing.
 double clip(double t,double duration,double beatMs,bool inverse=false,double period=0)const{
  if(!active||!(duration>0)||!(beatMs>0))return t;
  const double cycle=(period>0?period:beats)*beatMs,tail=cycle*std::floor(duration/cycle);
  if(t>=tail&&duration>tail){const double length=(duration-tail)/cycle,edge=time(length),x=(t-tail)/cycle;
   return tail+(inverse?phase(x*edge/length):time(x)*length/edge)*cycle;}
  return map(t/beatMs,inverse,period)*beatMs;
 }
};
}
