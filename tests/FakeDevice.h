#pragma once
// Simulated interface for tests without audio hardware: 1 kHz on every input, first output recorded to VR_REC.
struct FakeDevice : juce::AudioIODevice, juce::Thread
{
    juce::AudioIODeviceCallback* cb = nullptr; int block = 128; bool open_ = false;
    FakeDevice() : AudioIODevice ("Prueba", "Prueba"), Thread ("fake") {}
    ~FakeDevice() override { stop(); }
    static juce::StringArray n (const char* p) { juce::StringArray a; for (int i = 1; i < 9; ++i) a.add (p + juce::String (i)); return a; }
    juce::StringArray getOutputChannelNames() override { return n ("Out "); } juce::StringArray getInputChannelNames() override { return n ("In "); }
    juce::Array<double> getAvailableSampleRates() override { return { 48000.0 }; } juce::Array<int> getAvailableBufferSizes() override { return { 64, 128, 256 }; } int getDefaultBufferSize() override { return 128; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double, int b) override { block = b > 0 ? b : 128; open_ = true; return {}; }
    void close() override { stop(); open_ = false; } bool isOpen() override { return open_; }
    void start (juce::AudioIODeviceCallback* c) override { stop(); if (c) { c->audioDeviceAboutToStart (this); cb = c; startThread(); } }
    void stop() override { if (cb) { stopThread (3000); auto* c = cb; cb = nullptr; c->audioDeviceStopped(); } }
    bool isPlaying() override { return cb != nullptr; } juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return block; } double getCurrentSampleRate() override { return 48000; } int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { juce::BigInteger b; b.setRange (0, 8, true); return b; } juce::BigInteger getActiveInputChannels() const override { return getActiveOutputChannels(); }
    int getOutputLatencyInSamples() override { return block; } int getInputLatencyInSamples() override { return block; }
    void run() override
    {
        juce::AudioBuffer<float> in (8, block), out (8, block); long t = 0; const double t0 = juce::Time::getMillisecondCounterHiRes();
        FILE* f = std::getenv ("VR_REC") ? std::fopen (std::getenv ("VR_REC"), "ab") : nullptr;
        while (! threadShouldExit())
        {
            while (juce::Time::getMillisecondCounterHiRes() - t0 < t * 1000.0 / 48000) juce::Thread::sleep (1);
            for (int i = 0; i < block; ++i) for (int c = 0; c < 8; ++c) in.setSample (c, i, 0.25f * (float) std::sin (2 * juce::MathConstants<double>::pi * 1000 * (double) (t + i) / 48000));
            cb->audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), 8, out.getArrayOfWritePointers(), 8, block, {});
            if (f) for (int i = 0; i < block; ++i) { float o[2] = { out.getSample (0, i), out.getSample (1, i) }; std::fwrite (o, 4, 2, f); }
            t += block;
        }
        if (f) std::fclose (f);
    }
};
struct FakeType : juce::AudioIODeviceType
{
    FakeType() : AudioIODeviceType ("Prueba") {} void scanForDevices() override {}
    juce::StringArray getDeviceNames (bool) const override { return { "Prueba" }; } int getDefaultDeviceIndex (bool) const override { return 0; }
    int getIndexOfDevice (juce::AudioIODevice* d, bool) const override { return d ? 0 : -1; } bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice (const juce::String& a, const juce::String& b) override { return a.isEmpty() && b.isEmpty() ? nullptr : new FakeDevice(); }
};
