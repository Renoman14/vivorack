#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Ltc.h"
#include "Pool.h"

extern "C" unsigned vr_guarded_call (void (*fn) (void*), void* ctx);

inline juce::String U (const char* utf8) { return juce::String::fromUTF8 (utf8); }

template <typename Fn> unsigned guarded (Fn&& fn)
{
    using F = std::remove_reference_t<Fn>;
    return vr_guarded_call ([] (void* p) { (*static_cast<F*> (p))(); }, (void*) &fn);
}

inline juce::File dataDir()
{
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    base = base.getChildFile ("Application Support");
   #endif
    auto d = base.getChildFile ("VivoRack");
    d.createDirectory(); return d;
}
inline void logLine (const juce::String& s)
{
    dataDir().getChildFile ("log.txt").appendText (juce::Time::getCurrentTime().toString (true, true, true, true) + "  " + s + "\n");
}

//==============================================================================
struct Slot
{
    juce::String id = juce::Uuid().toString();
    juce::PluginDescription desc;
    std::unique_ptr<juce::AudioPluginInstance> inst;      // null when the plugin could not be loaded
    juce::String savedState, error;                       // state kept so that saving never loses it
    std::atomic<bool> safe { false };                      // scenes leave this plugin alone
    std::atomic<bool> bypass { false }, dead { false }, badAudio { false };
    std::atomic<unsigned> fault { 0 };
    int latency = 0; bool wantMono = false;
    std::atomic<float> load { 0 }, peakLoad { 0 };         // share of the block time

    // audio thread only
    juce::AudioBuffer<float> buf, dry;
    juce::MidiBuffer midi;
    int dryPos = 0; float wet = 0;

    ~Slot() { if (dead) (void) inst.release(); }          // never call into a plugin that has crashed

    void prepare (double sr, int block)
    {
        if (inst == nullptr || dead) return;
        const auto code = guarded ([&]
        {
            inst->releaseResources();
            const auto original = inst->getBusesLayout();
            bool set = false;
            if (wantMono)                                  // half the work on mono channels, when the plugin allows it
            {
                auto m = original;
                for (auto* buses : { &m.inputBuses, &m.outputBuses })
                    for (int i = 0; i < buses->size(); ++i)
                        buses->getReference (i) = i == 0 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::disabled();
                set = inst->setBusesLayout (m);
                if (! set)
                {
                    m = original;
                    if (m.inputBuses.size() > 0)  m.inputBuses.getReference (0)  = juce::AudioChannelSet::mono();
                    if (m.outputBuses.size() > 0) m.outputBuses.getReference (0) = juce::AudioChannelSet::mono();
                    set = inst->setBusesLayout (m);
                }
            }
            juce::AudioProcessor::BusesLayout l = original;
            for (auto* buses : { &l.inputBuses, &l.outputBuses })
                for (int i = 0; i < buses->size(); ++i)
                    buses->getReference (i) = i == 0 ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled();
            if (! set && ! inst->setBusesLayout (l))
            {
                auto l2 = inst->getBusesLayout();
                if (l2.inputBuses.size() > 0)  l2.inputBuses.getReference (0)  = juce::AudioChannelSet::stereo();
                if (l2.outputBuses.size() > 0) l2.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
                inst->setBusesLayout (l2);
            }
            inst->setNonRealtime (false);
            inst->setRateAndBufferSizeDetails (sr, block);
            inst->prepareToPlay (sr, block);
            latency = juce::jlimit (0, 192000, inst->getLatencySamples());
        });
        if (code != 0) { fail (code); return; }
        buf.setSize (juce::jmax (2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()), block);
        buf.clear();
        dry.setSize (2, latency + block + 1); dry.clear(); dryPos = 0; wet = 0;
        midi.ensureSize (2048);
    }

    void fail (unsigned code) { fault = code; dead = true; }

    void process (float* const* io, int n, float rampStep, double sr)
    {
        const auto t0 = juce::Time::getHighResolutionTicks();
        processInner (io, n, rampStep);
        const float used = (float) (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * sr / n);
        load.store (load.load (std::memory_order_relaxed) * 0.99f + used * 0.01f, std::memory_order_relaxed);
        if (used > peakLoad.load (std::memory_order_relaxed)) peakLoad.store (used, std::memory_order_relaxed);
    }

