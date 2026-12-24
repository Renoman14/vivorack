#include "../Source/Ltc.h"
#include <cstdio>
#include <vector>
#include <random>
using namespace std;
vector<float> gen(double sr,double fps,int nom,bool df,Timecode t,int frames,double amp,double noise,double lp,double dc){
  vector<float> o; double pos=0,end=0; float lv=1; mt19937 r(1); normal_distribution<double> N(0,1); double y=0;
  t.drop=df;
  for(int k=0;k<frames;k++){ int b[80]={0}; auto put=[&](int s,int n,int v){for(int i=0;i<n;i++)b[s+i]=(v>>i)&1;};
    put(0,4,t.f%10);put(8,2,t.f/10);put(10,1,df);put(16,4,t.s%10);put(24,3,t.s/10);put(32,4,t.m%10);put(40,3,t.m/10);put(48,4,t.h%10);put(56,2,t.h/10);
    int s[16]={0,0,1,1,1,1,1,1,1,1,1,1,1,1,0,1};for(int i=0;i<16;i++)b[64+i]=s[i];
    for(int i=0;i<80;i++){ for(int h=0;h<2;h++){ if(h==0||b[i])lv=-lv; end+=sr/fps/160; while(pos<end){ y+=lp*(lv-y); o.push_back(float(amp*y+noise*N(r)+dc)); pos++; } } }
    t.increment(nom);} return o;}
int main(){ int bad=0; for(double sr:{44100.,48000.,96000.}) for(int m=0;m<4;m++) for(double amp:{1.0,0.1,0.01}) for(double nz:{0.0,0.05}) for(double lp:{1.0,0.35}) {
   double fps[]={24,25,30000./1001,30};int nom[]={24,25,30,30}; bool df=m==2; Timecode s; s.h=1;s.m=59;s.s=58;s.f=0;
   auto v=gen(sr,fps[m],nom[m],df,s,300,amp,amp*nz,lp,0.02*amp); LtcDecoder d; d.prepare(sr); int first=-1,last=-1,ch=0,jumps=0; Timecode e;
   for(size_t i=0;i+64<=v.size();i+=64){ d.process(&v[i],64); int k=d.publishedKey; if(k!=last){ if(first<0)first=i; else {e=Timecode::fromKey(last);e.drop=df;e.increment(nom[m]); if(e.key()!=k)jumps++;} last=k; ch++; } }
   Timecode x=s; x.drop=df; for(int i=0;i<299;i++)x.increment(nom[m]);
   bool ok=jumps==0&&ch>=296&&abs(d.fps-fps[m])<0.02&&last==x.key(); if(!ok){bad++; printf("FAIL sr%g fps%g amp%g nz%g lp%g ch%d j%d fps%.3f last%d exp%d\n",sr,fps[m],amp,nz,lp,ch,jumps,(float)d.fps,last,x.key());}}
  // noise / music-like must never lock
  mt19937 r(2); normal_distribution<float> N(0,.2f); LtcDecoder d; d.prepare(48000); vector<float> q(64); int lock=0; for(int i=0;i<48000*300/64;i++){for(auto&z:q)z=N(r);d.process(q.data(),64);lock+=d.lockedFlag;} printf("fallos=%d falsos=%d\n",bad,lock);}
