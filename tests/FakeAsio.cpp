// Test-only ASIO driver: input 1 plays an LTC file, inputs 2-3 a 1 kHz sine, outputs 1-2 are recorded.
#include <windows.h>
#include <unknwn.h>
#include <cstdio>
#include <cmath>
#include <vector>
#include <atomic>
#include "asiosys.h"
#include "asio.h"
#include "iasiodrv.h"
static const CLSID ID={0x5a1b2c3d,0x1111,0x4222,{0x83,0x33,0x44,0x55,0x66,0x77,0x88,0x99}};
struct D: IASIO { LONG rc=1; double sr=48000; long bs=0; ASIOCallbacks cb{}; std::vector<float> mem; float* buf[2][16]{}; std::atomic<bool> run{false}; HANDLE th=0; std::vector<float> ltc; size_t lp=0; long long t=0; FILE* rec=0;
 HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**p) override {*p=this;AddRef();return S_OK;} ULONG STDMETHODCALLTYPE AddRef() override{return ++rc;} ULONG STDMETHODCALLTYPE Release() override{ if(--rc==0){stop();delete this;return 0;} return rc;} virtual ~D(){}
 ASIOBool init(void*) override{return ASIOTrue;} void getDriverName(char*n) override{strcpy(n,"Prueba ASIO");} long getDriverVersion() override{return 1;} void getErrorMessage(char*s) override{*s=0;}
 static DWORD WINAPI T(void*p){((D*)p)->loop();return 0;}
 ASIOError start() override{ if(run)return ASE_OK; if(ltc.empty()) if(FILE*f=fopen(getenv("VR_LTC")?getenv("VR_LTC"):"none","rb")){float b[4096];size_t n;while((n=fread(b,4,4096,f))>0)ltc.insert(ltc.end(),b,b+n);fclose(f);} if(!rec)rec=fopen(getenv("VR_REC")?getenv("VR_REC"):"nul","ab"); run=true; th=CreateThread(0,0,T,this,0,0); SetThreadPriority(th,THREAD_PRIORITY_TIME_CRITICAL); return ASE_OK; }
 ASIOError stop() override{ run=false; if(th){WaitForSingleObject(th,2000);CloseHandle(th);th=0;} if(rec){fclose(rec);rec=0;} return ASE_OK; }
 void loop(){ timeBeginPeriod(1); LARGE_INTEGER f,a,b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); long long done=0; int k=0;
  while(run){ QueryPerformanceCounter(&b); double due=(b.QuadPart-a.QuadPart)*sr/f.QuadPart; if(due<done){Sleep(1);continue;} if(due>done+48000)done=(long long)due;
   for(int i=0;i<bs;i++){ float s=.25f*(float)sin(2*M_PI*1000*(double)(t+i)/sr); if(buf[k][0])buf[k][0][i]=lp<ltc.size()?ltc[lp]:0; lp++; if(buf[k][1])buf[k][1][i]=s; if(buf[k][2])buf[k][2][i]=s; for(int c=3;c<8;c++)if(buf[k][c])buf[k][c][i]=0; }
   cb.bufferSwitch(k,ASIOTrue); if(rec)for(int i=0;i<bs;i++){float o[2]={buf[k][8]?buf[k][8][i]:0,buf[k][9]?buf[k][9][i]:0};fwrite(o,4,2,rec);} t+=bs; done+=bs; k^=1; } }
 ASIOError getChannels(long*i,long*o) override{*i=*o=8;return ASE_OK;} ASIOError getLatencies(long*i,long*o) override{*i=*o=bs+32;return ASE_OK;}
 ASIOError getBufferSize(long*a,long*b,long*p,long*g) override{*a=32;*b=1024;*p=256;*g=1;return ASE_OK;}
 ASIOError canSampleRate(ASIOSampleRate r) override{return r==48000||r==44100?ASE_OK:ASE_NoClock;} ASIOError getSampleRate(ASIOSampleRate*r) override{*r=sr;return ASE_OK;} ASIOError setSampleRate(ASIOSampleRate r) override{sr=r;return ASE_OK;}
 ASIOError getClockSources(ASIOClockSource*c,long*n) override{*n=1;memset(c,0,sizeof*c);strcpy(c->name,"Int");c->isCurrentSource=ASIOTrue;return ASE_OK;} ASIOError setClockSource(long) override{return ASE_OK;} ASIOError getSamplePosition(ASIOSamples*,ASIOTimeStamp*) override{return ASE_OK;}
 ASIOError getChannelInfo(ASIOChannelInfo*i) override{i->type=ASIOSTFloat32LSB;i->isActive=ASIOTrue;i->channelGroup=0;sprintf(i->name,"%s %ld",i->isInput?"Entrada":"Salida",i->channel+1);return ASE_OK;}
 ASIOError createBuffers(ASIOBufferInfo*b,long n,long s,ASIOCallbacks*c) override{ bs=s;cb=*c;mem.assign(s*32,0);memset(buf,0,sizeof buf);for(int i=0;i<n;i++){int k=b[i].channelNum+(b[i].isInput?0:8);for(int h=0;h<2;h++){buf[h][k]=&mem[s*(k*2+h)];b[i].buffers[h]=buf[h][k];}}return ASE_OK;}
 ASIOError disposeBuffers() override{stop();return ASE_OK;} ASIOError controlPanel() override{return ASE_OK;} ASIOError future(long,void*) override{return ASE_InvalidParameter;} ASIOError outputReady() override{return ASE_NotPresent;} };
struct F: IClassFactory{ HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**p) override{*p=this;return S_OK;} ULONG STDMETHODCALLTYPE AddRef() override{return 2;} ULONG STDMETHODCALLTYPE Release() override{return 1;} HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown*,REFIID,void**p) override{*p=new D();return S_OK;} HRESULT STDMETHODCALLTYPE LockServer(BOOL) override{return S_OK;} } fac;
extern "C" __declspec(dllexport) HRESULT WINAPI DllGetClassObject(REFCLSID c,REFIID,void**p){ if(!IsEqualGUID(c,ID))return CLASS_E_CLASSNOTAVAILABLE; *p=&fac; return S_OK; }
extern "C" __declspec(dllexport) HRESULT WINAPI DllCanUnloadNow(){return S_FALSE;}
