// Every item must run exactly once per block, whatever the timing of the helpers.
#include "../Source/Pool.h"
#include <cstdio>
#include <cstdlib>
int main(int c,char**v){ RealtimePool p; p.start(); struct J{int hits[60]; int block;} j{}; long bad=0; const int N=c>1?atoi(v[1]):300000;
 for(int b=0;b<N;b++){ int n=1+b%50; for(auto&h:j.hits)h=0; j.block=b; p.run([](void*q,int i){auto&k=*(J*)q; k.hits[i]+=1; volatile int x=0; for(int z=0;z<(k.block*7+i*13)%300;z++)x=x+1;},&j,n);
  for(int i=0;i<60;i++) if(j.hits[i]!=(i<n)) bad++; } printf("bloques %d, errores %ld\n",N,bad); return bad!=0; }
