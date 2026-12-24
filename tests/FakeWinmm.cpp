// Test-only winmm.dll: one working MIDI input fed from a text file, and one that is busy.
#define _WINMM_
#include <windows.h>
#include <mmsystem.h>
#include <cstdio>
#define X extern "C" __declspec(dllexport)
typedef void (CALLBACK*CB)(HMIDIIN,UINT,DWORD_PTR,DWORD_PTR,DWORD_PTR); static CB cb; static DWORD_PTR inst; static volatile LONG run,gen;
static DWORD WINAPI T(void*g){ while(run&&gen==(LONG)(LONG_PTR)g){ if(FILE*f=fopen("Z:\\tmp\\midi.cmd","r")){unsigned a,b,c;CB k=cb;while(fscanf(f,"%x %x %x",&a,&b,&c)==3)k((HMIDIIN)1,MIM_DATA,inst,a|b<<8|c<<16,GetTickCount());fclose(f);DeleteFileA("Z:\\tmp\\midi.cmd");} Sleep(5);} return 0; }
X UINT WINAPI midiInGetNumDevs(){return 2;} X MMRESULT WINAPI midiInGetDevCapsW(UINT_PTR i,LPMIDIINCAPSW c,UINT){memset(c,0,sizeof*c);wcscpy(c->szPname,i?L"Puerto ocupado":L"WING MIDI");return 0;}
X MMRESULT WINAPI midiInOpen(LPHMIDIIN h,UINT i,DWORD_PTR c,DWORD_PTR u,DWORD){ if(i)return MMSYSERR_ALLOCATED; *h=(HMIDIIN)1;cb=(CB)c;inst=u;return 0;}
X MMRESULT WINAPI midiInStart(HMIDIIN){run=1;LONG g=++gen;CreateThread(0,0,T,(void*)(LONG_PTR)g,0,0);return 0;} X MMRESULT WINAPI midiInStop(HMIDIIN){run=0;return 0;} X MMRESULT WINAPI midiInReset(HMIDIIN){run=0;return 0;} X MMRESULT WINAPI midiInClose(HMIDIIN){run=0;Sleep(20);return 0;}
X MMRESULT WINAPI midiInAddBuffer(HMIDIIN,LPMIDIHDR,UINT){return 0;} X MMRESULT WINAPI midiInPrepareHeader(HMIDIIN,LPMIDIHDR,UINT){return 0;} X MMRESULT WINAPI midiInUnprepareHeader(HMIDIIN,LPMIDIHDR,UINT){return 0;} X MMRESULT WINAPI midiInMessage(HMIDIIN,UINT,DWORD_PTR,DWORD_PTR){return MMSYSERR_NOTSUPPORTED;}
X UINT WINAPI midiOutGetNumDevs(){return 0;} X MMRESULT WINAPI midiOutGetDevCapsW(UINT_PTR,LPMIDIOUTCAPSW,UINT){return 2;} X MMRESULT WINAPI midiOutOpen(LPHMIDIOUT,UINT,DWORD_PTR,DWORD_PTR,DWORD){return 2;} X MMRESULT WINAPI midiOutClose(HMIDIOUT){return 0;} X MMRESULT WINAPI midiOutLongMsg(HMIDIOUT,LPMIDIHDR,UINT){return 0;} X MMRESULT WINAPI midiOutShortMsg(HMIDIOUT,DWORD){return 0;} X MMRESULT WINAPI midiOutPrepareHeader(HMIDIOUT,LPMIDIHDR,UINT){return 0;} X MMRESULT WINAPI midiOutUnprepareHeader(HMIDIOUT,LPMIDIHDR,UINT){return 0;} X MMRESULT WINAPI midiOutMessage(HMIDIOUT,UINT,DWORD_PTR,DWORD_PTR){return MMSYSERR_NOTSUPPORTED;}
X MMRESULT WINAPI timeBeginPeriod(UINT){return 0;} X MMRESULT WINAPI timeEndPeriod(UINT){return 0;} X DWORD WINAPI timeGetTime(){return GetTickCount();} X MMRESULT WINAPI timeSetEvent(UINT,UINT,LPTIMECALLBACK,DWORD_PTR,UINT){return 0;} X MMRESULT WINAPI timeKillEvent(UINT){return 0;}