    void processInner (float* const* io, int n, float rampStep)
    {
        if (inst == nullptr || dead.load (std::memory_order_relaxed)) return;
        const int inCh = inst->getMainBusNumInputChannels(), outCh = inst->getMainBusNumOutputChannels();
        const int size = dry.getNumSamples();

        for (int c = 0; c < 2; ++c)          // aligned dry path, so bypass neither clicks nor shifts in time
        {
            auto* d = dry.getWritePointer (c); int w = dryPos;
            for (int i = 0; i < n; ++i) { d[w] = io[c][i]; if (++w == size) w = 0; }
        }

        for (int c = 0; c < buf.getNumChannels(); ++c)
        {
            if (inCh >= 2 && c < 2)       juce::FloatVectorOperations::copy (buf.getWritePointer (c), io[c], n);
            else if (inCh == 1 && c == 0) { auto* b = buf.getWritePointer (0); for (int i = 0; i < n; ++i) b[i] = 0.5f * (io[0][i] + io[1][i]); }
            else                          juce::FloatVectorOperations::clear (buf.getWritePointer (c), n);
        }

        midi.clear();
        bool ok = true;
        const auto code = guarded ([&]
        {
            juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), buf.getNumChannels(), n);
            inst->processBlock (view, midi);
        });
        if (code != 0) { fail (code); ok = false; }

        const float* out[2] = { buf.getReadPointer (0), buf.getReadPointer (outCh >= 2 ? 1 : 0) };
        if (ok)
        {
            float acc = 0;                   // NaN or infinity anywhere makes this non-finite
            for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) acc += out[c][i] * 0.0f;
            if (! (acc == 0.0f)) ok = false;
            badAudio.store (! ok, std::memory_order_relaxed);
        }

        const float target = bypass.load (std::memory_order_relaxed) || outCh == 0 ? 0.0f : 1.0f;
        int r = dryPos - latency; if (r < 0) r += size;
        float w = wet;
        for (int i = 0; i < n; ++i)
        {
            w = w < target ? juce::jmin (target, w + rampStep) : juce::jmax (target, w - rampStep);
            for (int c = 0; c < 2; ++c)
            {
                const float dr = dry.getReadPointer (c)[r];
                io[c][i] = ok ? dr + w * (out[c][i] - dr) : dr;
            }
            if (++r == size) r = 0;
        }
        wet = ok ? w : 0.0f;
        dryPos = (dryPos + n) % size;
    }
};
using SlotPtr = std::shared_ptr<Slot>;

struct Chain
{
    juce::String id = juce::Uuid().toString(), name = "Cadena";
    std::atomic<int>  inCh { -1 }, outCh { -1 };          // first channel, -1 = none
    std::atomic<bool> inStereo { true }, outStereo { true }, mute { false }, safe { false };
    std::atomic<float> gainDb { 0 }, inPeak { 0 }, outPeak { 0 };
    std::vector<SlotPtr> slots;                            // message thread only
    float curGain = 0;                                     // audio thread only
    juce::AudioBuffer<float> work;                         // audio thread only: one per chain, so chains can run on different cores
    bool isMono() const { return ! inStereo && ! outStereo; }
};
using ChainPtr = std::shared_ptr<Chain>;

struct Graph { struct Item { ChainPtr chain; std::vector<SlotPtr> slots; }; std::vector<Item> items; };

//==============================================================================
// "on" and "mix" say whether the scene touches that plugin / that chain's gain and mute.
struct SlotState  { juce::String id; bool bypass = false; std::vector<float> params; bool on = true; };
struct ChainState
{
    juce::String id; float gainDb = 0; bool mute = false; std::vector<SlotState> slots; bool mix = true;
    SlotState* slot (const juce::String& i) { for (auto& s : slots) if (s.id == i) return &s; return nullptr; }
};
struct Scene
{
    juce::String name;
    bool tcOn = false; int tcKey = 0;
    int midiType = 0, midiCh = 1, midiNum = 0;             // 0 none, 1 note, 2 CC, 3 program change
    std::vector<ChainState> chains;
    ChainState* chain (const juce::String& i) { for (auto& c : chains) if (c.id == i) return &c; return nullptr; }
    bool limited() const { for (auto& c : chains) { if (! c.mix) return true; for (auto& s : c.slots) if (! s.on) return true; } return false; }
    // Adds another scene on top: only what that scene includes, the later one wins.
    void merge (const Scene& o)
    {
        for (auto& c : o.chains)
        {
            auto* d = chain (c.id);
            if (d == nullptr) { ChainState n; n.id = c.id; n.mix = false; chains.push_back (n); d = &chains.back(); }
            if (c.mix) { d->gainDb = c.gainDb; d->mute = c.mute; d->mix = true; }
            for (auto& s : c.slots) if (s.on) { if (auto* e = d->slot (s.id)) *e = s; else d->slots.push_back (s); }
        }
    }
    juce::String midiText() const
    {
        if (midiType == 0) return "Sin MIDI";
        return juce::String (midiType == 1 ? "Nota " : midiType == 2 ? "CC " : "Programa ") + juce::String (midiNum) + (midiCh == 0 ? juce::String (", todos") : ", canal " + juce::String (midiCh));
    }
    bool matches (const juce::MidiMessage& m) const { int t, c, n; return classify (m, t, c, n) && t == midiType && (midiCh == 0 || c == midiCh) && n == midiNum; }
    static bool classify (const juce::MidiMessage& m, int& t, int& c, int& n)
    {
        c = m.getChannel();
        if (m.isNoteOn())                                     { t = 1; n = m.getNoteNumber(); return true; }
        if (m.isController() && m.getControllerValue() > 0)   { t = 2; n = m.getControllerNumber(); return true; }
        if (m.isProgramChange())                              { t = 3; n = m.getProgramChangeNumber(); return true; }
        return false;
    }
};

inline juce::String tcText (int key)
{
    if (key < 0) return "--:--:--:--";
    auto t = Timecode::fromKey (key);
    return juce::String::formatted ("%02d:%02d:%02d:%02d", t.h, t.m, t.s, t.f);
}
inline int parseTc (const juce::String& s)
{
    auto p = juce::StringArray::fromTokens (s.trim(), ":;.,", "");
    if (p.size() != 4) return -1;
    for (auto& x : p) if (x.isEmpty() || ! x.containsOnly ("0123456789")) return -1;
    Timecode t; t.h = p[0].getIntValue(); t.m = p[1].getIntValue(); t.s = p[2].getIntValue(); t.f = p[3].getIntValue();
    return t.h > 23 || t.m > 59 || t.s > 59 || t.f > 29 ? -1 : t.key();
}

