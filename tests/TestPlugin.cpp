#include <juce_audio_utils/juce_audio_utils.h>
#include <cmath>
using namespace juce;
struct P : AudioProcessor, Timer {
  AudioParameterFloat *gain, *crash, *nan, *guiCrash; float dl[2][64]{}; int pos=0;
  P():AudioProcessor(BusesProperties().withInput("In",AudioChannelSet::stereo()).withOutput("Out",AudioChannelSet::stereo())){
    addParameter(gain=new AudioParameterFloat({"gain",1},"Gain",0,1,1)); addParameter(crash=new AudioParameterFloat({"crash",1},"Crash",0,1,0));
    addParameter(nan=new AudioParameterFloat({"nan",1},"NaN",0,1,0)); addParameter(guiCrash=new AudioParameterFloat({"gcrash",1},"GuiCrash",0,1,0)); setLatencySamples(64); startTimer(50);}
  void timerCallback() override { if(*guiCrash>0.5f){ *(volatile int*)nullptr=1; } }
  void prepareToPlay(double,int) override {} void releaseResources() override {}
  bool isBusesLayoutSupported(const BusesLayout&l) const override { auto a=l.getMainInputChannelSet(); return a==l.getMainOutputChannelSet()&&(a==AudioChannelSet::mono()||a==AudioChannelSet::stereo()); }
  // BURN: fixed amount of work per channel and sample (VR_BURN)
  int burn=SystemStats::getEnvironmentVariable("VR_BURN","0").getIntValue(); volatile double sink=0;
  void processBlock(AudioBuffer<float>&b,MidiBuffer&) override { { double x=.3; for(int i=0;i<burn*b.getNumSamples()*getMainBusNumInputChannels();i++) x=std::sqrt(x*1.0001+.1); sink=x; } if(*crash>0.5f) *(volatile int*)nullptr=1;
    for(int i=0;i<b.getNumSamples();i++){ for(int c=0;c<jmin(2,b.getNumChannels());c++){ float x=b.getSample(c,i); float y=dl[c][pos]; dl[c][pos]=x; b.setSample(c,i,*nan>0.5f?NAN:y**gain);} pos=(pos+1)%64; } }
  AudioProcessorEditor* createEditor() override { return new GenericAudioProcessorEditor(*this);} bool hasEditor() const override {return true;}
  const String getName() const override {return "VRTest";} bool acceptsMidi() const override{return false;} bool producesMidi() const override{return false;} double getTailLengthSeconds() const override{return 0;}
  int getNumPrograms() override{return 1;} int getCurrentProgram() override{return 0;} void setCurrentProgram(int) override{} const String getProgramName(int) override{return {};} void changeProgramName(int,const String&) override{}
  void getStateInformation(MemoryBlock&m) override { MemoryOutputStream o(m,false); o.writeFloat(*gain);} void setStateInformation(const void*d,int n) override { MemoryInputStream i(d,(size_t)n,false); *gain=i.readFloat(); }
};
AudioProcessor* JUCE_CALLTYPE createPluginFilter(){ return new P(); }
