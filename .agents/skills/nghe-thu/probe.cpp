#include "hearGOD/sofa_loader.h"
#include "hearGOD/nuols_engine.h"
#include "hearGOD/peq_parser.h"
#include "hearGOD/biquad_chain.h"
#include "hearGOD/dfe_compensator.h"
#include <chrono>
#include <cstdio>
#include <cmath>
#include <complex>
using namespace hearGOD;
static int onset(const std::vector<float>&v){float p=0;for(float x:v)p=std::max(p,std::fabs(x));for(size_t i=0;i<v.size();++i)if(std::fabs(v[i])>0.2f*p)return i;return -1;}
static double mag(const BiquadCoeff&c,double f){auto z=std::polar(1.0,-2*M_PI*f/48000);return 20*std::log10(std::abs((double(c.b0)+double(c.b1)*z+double(c.b2)*z*z)/(1.0+double(c.a1)*z+double(c.a2)*z*z)));}
static BiquadCoeff rbjShelf(bool hi,double f,double g,double Q){double A=pow(10,g/40),w=2*M_PI*f/48000,c=cos(w),al=sin(w)/(2*Q),s=2*sqrt(A)*al,k=hi?-1:1;
 double a0=(A+1)+k*(A-1)*c+s;BiquadCoeff r;r.b0=A*((A+1)-k*(A-1)*c+s)/a0;r.b1=k*2*A*((A-1)-k*(A+1)*c)/a0;r.b2=A*((A+1)-k*(A-1)*c-s)/a0;r.a1=-k*2*((A-1)+k*(A+1)*c)/a0;r.a2=((A+1)+k*(A-1)*c-s)/a0;return r;}
int main(int n,char**a){
 for(int i=1;i<n;++i){std::string p=a[i];
  if(p.ends_with(".sofa")){SOFALoader s;auto t0=std::chrono::steady_clock::now();if(!s.load(p,48000))continue;
   auto h=s.getNearestHRIR(90,0);auto t1=std::chrono::steady_clock::now();
   printf("SOFA %s len=%d az90 delayL=%.6f delayR=%.6f onsetL=%d onsetR=%d load=%.0fms\n",p.c_str(),s.irLength(),h->delayL,h->delayR,onset(h->left),onset(h->right),std::chrono::duration<double,std::milli>(t1-t0).count());
   int np=std::max(1,(s.irLength()+255)/256);NUOLSEngine e(256,np,48000);
   for(int c=0;c<16;++c){auto q=s.getHRIRForChannel((Channel)c);if(c!=3&&q)e.loadHRIR((Channel)c,q->left.data(),q->right.data(),q->irLength);}
   std::vector<std::vector<float>> b(16,std::vector<float>(256,0.1f));const float*in[16];for(int c=0;c<16;++c)in[c]=b[c].data();std::vector<float> o(512);
   auto u0=std::chrono::steady_clock::now();for(int k=0;k<20000;++k)e.process(in,o.data(),16);auto u1=std::chrono::steady_clock::now();
   double us=std::chrono::duration<double,std::micro>(u1-u0).count()/20000;printf("  engine 16ch partitions=%d: %.1f us per 5333 us block = %.2f%% of one core\n",np,us,us/53.33);
   DFECompensator d;auto all=s.getAllHRIRs();auto v0=std::chrono::steady_clock::now();d.compute(all,s.irLength());auto v1=std::chrono::steady_clock::now();for(int k=0;k<22;++k)d.apply(h->left.data(),h->irLength);auto v2=std::chrono::steady_clock::now();
   printf("  DFE compute %.0f ms, 22 applies %.2f ms\n",std::chrono::duration<double,std::milli>(v1-v0).count(),std::chrono::duration<double,std::milli>(v2-v1).count());
  }else{auto e=parsePEQ(p,48000);if(!e)continue;double worst=0,wf=0;double lo=1e9,hi=-1e9;
   for(double f=20;f<20000;f*=1.02){double x=0,y=0;for(auto&q:e->filters){auto c=makeBiquad(q.type,q.freqHz,q.gainDb,q.Q,48000);x+=mag(c,f);bool sh=q.type==FilterType::LOWSHELF||q.type==FilterType::HIGHSHELF;y+=mag(sh?rbjShelf(q.type==FilterType::HIGHSHELF,q.freqHz,q.gainDb,q.Q):c,f);}
    if(std::fabs(x-y)>std::fabs(worst)){worst=x-y;wf=f;}hi=std::max(hi,x);}
   printf("EQ %s: worst shelf error %.2f dB at %.0f Hz; max gain after preamp %.2f dB\n",p.c_str(),worst,wf,hi+e->preampDb);}
 }}