//==============================================================================
class Engine : public juce::AudioIODeviceCallback, private juce::MidiInputCallback
{
public:
    juce::AudioDeviceManager devices;
    juce::AudioPluginFormatManager formats;
    juce::KnownPluginList known;
    std::vector<ChainPtr> chains;
    std::vector<Scene> scenes;
    LtcDecoder ltc;
    std::atomic<int> ltcInput { -1 };
    std::atomic<float> load { 0 }, peakLoad { 0 }; std::atomic<int> overloads { 0 };
    bool followTc = true, dirty = false; int currentScene = -1;
    std::function<void()> onSceneChanged;
    std::function<void (const juce::MidiMessage&)> onMidi;
    struct MidiPort { juce::String id, name; bool enabled = true, open = false; };
    std::vector<MidiPort> midiPorts; juce::String lastMidi; int midiCount = 0;

    Engine()
    {
        formats.addFormat (new juce::VST3PluginFormat());
       #if JUCE_PLUGINHOST_AU && JUCE_MAC
        formats.addFormat (new juce::AudioUnitPluginFormat());
       #endif
        if (auto x = juce::parseXML (dataDir().getChildFile ("plugins.xml"))) known.recreateFromXml (*x);
    }


    void start()
    {
        auto x = juce::parseXML (dataDir().getChildFile ("audio.xml"));
        if (x != nullptr) cushion = x->getBoolAttribute ("cushion", false);
        if (x != nullptr) audioError = devices.initialise (256, 256, x.get(), false);
        else              devices.initialise (0, 0, nullptr, false);
        devices.addAudioCallback (this);
        refreshMidi();
        midiWatch = juce::MidiDeviceListConnection::make ([this] { refreshMidi(); });
        wantAudio = devices.getCurrentAudioDevice() != nullptr || x != nullptr;
    }
    void stop() { midiInputs.clear(); devices.removeAudioCallback (this); devices.closeAudioDevice(); delete graph.exchange (nullptr); }

    juce::String audioError; bool wantAudio = false, cushion = false;
    int audioThreads() const { return pool.numThreads(); }
    void setCushion (bool on)
    {
        if (cushion == on) return;
        cushion = on;
        if (devices.getCurrentAudioDevice() != nullptr) { devices.closeAudioDevice(); devices.restartLastAudioDevice(); }
        saveAudio();
    }
    void saveAudio() { if (auto x = devices.createStateXml()) { x->setAttribute ("cushion", cushion); x->writeTo (dataDir().getChildFile ("audio.xml")); } }

    juce::String openDevice (const juce::String& name, double sr, int block)
    {
        juce::AudioDeviceManager::AudioDeviceSetup s;
        s.inputDeviceName = s.outputDeviceName = name;
        for (auto* t : devices.getAvailableDeviceTypes())          // a Mac lists inputs and outputs apart; some devices have only one side
            if (t->hasSeparateInputsAndOutputs())
            {
                if (! t->getDeviceNames (true).contains (name))  s.inputDeviceName = {};
                if (! t->getDeviceNames (false).contains (name)) s.outputDeviceName = {};
            } s.sampleRate = sr; s.bufferSize = block;
        s.useDefaultInputChannels = s.useDefaultOutputChannels = false;
        s.inputChannels.setRange (0, 256, true); s.outputChannels.setRange (0, 256, true);
        audioError = devices.setAudioDeviceSetup (s, true);
        wantAudio = name.isNotEmpty();
        if (audioError.isEmpty()) saveAudio();
        return audioError;
    }
    // Called about every 3 s: reopens the interface after a cable or power glitch.
    void reviveAudio()
    {
        auto* d = devices.getCurrentAudioDevice();
        if (wantAudio && (d == nullptr || ! d->isPlaying()))
        {
            logLine ("Audio detenido; reintentando");
            if (d != nullptr) devices.restartLastAudioDevice();
            else if (auto x = juce::parseXML (dataDir().getChildFile ("audio.xml"))) audioError = devices.initialise (256, 256, x.get(), false);
        }
    }

    //== graph: built here, swapped in atomically; the audio thread never waits for the interface ==
    bool publish()
    {
        auto* g = new Graph();
        for (auto& c : chains) { if (c->work.getNumSamples() == 0) c->work.setSize (2, 8192); g->items.push_back ({ c, c->slots }); }
        auto* old = graph.exchange (g);
        if (old == nullptr) return true;
        const auto e = epoch.load(); const auto t0 = juce::Time::getMillisecondCounter();
        while (running.load() && epoch.load() - e < 2)
        {
            if (juce::Time::getMillisecondCounter() - t0 > 1000) return false;     // audio stalled: leak rather than risk it
            juce::Thread::sleep (1);
        }
        delete old; return true;
    }

    // A session made on another computer (or on Windows) names paths that do not exist here: use the same plugin from this list.
    juce::PluginDescription resolve (const juce::PluginDescription& d) const
    {
        if (known.getTypeForFile (d.fileOrIdentifier) != nullptr) return d;
        for (auto& k : known.getTypes()) if (k.pluginFormatName == d.pluginFormatName && k.uniqueId == d.uniqueId) return k;
        for (auto& k : known.getTypes()) if (k.name == d.name && k.manufacturerName == d.manufacturerName) return k;
        return d;
    }
    SlotPtr loadPlugin (const juce::PluginDescription& wanted, bool mono, const juce::String& state = {})
    {
        const auto d = resolve (wanted);
        auto s = std::make_shared<Slot>(); s->desc = d; s->savedState = state; s->wantMono = mono;
        juce::String err;
        const auto code = guarded ([&]
        {
            s->inst = formats.createPluginInstance (d, sampleRate, blockSize, err);
            if (s->inst != nullptr && state.isNotEmpty())
            {
                juce::MemoryBlock mb; mb.fromBase64Encoding (state);
                s->inst->setStateInformation (mb.getData(), (int) mb.getSize());
            }
        });
        if (code != 0) { s->error = U ("Falló al cargar"); s->fail (code); logLine (U ("Falló al cargar: ") + d.name); }
        else if (s->inst == nullptr) { s->error = err.isEmpty() ? juce::String ("No se pudo cargar") : err; logLine (d.name + ": " + s->error); }
        else s->prepare (sampleRate, blockSize);
        return s;
    }
    void insertPlugin (Chain& c, const juce::PluginDescription& d) { c.slots.push_back (loadPlugin (d, c.isMono())); dirty = true; publish(); }
    void removeSlot (Chain& c, int i)
    {
        c.slots[(size_t) i]->bypass = true;
        if (running) juce::Thread::sleep (30);            // fade to dry first
        const auto id = c.slots[(size_t) i]->id;
        c.slots.erase (c.slots.begin() + i); dirty = true; publish();
        for (auto& sc : scenes) if (auto* cs = sc.chain (c.id)) cs->slots.erase (std::remove_if (cs->slots.begin(), cs->slots.end(), [&] (auto& x) { return x.id == id; }), cs->slots.end());
    }
    void removeChain (ChainPtr c)
    {
        chains.erase (std::remove (chains.begin(), chains.end(), c), chains.end()); dirty = true; publish();
        for (auto& sc : scenes) sc.chains.erase (std::remove_if (sc.chains.begin(), sc.chains.end(), [&] (auto& x) { return x.id == c->id; }), sc.chains.end());
    }
    // How many scenes would lose something (slot == nullptr: the whole chain).
    int scenesUsing (const Chain& c, const Slot* slot)
    {
        int n = 0;
        for (auto& sc : scenes) if (auto* cs = sc.chain (c.id))
        {
            bool used = slot == nullptr && cs->mix;
            for (auto& x : cs->slots) if (x.on && (slot == nullptr || x.id == slot->id)) used = true;
            if (used) ++n;
        }
        return n;
    }
    void moveSlot (Chain& c, int i, int to)
    {
        if (to < 0 || to >= (int) c.slots.size()) return;
        std::swap (c.slots[(size_t) i], c.slots[(size_t) to]); dirty = true; publish();
    }
    void reloadSlot (Chain& c, int i)
    {
        auto old = c.slots[(size_t) i]; auto s = loadPlugin (old->desc, c.isMono(), old->savedState);
        s->id = old->id; s->bypass = old->bypass.load(); s->safe = old->safe.load(); c.slots[(size_t) i] = s;
        applyParams (lastApplied);
        publish();
    }

    // Mono/stereo changed: the plugins leave the audio path, are set up again and come back.
    void updateFormat (Chain& c)
    {
        bool change = false; for (auto& s : c.slots) change = change || s->wantMono != c.isMono();
        if (! change) return;
        auto keep = c.slots; c.slots.clear();
        if (! publish()) { c.slots = keep; publish(); return; }
        for (auto& s : keep) { s->wantMono = c.isMono(); s->prepare (sampleRate, blockSize); }
        c.slots = keep; publish();
    }

    //== MIDI inputs: all in use unless switched off ==
    void refreshMidi()
    {
        midiInputs.clear(); midiNames.clear(); midiPorts.clear();
        const auto off = juce::StringArray::fromLines (midiFile().loadFileAsString());
        for (auto& d : juce::MidiInput::getAvailableDevices())
        {
            MidiPort p { d.identifier, d.name, ! off.contains (d.name), false };
            if (p.enabled) if (auto in = juce::MidiInput::openDevice (d.identifier, this)) { in->start(); midiNames.add (d.name); midiInputs.push_back (std::move (in)); p.open = true; }
            midiPorts.push_back (p);
        }
        ++midiListVersion;
    }
    void enableMidi (const juce::String& name, bool on)
    {
        auto off = juce::StringArray::fromLines (midiFile().loadFileAsString()); off.removeEmptyStrings(); off.removeString (name); if (! on) off.add (name);
        midiFile().replaceWithText (off.joinIntoString ("\n")); refreshMidi();
    }
    static juce::File midiFile() { return dataDir().getChildFile ("midi-off.txt"); }
    int midiListVersion = 0;

    //== scenes ==
    SlotState captureSlot (Slot& s, const SlotState* old, bool on)
    {
        SlotState n; n.id = s.id; n.bypass = s.bypass; n.on = on;
        if (s.inst != nullptr && ! s.dead) { for (auto* p : s.inst->getParameters()) n.params.push_back (p->getValue()); }
        else if (old != nullptr) n.params = old->params;                    // a failed plugin keeps what the scene knew
        return n;
    }
    // Stores the current values. What the scene includes stays as it was; new items join only if the scene covered everything.
    void capture (Scene& sc)
    {
        Scene old = sc; const bool join = ! old.limited(); sc.chains.clear();
        for (auto& c : chains)
        {
            auto* oc = old.chain (c->id);
            ChainState cs; cs.id = c->id; cs.gainDb = c->gainDb; cs.mute = c->mute; cs.mix = oc != nullptr ? oc->mix : join;
            for (auto& s : c->slots) { auto* os = oc != nullptr ? oc->slot (s->id) : nullptr; cs.slots.push_back (captureSlot (*s, os, os != nullptr ? os->on : join)); }
            sc.chains.push_back (std::move (cs));
        }
        dirty = true;
    }
    bool includes (Scene& sc, const Chain& c, const Slot* s) { auto* cs = sc.chain (c.id); if (cs == nullptr) return false; if (s == nullptr) return cs->mix; auto* x = cs->slot (s->id); return x != nullptr && x->on; }
    void include (Scene& sc, Chain& c, Slot* s, bool on)
    {
        auto* cs = sc.chain (c.id);
        if (cs == nullptr) { ChainState n; n.id = c.id; n.gainDb = c.gainDb; n.mute = c.mute; n.mix = false; sc.chains.push_back (n); cs = &sc.chains.back(); }
        if (s == nullptr) cs->mix = on;
        else if (auto* x = cs->slot (s->id)) x->on = on;
        else cs->slots.push_back (captureSlot (*s, nullptr, on));
        dirty = true;
    }
    juce::String scopeText (Scene& sc)
    {
        juce::StringArray names; bool all = true;
        for (auto& c : chains)
        {
            int in = includes (sc, *c, nullptr) ? 1 : 0; for (auto& s : c->slots) if (includes (sc, *c, s.get())) ++in;
            const int total = 1 + (int) c->slots.size(); if (in < total) all = false;
            if (in > 0) names.add (c->name + (in < total ? " (parte)" : ""));
        }
        return all ? juce::String ("Todo") : names.isEmpty() ? U ("Vacía") : names.joinIntoString (", ");
    }
    void applyParams (const Scene& sc)
    {
        for (auto& cs : sc.chains) for (auto& c : chains) if (c->id == cs.id && ! c->safe)
            for (auto& ss : cs.slots) for (auto& s : c->slots)
                if (ss.on && s->id == ss.id && s->inst != nullptr && ! s->dead && ! s->safe)
                {
                    auto& ps = s->inst->getParameters();
                    if (ps.size() != (int) ss.params.size()) continue;     // plugin changed version: leave it alone
                    const auto code = guarded ([&] { for (int i = 0; i < ps.size(); ++i)
                        if (ps[i]->isAutomatable() && std::abs (ps[i]->getValue() - ss.params[(size_t) i]) > 1.0e-5f) ps[i]->setValue (ss.params[(size_t) i]); });
                    if (code != 0) s->fail (code);
                }
    }
    void apply (const Scene& sc)
    {
        applyParams (sc);
        for (auto& cs : sc.chains) for (auto& c : chains) if (c->id == cs.id && ! c->safe)
        {
            if (cs.mix) { c->gainDb = cs.gainDb; c->mute = cs.mute; }
            for (auto& ss : cs.slots) for (auto& s : c->slots) if (ss.on && s->id == ss.id && ! s->safe) s->bypass = ss.bypass;
        }
        lastApplied = sc; lastRecallMs = juce::Time::getMillisecondCounter(); recheck = true;
    }
    // Fires several scenes as one change, in order: with limited scenes, two can share the same moment.
    void recall (const std::vector<int>& list, const juce::String& why)
    {
        Scene sum; int last = -1;
        for (int i : list) if (i >= 0 && i < (int) scenes.size())
        {
            sum.merge (scenes[(size_t) i]); last = i;
            fired.erase (std::remove (fired.begin(), fired.end(), i), fired.end()); fired.push_back (i);
            logLine ("Escena " + juce::String (i + 1) + " \"" + scenes[(size_t) i].name + "\" por " + why + (why == "LTC" ? " en " + tcText (ltc.publishedKey) : juce::String()));
        }
        if (last < 0) return;
        apply (sum); currentScene = last;
        if (onSceneChanged) onSceneChanged();
    }
    void recall (int index, const juce::String& why) { recall (std::vector<int> { index }, why); }
    std::vector<int> fired;                                                 // order in which scenes were fired, for recovery

    // Message thread, every few ms: LTC and MIDI triggers.
    void poll()
    {
        std::vector<std::pair<juce::MidiMessage, juce::String>> msgs;
        { const juce::ScopedLock sl (midiLock); msgs.swap (midiQueue); }
        for (auto& [m, from] : msgs)
        {
            Scene t; if (! Scene::classify (m, t.midiType, t.midiCh, t.midiNum)) continue;
            lastMidi = t.midiText() + "   (" + from + ")"; ++midiCount;
            const bool wasLearning = learning; if (onMidi) onMidi (m);
            if (wasLearning) continue;
            std::vector<int> hit; for (int i = 0; i < (int) scenes.size(); ++i) if (scenes[(size_t) i].matches (m)) hit.push_back (i);
            if (! hit.empty()) recall (hit, "MIDI");
        }
        if (recheck && juce::Time::getMillisecondCounter() - lastRecallMs > 80)
        {
            recheck = false;     // some plugins move other parameters when a preset-like one changes
            applyParams (lastApplied);
        }
        if (! ltc.lockedFlag) return;
        const int key = ltc.publishedKey;
        if (! followTc || key < 0) { lastKey = -1; return; }
        if (key == lastKey) return;
        // Going forward, fire what lies between the last frame and this one. After a rewind, or when timecode first
        // arrives, fire everything up to now as one change: each chain ends where the show would have left it.
        const int from = key < lastKey ? -1 : lastKey; lastKey = key;
        std::vector<int> due;
        for (int i = 0; i < (int) scenes.size(); ++i) if (scenes[(size_t) i].tcOn && scenes[(size_t) i].tcKey <= key && scenes[(size_t) i].tcKey > from) due.push_back (i);
        if (due.empty()) return;
        std::stable_sort (due.begin(), due.end(), [this] (int a, int b) { return scenes[(size_t) a].tcKey < scenes[(size_t) b].tcKey; });
        recall (due, "LTC");
    }
    void resetTcTarget() { lastKey = -1; }
    bool learning = false;

    //== session ==
    std::unique_ptr<juce::XmlElement> toXml()
    {
        auto x = std::make_unique<juce::XmlElement> ("VIVORACK");
        x->setAttribute ("version", 1); x->setAttribute ("ltcInput", ltcInput.load()); x->setAttribute ("followTc", followTc);
        for (auto& c : chains)
        {
            auto* e = x->createNewChildElement ("CHAIN");
            e->setAttribute ("id", c->id); e->setAttribute ("name", c->name);
            e->setAttribute ("in", c->inCh.load()); e->setAttribute ("inStereo", c->inStereo.load());
            e->setAttribute ("out", c->outCh.load()); e->setAttribute ("outStereo", c->outStereo.load());
            e->setAttribute ("gain", c->gainDb.load()); e->setAttribute ("mute", c->mute.load()); e->setAttribute ("safe", c->safe.load());
            for (auto& s : c->slots)
            {
                if (s->inst != nullptr && ! s->dead)
                {
                    juce::MemoryBlock mb;
                    const auto code = guarded ([&] { s->inst->getStateInformation (mb); });
                    if (code != 0) s->fail (code); else s->savedState = mb.toBase64Encoding();
                }
                auto* p = e->createNewChildElement ("SLOT");
                p->setAttribute ("id", s->id); p->setAttribute ("bypass", s->bypass.load()); p->setAttribute ("safe", s->safe.load());
                p->addChildElement (s->desc.createXml().release());
                p->createNewChildElement ("STATE")->addTextElement (s->savedState);
            }
        }
        for (auto& sc : scenes)
        {
            auto* e = x->createNewChildElement ("SCENE");
            e->setAttribute ("name", sc.name); e->setAttribute ("tcOn", sc.tcOn); e->setAttribute ("tc", tcText (sc.tcKey));
            e->setAttribute ("midiType", sc.midiType); e->setAttribute ("midiCh", sc.midiCh); e->setAttribute ("midiNum", sc.midiNum);
            for (auto& cs : sc.chains)
            {
                auto* k = e->createNewChildElement ("C");
                k->setAttribute ("id", cs.id); k->setAttribute ("gain", cs.gainDb); k->setAttribute ("mute", cs.mute); k->setAttribute ("mix", cs.mix);
                for (auto& ss : cs.slots)
                {
                    auto* q = k->createNewChildElement ("S"); q->setAttribute ("id", ss.id); q->setAttribute ("bypass", ss.bypass); q->setAttribute ("on", ss.on);
                    q->setAttribute ("n", (int) ss.params.size());
                    q->setAttribute ("p", juce::MemoryBlock (ss.params.data(), ss.params.size() * sizeof (float)).toBase64Encoding());
                }
            }
        }
        return x;
    }
    void fromXml (const juce::XmlElement& x, bool loadPlugins)
    {
        chains.clear(); scenes.clear(); currentScene = -1; fired.clear(); lastApplied = {}; recheck = false; publish(); resetTcTarget();
        ltcInput = x.getIntAttribute ("ltcInput", -1); followTc = x.getBoolAttribute ("followTc", true);
        for (auto* e : x.getChildWithTagNameIterator ("CHAIN"))
        {
            auto c = std::make_shared<Chain>();
            c->id = e->getStringAttribute ("id"); c->name = e->getStringAttribute ("name");
            c->inCh = e->getIntAttribute ("in"); c->inStereo = e->getBoolAttribute ("inStereo");
            c->outCh = e->getIntAttribute ("out"); c->outStereo = e->getBoolAttribute ("outStereo");
            c->gainDb = (float) e->getDoubleAttribute ("gain"); c->mute = e->getBoolAttribute ("mute"); c->safe = e->getBoolAttribute ("safe");
            for (auto* p : e->getChildWithTagNameIterator ("SLOT"))
            {
                juce::PluginDescription d;
                if (auto* dx = p->getChildByName ("PLUGIN")) d.loadFromXml (*dx);
                auto state = p->getChildElementAllSubText ("STATE", {});
                SlotPtr s;
                if (loadPlugins) s = loadPlugin (d, c->isMono(), state);
                else { s = std::make_shared<Slot>(); s->desc = d; s->savedState = state; s->error = "No cargado"; }
                s->id = p->getStringAttribute ("id"); s->bypass = p->getBoolAttribute ("bypass"); s->safe = p->getBoolAttribute ("safe");
                c->slots.push_back (s);
            }
            chains.push_back (c);
        }
        for (auto* e : x.getChildWithTagNameIterator ("SCENE"))
        {
            Scene sc; sc.name = e->getStringAttribute ("name"); sc.tcOn = e->getBoolAttribute ("tcOn");
            sc.tcKey = juce::jmax (0, parseTc (e->getStringAttribute ("tc")));
            sc.midiType = e->getIntAttribute ("midiType"); sc.midiCh = e->getIntAttribute ("midiCh"); sc.midiNum = e->getIntAttribute ("midiNum");
            for (auto* k : e->getChildWithTagNameIterator ("C"))
            {
                ChainState cs { k->getStringAttribute ("id"), (float) k->getDoubleAttribute ("gain"), k->getBoolAttribute ("mute"), {}, k->getBoolAttribute ("mix", true) };
                for (auto* q : k->getChildWithTagNameIterator ("S"))
                {
                    SlotState ss; ss.id = q->getStringAttribute ("id"); ss.bypass = q->getBoolAttribute ("bypass"); ss.on = q->getBoolAttribute ("on", true);
                    juce::MemoryBlock mb; mb.fromBase64Encoding (q->getStringAttribute ("p"));
                    const auto n = juce::jmin ((size_t) juce::jmax (0, q->getIntAttribute ("n")), mb.getSize() / sizeof (float));
                    ss.params.resize (n); if (n > 0) std::memcpy (ss.params.data(), mb.getData(), n * sizeof (float));
                    cs.slots.push_back (std::move (ss));
                }
                sc.chains.push_back (std::move (cs));
            }
            scenes.push_back (std::move (sc));
        }
        publish(); dirty = false; overloads = 0;
    }
    // Written to a temporary file and then swapped in: a power cut never leaves half a session.
    bool save (const juce::File& f)
    {
        auto x = toXml(); juce::TemporaryFile t (f);
        if (! x->writeTo (t.getFile()) || juce::parseXML (t.getFile()) == nullptr) return false;
        if (f.existsAsFile()) f.copyFileTo (f.withFileExtension ("bak"));
        return t.overwriteTargetFileWithTemporary();
    }

    double sampleRate = 48000; int blockSize = 256;
    juce::StringArray midiNames;

private:
    std::atomic<Graph*> graph { nullptr }; std::atomic<uint32_t> epoch { 0 }; std::atomic<bool> running { false };
    RealtimePool pool; float rampStep = 0.002f;
    std::vector<std::unique_ptr<juce::MidiInput>> midiInputs; juce::MidiDeviceListConnection midiWatch;
    juce::CriticalSection midiLock; std::vector<std::pair<juce::MidiMessage, juce::String>> midiQueue;
    int lastKey = -1; Scene lastApplied; juce::uint32 lastRecallMs = 0; bool recheck = false;


    void handleIncomingMidiMessage (juce::MidiInput* in, const juce::MidiMessage& m) override
    {
        int t, c, n; if (! Scene::classify (m, t, c, n)) return;
        const juce::ScopedLock sl (midiLock); if (midiQueue.size() < 256) midiQueue.push_back ({ m, in != nullptr ? in->getName() : juce::String() });
    }

    void audioDeviceAboutToStart (juce::AudioIODevice* d) override
    {
        pool.start(); sampleRate = d->getCurrentSampleRate(); blockSize = juce::jlimit (1, 8192, d->getCurrentBufferSizeSamples());
       #if JUCE_MAC
        RealtimePool::setBlock (blockSize / sampleRate, d->getWorkgroup());
       #endif
        rampStep = (float) (1.0 / (0.010 * sampleRate));
        ltc.prepare (sampleRate);
        for (auto& c : chains) { c->curGain = 0; for (auto& s : c->slots) s->prepare (sampleRate, blockSize); }
        logLine ("Audio: " + d->getName() + "  " + juce::String (sampleRate) + " Hz  buffer " + juce::String (blockSize));
        logLine ("Procesador: " + juce::String (CpuLayout::get().totalCores) + " nucleos, " + juce::String (CpuLayout::get().fastCores) + " rapidos, " + juce::String (pool.numThreads()) + " hilos de audio" + (cushion ? ", con colchon" : ""));
        cushionOn = cushion; written = 0; rendered = 0;
        if (cushionOn)
        {
            const int ni = d->getActiveInputChannels().countNumberOfSetBits(), no = d->getActiveOutputChannels().countNumberOfSetBits();
            for (auto& q : ring) { q.in.setSize (juce::jmax (1, ni), blockSize); q.out.setSize (juce::jmax (1, no), blockSize); q.in.clear(); q.out.clear(); q.samples = blockSize; }
            renderThread = std::thread ([this] { renderLoop(); });
        }
        overloads = 0; load = 0; running = true;
    }
    void audioDeviceStopped() override { while (renderThread.joinable() && rendered.load() < written.load()) juce::Thread::sleep (1); stopRender(); running = false; ltc.lockedFlag = false; }
    void audioDeviceError (const juce::String& e) override { logLine ("Error de audio: " + e); }

    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int total,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        const auto t0 = juce::Time::getHighResolutionTicks();
        RealtimePool::prepareThread (0);
        for (int c = 0; c < numOut; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], total);
        const int li = ltcInput.load (std::memory_order_relaxed);
        if (li >= 0 && li < numIn && in[li] != nullptr) { juce::ScopedNoDenormals nd; ltc.process (in[li], total); }

        if (! cushionOn || total > blockSize) render (in, numIn, out, numOut, total);
        else
        {
            // Safety cushion: this block goes to the render thread and the previous one comes out.
            const auto w = written.load();
            auto& q = ring[w % ringSize]; q.samples = total;
            for (int c = 0; c < juce::jmin (numIn, q.in.getNumChannels()); ++c)
                if (in[c] != nullptr) q.in.copyFrom (c, 0, in[c], total); else q.in.clear (c, 0, total);
            written.store (w + 1); wake.signal();
            for (int spins = 0; rendered.load() < w; ++spins) RealtimePool::relax (spins);
            if (w > 0) { auto& p = ring[(w - 1) % ringSize]; for (int c = 0; c < juce::jmin (numOut, p.out.getNumChannels()); ++c) if (out[c] != nullptr) juce::FloatVectorOperations::copy (out[c], p.out.getReadPointer (c), juce::jmin (total, p.samples)); }
        }
        if (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * sampleRate > total) overloads.fetch_add (1);
    }

    void render (const float* const* in, int numIn, float* const* out, int numOut, int total)
    {
        const auto t0 = juce::Time::getHighResolutionTicks();
        juce::ScopedNoDenormals nd;
        if (auto* g = graph.load())
            for (int start = 0; start < total; start += blockSize)
            {
                const int n = juce::jmin (blockSize, total - start);
                Job job { this, g, in, numIn, start, n };
                pool.run ([] (void* j, int i) { auto& k = *static_cast<Job*> (j); juce::ScopedNoDenormals d; k.e->runChain (k.g->items[(size_t) i], k.in, k.numIn, k.start, k.n); }, &job, (int) g->items.size());
                for (auto& it : g->items) mixChain (*it.chain, out, numOut, start, n);
            }
        epoch.fetch_add (1);
        const float used = (float) (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * sampleRate / total);
        load.store (load.load (std::memory_order_relaxed) * 0.99f + used * 0.01f, std::memory_order_relaxed);
        if (used > peakLoad.load (std::memory_order_relaxed)) peakLoad.store (used, std::memory_order_relaxed);
    }
    void renderLoop()
    {
        RealtimePool::prepareThread (0); RealtimePool::MacThread mac;
        for (;;)
        {
            wake.wait(); if (quitRender) return;
            mac.update();
            while (rendered.load() < written.load())
            {
                auto& q = ring[rendered.load() % ringSize];
                for (int c = 0; c < q.out.getNumChannels(); ++c) juce::FloatVectorOperations::clear (q.out.getWritePointer (c), q.samples);
                render (q.in.getArrayOfReadPointers(), q.in.getNumChannels(), q.out.getArrayOfWritePointers(), q.out.getNumChannels(), q.samples);
                rendered.fetch_add (1);
            }
        }
    }
    void stopRender() { if (! renderThread.joinable()) return; quitRender = true; wake.signal(); renderThread.join(); quitRender = false; }

    static constexpr int ringSize = 4;
    struct Block { juce::AudioBuffer<float> in, out; int samples = 0; } ring[ringSize];
    std::atomic<uint32_t> written { 0 }, rendered { 0 }; std::atomic<bool> quitRender { false };
    RealtimePool::Event wake; std::thread renderThread; bool cushionOn = false;

    struct Job { Engine* e; Graph* g; const float* const* in; int numIn, start, n; };

    void runChain (Graph::Item& it, const float* const* in, int numIn, int start, int n)
    {
        auto& c = *it.chain;
        float* io[2] = { c.work.getWritePointer (0), c.work.getWritePointer (1) };
        const int a = c.inCh, b = a >= 0 && c.inStereo ? a + 1 : a;
        for (int k = 0; k < 2; ++k)
        {
            const int ch = k == 0 ? a : b;
            if (ch >= 0 && ch < numIn && in[ch] != nullptr) juce::FloatVectorOperations::copy (io[k], in[ch] + start, n);
            else juce::FloatVectorOperations::clear (io[k], n);
        }
        peak (c.inPeak, io, n);
        for (auto& s : it.slots) s->process (io, n, rampStep, sampleRate);

        const float target = c.mute ? 0.0f : juce::Decibels::decibelsToGain (c.gainDb.load(), -60.0f);
        const float coef = rampStep * 1.5f; float g = c.curGain;
        for (int i = 0; i < n; ++i) { g += coef * (target - g); io[0][i] *= g; io[1][i] *= g; }
        c.curGain = std::abs (g - target) < 1.0e-5f ? target : g;
        peak (c.outPeak, io, n);
    }
    static void mixChain (Chain& c, float* const* out, int numOut, int start, int n)
    {
        const float* io[2] = { c.work.getReadPointer (0), c.work.getReadPointer (1) };
        const int o = c.outCh;
        if (o < 0) return;
        if (c.outStereo) { for (int k = 0; k < 2; ++k) if (o + k < numOut && out[o + k] != nullptr) juce::FloatVectorOperations::add (out[o + k] + start, io[k], n); }
        else if (o < numOut && out[o] != nullptr) for (int i = 0; i < n; ++i) out[o][start + i] += 0.5f * (io[0][i] + io[1][i]);
    }
    static void peak (std::atomic<float>& p, float* const* io, int n)
    {
        float m = 0; for (int k = 0; k < 2; ++k) { auto r = juce::FloatVectorOperations::findMinAndMax (io[k], n); m = juce::jmax (m, -r.getStart(), r.getEnd()); }
        if (m > p.load (std::memory_order_relaxed)) p.store (m, std::memory_order_relaxed);
    }
};
