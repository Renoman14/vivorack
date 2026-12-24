#include "Engine.h"
#if JUCE_WINDOWS
 #include <windows.h>
#else
 #include "Watch.h"
 extern "C" void vr_install_guard();
#endif
#ifdef VR_FAKE_DEVICE
 #include "../tests/FakeDevice.h"
#endif
using namespace juce;
#if JUCE_WINDOWS
static constexpr bool isWindows = true;
#else
static constexpr bool isWindows = false;
#endif

namespace col { const Colour bg (0xff16181c), panel (0xff21242a), line (0xff343941), text (0xffe8eaed), dim (0xff9aa1ab),
                             on (0xff35c07a), warn (0xffffb02e), bad (0xffff5a4f), accent (0xff4c9dff); }

struct Look : LookAndFeel_V4
{
    Look()
    {
        setColour (ResizableWindow::backgroundColourId, col::bg);
        setColour (TextButton::buttonColourId, Colour (0xff2e333b)); setColour (TextButton::textColourOffId, col::text);
        setColour (TextButton::buttonOnColourId, col::accent); setColour (TextButton::textColourOnId, Colours::white);
        setColour (ComboBox::backgroundColourId, Colour (0xff2a2e35)); setColour (ComboBox::outlineColourId, col::line); setColour (ComboBox::textColourId, col::text);
        setColour (PopupMenu::backgroundColourId, Colour (0xff2a2e35)); setColour (PopupMenu::textColourId, col::text);
        setColour (PopupMenu::highlightedBackgroundColourId, col::accent);
        setColour (Label::textColourId, col::text); setColour (TextEditor::backgroundColourId, Colour (0xff2a2e35));
        setColour (TextEditor::textColourId, col::text); setColour (TextEditor::outlineColourId, col::line);
        setColour (ListBox::backgroundColourId, col::panel); setColour (Slider::thumbColourId, col::text); setColour (Slider::trackColourId, col::accent);
        setColour (Slider::backgroundColourId, col::line); setColour (Slider::textBoxTextColourId, col::text); setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
        setColour (AlertWindow::backgroundColourId, col::panel); setColour (AlertWindow::textColourId, col::text); setColour (AlertWindow::outlineColourId, col::line);
        setColour (ToggleButton::textColourId, col::text); setColour (ToggleButton::tickColourId, col::on);
    }
};

static void message (const String& title, const String& text) { AlertWindow::showMessageBoxAsync (MessageBoxIconType::NoIcon, title, text, "OK"); }
static void ask (const String& title, const String& text, std::function<void()> yes)
{
    AlertWindow::showOkCancelBox (MessageBoxIconType::QuestionIcon, title, text, U ("Sí"), "Cancelar", nullptr,
                                  ModalCallbackFunction::create ([yes] (int r) { if (r == 1) yes(); }));
}

//==============================================================================
struct PluginWindow : DocumentWindow
{
    SlotPtr slot; std::function<void (PluginWindow*)> closed;
    PluginWindow (SlotPtr s, AudioProcessorEditor* ed) : DocumentWindow (s->desc.name, col::panel, DocumentWindow::closeButton | DocumentWindow::minimiseButton), slot (s)
    {
        setUsingNativeTitleBar (true); setContentOwned (ed, true); setResizable (ed->isResizable(), false);
        centreWithSize (getWidth(), getHeight()); setTopLeftPosition (jmax (10, getX()), jmax (40, getY())); setAlwaysOnTop (true); setVisible (true); toFront (true);
    }
    ~PluginWindow() override
    {
        if (slot->dead) { if (auto* c = getContentComponent()) c->setVisible (false); }
        clearContentComponent();
    }
    void closeButtonPressed() override { closed (this); }
};

//==============================================================================
struct Meter : Component
{
    float v = 0;
    void push (std::atomic<float>& p) { const float n = p.exchange (0.0f); const float nv = jmax (n, v * 0.82f); if (std::abs (nv - v) > 1.0e-4f) { v = nv; repaint(); } }
    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat(); g.setColour (Colour (0xff101215)); g.fillRoundedRectangle (r, 2);
        const float db = Decibels::gainToDecibels (v, -60.0f), k = jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
        g.setColour (db > -1.0f ? col::bad : db > -9.0f ? col::warn : col::on); g.fillRoundedRectangle (r.removeFromBottom (r.getHeight() * k), 2);
    }
};

struct SlotView : Component
{
    SlotPtr slot; std::function<void()> open, menu, toggled; std::function<bool()> chainSafe; String shown;
    SlotView (SlotPtr s) : slot (s) { setMouseCursor (MouseCursor::PointingHandCursor); }
    String status() const
    {
        if (slot->dead)            return U ("FALLÓ");
        if (slot->inst == nullptr) return slot->error;
        if (slot->bypass)          return "BYPASS";
        return slot->badAudio ? U ("Señal inválida") : "ACTIVO  " + String (roundToInt (slot->load * 100)) + "%";
    }
    void refresh() { auto s = status() + String ((int) slot->safe) + String ((int) chainSafe()); if (s != shown) { shown = s; repaint(); } }
    juce::Rectangle<int> foot() const { return getLocalBounds().removeFromBottom (26); }
    juce::Rectangle<int> safeTag() const { return foot().withTrimmedRight (28).removeFromRight (36).withSizeKeepingCentre (36, 15); }
    void paint (Graphics& g) override
    {
        const bool err = slot->dead || slot->inst == nullptr; auto r = getLocalBounds().toFloat().reduced (1);
        g.setColour (Colour (0xff2e333b)); g.fillRoundedRectangle (r, 5);
        g.setColour (err ? col::bad : slot->bypass ? col::warn : col::on); g.drawRoundedRectangle (r, 5, 1.5f);
        g.setFont (11.0f); g.drawFittedText (status(), foot().withTrimmedRight (66).reduced (7, 2), Justification::centredLeft, 1);
        auto tag = safeTag().toFloat(); const bool sf = slot->safe || chainSafe();
        g.setColour (sf ? col::accent.withAlpha (slot->safe ? 1.0f : 0.5f) : col::line); if (sf) g.fillRoundedRectangle (tag, 3); else g.drawRoundedRectangle (tag, 3, 1);
        g.setColour (sf ? Colours::white : col::dim); g.setFont (Font (10.0f, Font::bold)); g.drawText ("SAFE", tag, Justification::centred);
        g.setColour (col::dim); g.setFont (16.0f); g.drawText ("...", foot().removeFromRight (26).translated (0, -4), Justification::centred);
        g.setColour (col::text); g.setFont (Font (14.0f, Font::bold)); g.drawFittedText (slot->desc.name, getLocalBounds().withTrimmedBottom (26).reduced (7, 3), Justification::centredLeft, 2);
    }
    void mouseUp (const MouseEvent& e) override
    {
        if (! getLocalBounds().contains (e.getPosition())) return;
        if (e.mods.isPopupMenu() || foot().removeFromRight (28).contains (e.getPosition())) menu();
        else if (safeTag().expanded (2, 5).contains (e.getPosition())) { slot->safe = ! slot->safe; toggled(); repaint(); }
        else if (foot().contains (e.getPosition())) { slot->bypass = ! slot->bypass; toggled(); repaint(); }
        else open();
    }
};

//==============================================================================
struct UiHost
{
    virtual ~UiHost() = default;
    virtual void rebuild() = 0; virtual void openEditor (SlotPtr) = 0; virtual void closeEditor (SlotPtr) = 0; virtual bool isShow() const = 0;
};

static void fillChannels (ComboBox& b, const StringArray& names, bool stereo, int selected)
{
    b.clear (dontSendNotification); b.addItem ("Ninguna", 1);
    const int count = jmax (names.size(), selected + (stereo ? 2 : 1));
    for (int i = 0; i + (stereo ? 1 : 0) < count; ++i)
        b.addItem (stereo ? String (i + 1) + "-" + String (i + 2) : String (i + 1) + (i < names.size() ? "  " + names[i] : String()), i + 2);
    b.setSelectedId (selected + 2, dontSendNotification);
}

static String usedText (int n) { return n == 0 ? String() : U ("\n\nTambién se quitará de ") + String (n) + (n == 1 ? " escena." : " escenas."); }

struct ChainView : Component
{
    Engine& eng; UiHost& host; ChainPtr c;
    Label name; ComboBox in, out; TextButton inSt, outSt, add { "+ Plugin" }, mute { "MUTE" }, safe { "SAFE" }, del { "X" }; Slider gain; Meter mi, mo;
    OwnedArray<SlotView> slots; Viewport vp; Component strip;

    ChainView (Engine& e, UiHost& h, ChainPtr ch) : eng (e), host (h), c (ch)
    {
        for (Component* x : std::initializer_list<Component*> { &name, &in, &out, &inSt, &outSt, &mute, &safe, &del, &gain, &mi, &mo, &vp }) addAndMakeVisible (x);
        const bool lock = host.isShow();
        name.setText (c->name, dontSendNotification); name.setEditable (! lock); name.setFont (Font (15.0f, Font::bold));
        name.onTextChange = [this] { c->name = name.getText(); eng.dirty = true; };
        setIo();
        for (auto* b : { &in, &out }) { b->setEnabled (! lock); }
        in.onChange  = [this] { c->inCh  = in.getSelectedId() - 2;  eng.dirty = true; };
        out.onChange = [this] { c->outCh = out.getSelectedId() - 2; eng.dirty = true; };
        inSt.setEnabled (! lock); outSt.setEnabled (! lock);
        inSt.onClick  = [this] { c->inStereo  = ! c->inStereo;  eng.updateFormat (*c); eng.dirty = true; setIo(); };
        outSt.onClick = [this] { c->outStereo = ! c->outStereo; eng.updateFormat (*c); eng.dirty = true; setIo(); };
        mute.setColour (TextButton::buttonOnColourId, col::bad); mute.onClick = [this] { c->mute = ! c->mute; eng.dirty = true; tick(); };
        safe.setColour (TextButton::buttonOnColourId, col::accent); safe.onClick = [this] { c->safe = ! c->safe; eng.dirty = true; tick(); };
        gain.setRange (-60, 12, 0.1); gain.setSkewFactorFromMidPoint (-12); gain.setTextValueSuffix (" dB"); gain.setSliderStyle (Slider::LinearHorizontal);
        gain.setTextBoxStyle (Slider::TextBoxRight, false, 62, 20); gain.setDoubleClickReturnValue (true, 0); gain.setScrollWheelEnabled (false);
        gain.setValue (c->gainDb, dontSendNotification); gain.onValueChange = [this] { c->gainDb = (float) gain.getValue(); eng.dirty = true; };
        del.setVisible (! lock);
        del.onClick = [this] { ask ("Eliminar cadena", U ("¿Eliminar \"") + c->name + "\"?" + usedText (eng.scenesUsing (*c, nullptr)), [&e = eng, &h = host, ch = c]
        {
            for (auto& s : ch->slots) h.closeEditor (s);
            e.removeChain (ch); h.rebuild();
        }); };
        for (int i = 0; i < (int) c->slots.size(); ++i)
        {
            auto* v = slots.add (new SlotView (c->slots[(size_t) i])); strip.addAndMakeVisible (v);
            v->open = [this, i] { host.openEditor (c->slots[(size_t) i]); };
            v->toggled = [this] { eng.dirty = true; };
            v->chainSafe = [this] { return c->safe.load(); };
            v->menu = [this, i] { slotMenu (i); };
        }
        strip.addAndMakeVisible (add); add.setVisible (! lock); add.onClick = [this] { pluginMenu(); };
        vp.setViewedComponent (&strip, false); vp.setScrollBarsShown (false, true); vp.setScrollBarThickness (8);
    }
    void setIo()
    {
        auto* d = eng.devices.getCurrentAudioDevice();
        fillChannels (in,  d ? d->getInputChannelNames()  : StringArray(), c->inStereo,  c->inCh);
        fillChannels (out, d ? d->getOutputChannelNames() : StringArray(), c->outStereo, c->outCh);
        inSt.setButtonText (c->inStereo ? U ("Estéreo") : String ("Mono")); outSt.setButtonText (c->outStereo ? U ("Estéreo") : String ("Mono"));
    }
    void slotMenu (int i)
    {
        PopupMenu m; const bool lock = host.isShow(); auto s = c->slots[(size_t) i];
        m.addItem (1, "Abrir", s->inst != nullptr && ! s->dead); m.addItem (2, s->bypass ? "Activar" : "Bypass");
        m.addItem (7, "Safe: las escenas no lo tocan", true, s->safe); m.addItem (6, "Recargar plugin", s->dead || s->inst == nullptr);
        m.addSeparator();
        m.addItem (3, "Mover a la izquierda", ! lock && i > 0); m.addItem (4, "Mover a la derecha", ! lock && i + 1 < (int) c->slots.size()); m.addItem (5, "Quitar", ! lock);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (slots[i]), [&e = eng, &h = host, ch = c, s] (int r)
        {
            const auto it = std::find (ch->slots.begin(), ch->slots.end(), s); if (r == 0 || it == ch->slots.end()) return;
            const int k = (int) (it - ch->slots.begin());
            if (r == 1) h.openEditor (s);
            if (r == 2) { s->bypass = ! s->bypass; e.dirty = true; }
            if (r == 3) e.moveSlot (*ch, k, k - 1);
            if (r == 4) e.moveSlot (*ch, k, k + 1);
            if (r == 7) { s->safe = ! s->safe; e.dirty = true; }
            if (r == 5)
            {
                auto go = [&e, &h, ch, s] { const auto at = std::find (ch->slots.begin(), ch->slots.end(), s); if (at == ch->slots.end()) return; h.closeEditor (s); e.removeSlot (*ch, (int) (at - ch->slots.begin())); h.rebuild(); };
                const int n = e.scenesUsing (*ch, s.get()); if (n == 0) go(); else ask ("Quitar plugin", U ("¿Quitar \"") + s->desc.name + "\"?" + usedText (n), go);
                return;
            }
            if (r == 6) { h.closeEditor (s); e.reloadSlot (*ch, k); }
            h.rebuild();
        });
    }
    void pluginMenu()
    {
        if (eng.known.getNumTypes() == 0) { message ("Plugins", U ("Todavía no hay plugins. Pulsa \"Buscar plugins\" arriba.")); return; }
        PopupMenu m; auto types = eng.known.getTypes();
        KnownPluginList::addToMenu (m, types, KnownPluginList::sortByManufacturer);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (add), [&e = eng, &h = host, ch = c, types] (int r)
        {
            const int idx = KnownPluginList::getIndexChosenByMenu (types, r); if (idx < 0) return;
            MouseCursor::showWaitCursor(); e.insertPlugin (*ch, types[idx]); MouseCursor::hideWaitCursor(); h.rebuild();
        });
    }
    void tick()
    {
        mi.push (c->inPeak); mo.push (c->outPeak); mute.setToggleState (c->mute, dontSendNotification); safe.setToggleState (c->safe, dontSendNotification);
        if (! gain.isMouseButtonDown() && std::abs (gain.getValue() - c->gainDb) > 0.04) gain.setValue (c->gainDb, dontSendNotification);
        for (auto* s : slots) s->refresh();
    }
    void paint (Graphics& g) override { g.setColour (col::panel); g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0, 3), 6); }
    void resized() override
    {
        auto r = getLocalBounds().reduced (10, 11);
        auto l = r.removeFromLeft (170); name.setBounds (l.removeFromTop (26)); l.removeFromTop (6);
        auto row = l.removeFromTop (28); inSt.setBounds (row.removeFromRight (66)); row.removeFromRight (4); in.setBounds (row);
        r.removeFromLeft (8); mi.setBounds (r.removeFromLeft (9)); r.removeFromLeft (8);
        auto q = r.removeFromRight (190); del.setBounds (q.removeFromTop (26).removeFromRight (30));
        mute.setBounds (del.getX() - 66, del.getY(), 62, 26); safe.setBounds (mute.getX() - 66, del.getY(), 62, 26); q.removeFromTop (6);
        row = q.removeFromTop (28); outSt.setBounds (row.removeFromRight (66)); row.removeFromRight (4); out.setBounds (row); gain.setBounds (q.removeFromBottom (24));
        r.removeFromRight (8); mo.setBounds (r.removeFromRight (9)); r.removeFromRight (8);
        vp.setBounds (r); int x = 0; const int h = r.getHeight() - 9;
        for (auto* s : slots) { s->setBounds (x, 0, 142, h); x += 148; }
        add.setBounds (x, 0, 84, h); strip.setSize (x + (add.isVisible() ? 86 : 0), h);
    }
};

//==============================================================================
struct AudioPanel : Component
{
    Engine& eng; std::function<void()> changed; ComboBox dev, rate, buf; Label l1, l2, l3, info; TextButton panel { "Panel del driver" }; ToggleButton cush { U ("Colchón de seguridad (+1 buffer de latencia)") };
    AudioPanel (Engine& e, std::function<void()> ch) : eng (e), changed (ch)
    {
        l1.setText (isWindows ? "Interfaz ASIO" : "Interfaz", dontSendNotification); l2.setText ("Frecuencia", dontSendNotification); l3.setText ("Buffer", dontSendNotification);
        for (Component* x : std::initializer_list<Component*> { &dev, &rate, &buf, &l1, &l2, &l3, &info, &panel, &cush }) addAndMakeVisible (x);
        info.setColour (Label::textColourId, col::dim); info.setJustificationType (Justification::topLeft);
        for (auto* t : eng.devices.getAvailableDeviceTypes()) { t->scanForDevices(); for (bool in : { false, true }) for (auto& n : t->getDeviceNames (in)) names.addIfNotAlreadyThere (n); }
        dev.addItemList (names, 1); dev.setTextWhenNoChoicesAvailable (isWindows ? U ("No hay drivers ASIO instalados") : String ("No hay interfaces de audio")); dev.setTextWhenNothingSelected ("Elige tu interfaz");
        dev.onChange  = [this] { apply (0, 0); };
        rate.onChange = [this] { apply (rate.getText().getDoubleValue(), buf.getText().getIntValue()); };
        buf.onChange  = [this] { apply (rate.getText().getDoubleValue(), buf.getText().getIntValue()); };
        panel.onClick = [this] { if (auto* d = eng.devices.getCurrentAudioDevice()) d->showControlPanel(); };
        cush.setToggleState (eng.cushion, dontSendNotification); cush.onClick = [this] { eng.setCushion (cush.getToggleState()); refresh(); changed(); };
        setSize (460, 320); refresh();
    }
    StringArray names;
    void apply (double sr, int block) { eng.openDevice (dev.getText(), sr, block); refresh(); changed(); }
    void refresh()
    {
        auto* d = eng.devices.getCurrentAudioDevice(); rate.clear (dontSendNotification); buf.clear (dontSendNotification);
        panel.setEnabled (d != nullptr);
        if (d == nullptr) { info.setText (eng.audioError, dontSendNotification); return; }
        dev.setSelectedItemIndex (names.indexOf (d->getName()), dontSendNotification); int i = 1;
        for (auto r : d->getAvailableSampleRates()) { rate.addItem (String (r, 0), i); if (std::abs (r - d->getCurrentSampleRate()) < 1) rate.setSelectedId (i, dontSendNotification); ++i; }
        i = 1; for (auto b : d->getAvailableBufferSizes()) { buf.addItem (String (b), i); if (b == d->getCurrentBufferSizeSamples()) buf.setSelectedId (i, dontSendNotification); ++i; }
        const int lat = d->getInputLatencyInSamples() + d->getOutputLatencyInSamples() + (eng.cushion ? d->getCurrentBufferSizeSamples() : 0);
        info.setText ((eng.audioError.isNotEmpty() ? eng.audioError + "\n" : String()) + String (d->getInputChannelNames().size()) + " entradas, " + String (d->getOutputChannelNames().size())
                      + " salidas\nLatencia total: " + String (1000.0 * lat / jmax (1.0, d->getCurrentSampleRate()), 1) + " ms (sin contar plugins)\n" + U ("Núcleos para audio: ") + String (eng.audioThreads()) + "\nMIDI: "
                      + (eng.midiNames.isEmpty() ? String ("sin entradas") : eng.midiNames.joinIntoString (", ")), dontSendNotification);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16); auto row = [&] (Label& l, Component& c) { auto a = r.removeFromTop (30); l.setBounds (a.removeFromLeft (110)); c.setBounds (a); r.removeFromTop (8); };
        row (l1, dev); row (l2, rate); row (l3, buf); panel.setBounds (r.removeFromTop (30).withTrimmedLeft (110)); r.removeFromTop (6); cush.setBounds (r.removeFromTop (28)); r.removeFromTop (8); info.setBounds (r);
    }
};

//==============================================================================
struct MidiPanel : Component, private Timer
{
    Engine& eng; OwnedArray<ToggleButton> ports; Label help, last, none; TextButton again { "Actualizar lista" }; int version = -1, count = 0; float glow = 0;
    MidiPanel (Engine& e) : eng (e), count (e.midiCount)
    {
        for (Component* c : std::initializer_list<Component*> { &help, &last, &none, &again }) addAndMakeVisible (c);
        help.setText (U ("Marca las entradas que pueden disparar escenas. La nota, CC o programa se elige en cada escena."), dontSendNotification); help.setColour (Label::textColourId, col::dim); help.setMinimumHorizontalScale (1.0f);
        none.setText (U ("Windows no muestra ninguna entrada MIDI. Conecta el equipo o instala su driver y pulsa \"Actualizar lista\"."), dontSendNotification); none.setColour (Label::textColourId, col::warn);
        again.onClick = [this] { eng.refreshMidi(); }; setSize (480, 330); startTimerHz (20); timerCallback();
    }
    void timerCallback() override
    {
        if (version != eng.midiListVersion)
        {
            version = eng.midiListVersion; ports.clear();
            for (auto& p : eng.midiPorts)
            {
                auto* b = ports.add (new ToggleButton (p.name + (p.enabled && ! p.open ? U ("   (no se pudo abrir: quizá la usa otro programa)") : String()))); addAndMakeVisible (b);
                b->setToggleState (p.enabled, dontSendNotification); if (p.enabled && ! p.open) b->setColour (ToggleButton::textColourId, col::warn);
                b->onClick = [this, b, n = p.name] { const bool on = b->getToggleState(); MessageManager::callAsync ([&e = eng, n, on] { e.enableMidi (n, on); }); };
            }
            none.setVisible (ports.isEmpty()); resized();
        }
        if (count != eng.midiCount) { count = eng.midiCount; glow = 1; } else glow *= 0.9f;
        last.setText (U ("Último mensaje:  ") + (eng.lastMidi.isEmpty() ? U ("nada todavía") : eng.lastMidi), dontSendNotification);
        last.setColour (Label::textColourId, col::text.interpolatedWith (col::on, glow));
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16); help.setBounds (r.removeFromTop (40)); r.removeFromTop (6);
        auto b = r.removeFromBottom (30); again.setBounds (b.removeFromRight (150)); r.removeFromBottom (8); last.setBounds (r.removeFromBottom (28)); none.setBounds (r.withHeight (44));
        const int h = jmin (28, r.getHeight() / jmax (1, ports.size())); for (auto* p : ports) p->setBounds (r.removeFromTop (h));
    }
};

// Which chains and plugins a scene changes.
struct ScopePanel : Component
{
    Engine& eng; int scene; std::function<void()> changed; Viewport vp; Component list; TextButton all { "Incluir todo" }, none { "Quitar todo" }; Label help;
    struct Row { ToggleButton* b; ChainPtr c; SlotPtr s; int kind; }; std::vector<Row> rows; OwnedArray<ToggleButton> buttons;
    ScopePanel (Engine& e, int i, std::function<void()> ch) : eng (e), scene (i), changed (ch)
    {
        for (Component* c : std::initializer_list<Component*> { &vp, &all, &none, &help }) addAndMakeVisible (c);
        help.setText (U ("La escena solo cambia lo que está marcado. Lo demás se queda como esté."), dontSendNotification); help.setColour (Label::textColourId, col::dim); help.setMinimumHorizontalScale (1.0f);
        int y = 0; auto add = [&] (const String& t, ChainPtr c, SlotPtr s, int kind)
        {
            auto* b = buttons.add (new ToggleButton (t)); list.addAndMakeVisible (b); b->setBounds (kind == 0 ? 0 : 28, y, 380, 26); y += 26; rows.push_back ({ b, c, s, kind });
            b->onClick = [this, b, c, s, kind] { const bool on = b->getToggleState(); if (kind != 2) eng.include (sc(), *c, nullptr, on); if (kind == 0) for (auto& x : c->slots) eng.include (sc(), *c, x.get(), on); if (kind == 2) eng.include (sc(), *c, s.get(), on); refresh(); };
        };
        for (auto& c : eng.chains) { add (c->name, c, nullptr, 0); add ("Ganancia y mute", c, nullptr, 1); for (auto& s : c->slots) add (s->desc.name, c, s, 2); y += 8; }
        list.setSize (420, y); vp.setViewedComponent (&list, false); vp.setScrollBarsShown (true, false);
        all.onClick = [this] { set (true); }; none.onClick = [this] { set (false); };
        setSize (470, 460); refresh();
    }
    Scene& sc() { return eng.scenes[(size_t) scene]; }
    void set (bool on) { for (auto& c : eng.chains) { eng.include (sc(), *c, nullptr, on); for (auto& s : c->slots) eng.include (sc(), *c, s.get(), on); } refresh(); }
    void refresh()
    {
        for (auto& r : rows)
        {
            bool on = eng.includes (sc(), *r.c, r.s.get()); if (r.kind == 0) for (auto& s : r.c->slots) on = on && eng.includes (sc(), *r.c, s.get());
            r.b->setToggleState (on, dontSendNotification);
        }
        changed();
    }
    void resized() override { auto r = getLocalBounds().reduced (16); help.setBounds (r.removeFromTop (38)); r.removeFromTop (4); auto b = r.removeFromBottom (30); all.setBounds (b.removeFromLeft (150)); b.removeFromLeft (8); none.setBounds (b.removeFromLeft (150)); r.removeFromBottom (8); vp.setBounds (r); }
};

//==============================================================================
// Each file is examined by a separate process: a plugin that crashes or hangs while being scanned cannot affect the show program.
struct Scanner : ThreadWithProgressWindow
{
    static String shortName (const String& f) { return f.startsWith ("AudioUnit") ? f.fromLastOccurrenceOf ("/", false, false) : File::createFileWithoutCheckingPath (f).getFileName(); }
    Engine& eng; std::function<void (String)> finished; StringArray failed; int found = 0; std::vector<PluginDescription> results;
    Scanner (Engine& e, std::function<void (String)> f) : ThreadWithProgressWindow ("Buscando plugins", true, true, 3000, "Cancelar"), eng (e), finished (f) {}
    void run() override
    {
        VST3PluginFormat fmt; std::function<AudioPluginFormat& (const String&)> formatFor = [&] (const String&) -> AudioPluginFormat& { return fmt; }; auto files = fmt.searchPathsForPlugins (fmt.getDefaultLocationsToSearch(), true, false);
       #if JUCE_MAC && JUCE_PLUGINHOST_AU
        AudioUnitPluginFormat au; files.addArray (au.searchPathsForPlugins ({}, true, false));
        formatFor = [&] (const String& f) -> AudioPluginFormat& { if (au.fileMightContainThisPluginType (f)) return au; return fmt; };
       #endif
        const auto exe = File::getSpecialLocation (File::currentExecutableFile);
        for (int i = 0; i < files.size() && ! threadShouldExit(); ++i)
        {
            setProgress ((double) i / jmax (1, files.size())); setStatusMessage (shortName (files[i]));
            if (eng.known.getTypeForFile (files[i]) != nullptr && eng.known.isListingUpToDate (files[i], formatFor (files[i]))) continue;
            const auto tmp = File::createTempFile (".xml"); ChildProcess cp; bool ok = false;
            if (cp.start (StringArray { exe.getFullPathName(), "--scan", files[i], tmp.getFullPathName() }, 0))
            {
                for (int t = 0; t < 1800 && ! threadShouldExit(); ++t) if (cp.waitForProcessToFinish (100)) break;
                if (cp.isRunning()) cp.kill();
                if (auto x = parseXML (tmp)) { ok = true; for (auto* e : x->getChildIterator()) { PluginDescription d; if (d.loadFromXml (*e)) { results.push_back (d); ++found; } } }
            }
            tmp.deleteFile(); if (! ok && ! threadShouldExit()) failed.add (shortName (files[i]));
        }
    }
    void threadComplete (bool) override
    {
        for (auto& d : results) eng.known.addType (d);
        if (auto x = eng.known.createXml()) x->writeTo (dataDir().getChildFile ("plugins.xml"));
        auto text = String (eng.known.getNumTypes()) + " plugins disponibles, " + String (found) + " nuevos.";
        if (! failed.isEmpty()) text << U ("\n\nNo se pudieron abrir y quedaron fuera:\n") << failed.joinIntoString ("\n");
        logLine (text); auto f = finished; delete this; f (text);
    }
};

//==============================================================================
struct MainView : Component, UiHost, private ListBoxModel, private Timer
{
    Engine eng; File session; bool show = false; std::vector<std::unique_ptr<PluginWindow>> windows; std::unique_ptr<FileChooser> chooser;
    TextButton bAudio { "Audio" }, bMidi { "MIDI" }, bScan { "Buscar plugins" }, bOpen { "Abrir" }, bSave { "Guardar" }, bSaveAs { "Guardar como" }, bShow { "MODO SHOW" }, bAdd { "+ Cadena" };
    TextButton sNew { "Nueva escena" }, sUpd { "Actualizar" }, sDel { "Eliminar" }, sTake { "Tomar LTC actual" }, sLearn { "Aprender MIDI" }, sScope { "Alcance..." };
    ToggleButton follow { "Seguir timecode" }, tcOn { "Disparar por LTC" }; Label tc, tcInfo, stats, lName, lTc, lMidi, lLtc; TextEditor eName, eTc; ComboBox ltcIn, mType, mCh; TextEditor mNum;
    ListBox list { {}, this }; Viewport vp; Component holder; OwnedArray<ChainView> views; int slow = 0; bool learn = false; Meter ltcMeter; uint32 lastAuto = 0;
    std::atomic<float> ltcPeak { 0 }; float shownPeak = 0; int lastOver = 0;
    void mouseDown (const MouseEvent& e) override { if (e.originalComponent == &stats) { eng.overloads = 0; shownPeak = 0; } }

    struct Fast : Timer { std::function<void()> f; void timerCallback() override { f(); } } fast;

    MainView (bool recover, bool safe)
    {
        for (Component* c : std::initializer_list<Component*> { &bAudio, &bMidi, &mType, &mCh, &mNum, &bScan, &bOpen, &bSave, &bSaveAs, &bShow, &bAdd, &sNew, &sUpd, &sDel, &sTake, &sLearn, &sScope, &follow, &tcOn,
                                                                &tc, &tcInfo, &stats, &lName, &lTc, &lMidi, &lLtc, &eName, &eTc, &ltcIn, &list, &vp, &ltcMeter }) addAndMakeVisible (c);
        stats.addMouseListener (this, false); stats.setFont (Font (13.5f));
        lName.setText ("Nombre", dontSendNotification); lTc.setText ("LTC", dontSendNotification); lLtc.setText ("Entrada LTC", dontSendNotification);
        tc.setFont (Font (Font::getDefaultMonospacedFontName(), 34.0f, Font::bold)); tc.setJustificationType (Justification::centred);
        tcInfo.setColour (Label::textColourId, col::dim); stats.setColour (Label::textColourId, col::dim); stats.setJustificationType (Justification::centredRight);
        eTc.setInputRestrictions (11, "0123456789:;."); eTc.setSelectAllWhenFocused (true);
        vp.setViewedComponent (&holder, false); vp.setScrollBarsShown (true, false); holder.addAndMakeVisible (bAdd); list.setRowHeight (68);
        lMidi.setText ("MIDI", dontSendNotification); mType.addItemList ({ "Ninguno", "Nota", "CC", "Programa" }, 1); mCh.addItem ("Todos", 1); for (int i = 1; i <= 16; ++i) mCh.addItem ("Canal " + String (i), i + 1);
        mNum.setInputRestrictions (3, "0123456789"); mNum.setSelectAllWhenFocused (true);
        auto setMidi = [this] { if (auto* s = sel()) { const int t = mType.getSelectedId() - 1, c = mCh.getSelectedId() - 1, n = jlimit (0, 127, mNum.getText().getIntValue()); if (t != s->midiType || c != s->midiCh || n != s->midiNum) { s->midiType = t; s->midiCh = c; s->midiNum = n; changedScene(); } } };
        mType.onChange = setMidi; mCh.onChange = setMidi; mNum.onReturnKey = setMidi; mNum.onFocusLost = setMidi;
        bShow.setColour (TextButton::buttonOnColourId, col::bad);

        bAudio.onClick  = [this] { DialogWindow::LaunchOptions o; o.content.setOwned (new AudioPanel (eng, [this] { rebuild(); })); o.dialogTitle = "Audio"; o.dialogBackgroundColour = col::panel;
                                   o.componentToCentreAround = this; o.resizable = false; o.useNativeTitleBar = true; o.launchAsync(); };
        bMidi.onClick   = [this] { openPanel (new MidiPanel (eng), "MIDI"); };
        sScope.onClick  = [this] { if (sel() != nullptr) openPanel (new ScopePanel (eng, list.getSelectedRow(), [this] { list.repaint(); }), "Alcance: " + sel()->name); };
        bScan.onClick   = [this] { (new Scanner (eng, [] (String t) { message ("Plugins", t); }))->launchThread(); };
        bAdd.onClick    = [this] { auto c = std::make_shared<Chain>(); c->name = "Cadena " + String (eng.chains.size() + 1); eng.chains.push_back (c); eng.dirty = true; eng.publish(); rebuild(); };
        bSave.onClick   = [this] { if (session == File()) bSaveAs.onClick(); else saveTo (session); };
        bSaveAs.onClick = [this] { chooser = std::make_unique<FileChooser> (U ("Guardar sesión"), docs().getChildFile ("Show.vivorack"), "*.vivorack");
                                   chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting, [this] (const FileChooser& f) { if (f.getResult() != File()) saveTo (f.getResult().withFileExtension ("vivorack")); }); };
        bOpen.onClick   = [this] { chooser = std::make_unique<FileChooser> (U ("Abrir sesión"), docs(), "*.vivorack");
                                   chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this] (const FileChooser& f) { if (f.getResult().existsAsFile()) load (f.getResult(), true); }); };
        bShow.onClick   = [this] { show = ! show; autosave (true); logLine (show ? "Modo show ON" : "Modo show OFF"); rebuild(); };
        follow.onClick  = [this] { eng.followTc = follow.getToggleState(); eng.resetTcTarget(); eng.dirty = true; };
        ltcIn.onChange  = [this] { eng.ltcInput = ltcIn.getSelectedId() - 2; eng.ltc.lockedFlag = false; eng.resetTcTarget(); eng.dirty = true; };
        sNew.onClick    = [this] { Scene s; s.name = "Escena " + String (eng.scenes.size() + 1); eng.capture (s); eng.scenes.push_back (s); eng.currentScene = (int) eng.scenes.size() - 1; list.updateContent(); list.selectRow (eng.currentScene); };
        sUpd.onClick    = [this] { if (auto* s = sel()) { eng.capture (*s); logLine ("Escena actualizada: " + s->name); list.repaint(); } };
        sDel.onClick    = [this] { if (auto* s = sel()) { const int i = list.getSelectedRow(); ask ("Eliminar escena", U ("¿Eliminar \"") + s->name + "\"?", [this, i]
                                   { eng.scenes.erase (eng.scenes.begin() + i); eng.currentScene = -1; eng.fired.clear(); eng.dirty = true; list.updateContent(); list.deselectAllRows(); fillEditor(); }); } };
        sTake.onClick   = [this] { if (auto* s = sel()) { const int k = eng.ltc.publishedKey; if (k >= 0) { s->tcKey = k; s->tcOn = true; changedScene(); } } };
        sLearn.onClick  = [this] { learn = ! learn; eng.learning = learn; fillEditor(); };
        tcOn.onClick    = [this] { if (auto* s = sel()) { s->tcOn = tcOn.getToggleState(); changedScene(); } };
        eName.onTextChange = [this] { if (auto* s = sel()) { s->name = eName.getText(); eng.dirty = true; list.repaint(); } };
        auto commit = [this] { if (auto* s = sel()) { const int k = parseTc (eTc.getText()); if (k >= 0 && k != s->tcKey) { s->tcKey = k; s->tcOn = true; changedScene(); } else eTc.setText (tcText (s->tcKey), false); } };
        eTc.onReturnKey = commit; eTc.onFocusLost = commit;
        eng.onSceneChanged = [this] { dataDir().getChildFile ("scene.txt").replaceWithText (firedText()); list.repaint(); };
        eng.onMidi = [this] (const MidiMessage& m) { if (learn) if (auto* s = sel()) { Scene::classify (m, s->midiType, s->midiCh, s->midiNum); learn = eng.learning = false; changedScene(); } };

       #ifdef VR_FAKE_DEVICE
        eng.devices.addAudioDeviceType (std::make_unique<FakeType>());
       #endif
        eng.start();
        const auto autosaveFile = dataDir().getChildFile ("autosave.vivorack");
        if (autosaveFile.existsAsFile()) load (autosaveFile, ! safe);
        auto last = dataDir().getChildFile ("session.txt").loadFileAsString().trim(); if (last.isNotEmpty() && File::isAbsolutePath (last)) session = File (last);
        if (recover)
        {
            show = dataDir().getChildFile ("show.txt").existsAsFile(); logLine ("Recuperado tras un cierre inesperado");
            const auto sc = dataDir().getChildFile ("scene.txt").loadFileAsString(); std::vector<int> v; for (auto& t : StringArray::fromTokens (sc, false)) v.push_back (t.getIntValue()); eng.recall (v, "recuperacion");
        }
        if (eng.chains.empty()) bAdd.onClick();
        eng.dirty = false; rebuild();
        if (safe) message ("Modo seguro", U ("El programa se cerró varias veces seguidas. Abrí la sesión sin plugins y el audio pasa directo. Recarga los plugins uno por uno desde su menú."));
        fast.f = [this] { eng.poll(); }; fast.startTimer (4); startTimerHz (20); setSize (1240, 760);
    }
    ~MainView() override { fast.stopTimer(); stopTimer(); windows.clear(); }

    File docs() const { auto d = File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("VivoRack"); d.createDirectory(); return d; }
    String firedText() const { StringArray a; for (int i : eng.fired) a.add (String (i)); return a.joinIntoString (" "); }
    Scene* sel() { const int r = list.getSelectedRow(); return r >= 0 && r < (int) eng.scenes.size() ? &eng.scenes[(size_t) r] : nullptr; }
    void changedScene() { eng.dirty = true; fillEditor(); list.repaint(); }
    void saveTo (const File& f)
    {
        if (! eng.save (f)) { message ("Guardar", "No se pudo guardar en " + f.getFullPathName()); return; }
        session = f; dataDir().getChildFile ("session.txt").replaceWithText (f.getFullPathName()); autosave (true); updateTitle();
    }
    void autosave (bool force)
    {
        if (show && ! force) return;
        lastAuto = Time::getMillisecondCounter(); if (! eng.dirty && ! force) return;
        eng.save (dataDir().getChildFile ("autosave.vivorack")); eng.dirty = false;
        auto f = dataDir().getChildFile ("show.txt"); if (show) f.create(); else f.deleteFile();
    }
    void load (const File& f, bool plugins)
    {
        auto x = parseXML (f);
        if (x == nullptr) { x = parseXML (f.withFileExtension ("bak")); if (x != nullptr) logLine (U ("Sesión dañada, se usó la copia: ") + f.getFullPathName()); }
        if (x == nullptr || ! x->hasTagName ("VIVORACK")) { message ("Abrir", U ("No es una sesión válida.")); return; }
        windows.clear(); eng.fromXml (*x, plugins);
        if (f.getParentDirectory() != dataDir()) { session = f; dataDir().getChildFile ("session.txt").replaceWithText (f.getFullPathName()); eng.dirty = true; }
        rebuild();
    }
    void openPanel (Component* c, const String& title)
    {
        DialogWindow::LaunchOptions o; o.content.setOwned (c); o.dialogTitle = title; o.dialogBackgroundColour = col::panel;
        o.componentToCentreAround = this; o.resizable = false; o.useNativeTitleBar = true; o.launchAsync();
    }
    bool isShow() const override { return show; }
    void openEditor (SlotPtr s) override
    {
        for (auto& w : windows) if (w->slot == s) { w->setMinimised (false); w->toFront (true); return; }
        if (s->inst == nullptr || s->dead) return;
        AudioProcessorEditor* ed = nullptr; const auto code = guarded ([&] { ed = s->inst->createEditorIfNeeded(); });
        if (code != 0) { s->fail (code); return; }
        if (ed == nullptr) ed = new GenericAudioProcessorEditor (*s->inst);
        windows.push_back (std::make_unique<PluginWindow> (s, ed));
        windows.back()->closed = [this] (PluginWindow* w) { MessageManager::callAsync ([this, w] { eng.dirty = true; windows.erase (std::remove_if (windows.begin(), windows.end(), [w] (auto& p) { return p.get() == w; }), windows.end()); }); };
    }
    void closeEditor (SlotPtr s) override { windows.erase (std::remove_if (windows.begin(), windows.end(), [&] (auto& p) { return p->slot == s; }), windows.end()); }
    void updateTitle() { if (auto* w = findParentComponentOfClass<DocumentWindow>()) w->setName ("VivoRack 0.5 - " + (session == File() ? String (U ("sesión sin guardar")) : session.getFileNameWithoutExtension())); }
    void rebuild() override
    {
        MessageManager::callAsync ([safe = Component::SafePointer<MainView> (this)] { if (safe != nullptr) safe->doRebuild(); });
    }
    void doRebuild()
    {
        views.clear(); for (auto& c : eng.chains) holder.addAndMakeVisible (views.add (new ChainView (eng, *this, c)));
        for (auto* b : { &bAudio, &bScan, &bOpen, &bSaveAs, &bSave, &sNew, &sUpd, &sDel, &sTake, &sLearn, &sScope, &bMidi }) b->setEnabled (! show);
        for (Component* c : std::initializer_list<Component*> { &tcOn, &eName, &eTc, &ltcIn, &mType, &mCh, &mNum }) c->setEnabled (! show);
        bAdd.setVisible (! show); bShow.setToggleState (show, dontSendNotification); follow.setToggleState (eng.followTc, dontSendNotification);
        auto* d = eng.devices.getCurrentAudioDevice(); fillChannels (ltcIn, d ? d->getInputChannelNames() : StringArray(), false, eng.ltcInput);
        list.updateContent(); list.repaint(); fillEditor(); resized(); updateTitle();
    }
    void fillEditor()
    {
        auto* s = sel(); eName.setText (s ? s->name : String(), false); eTc.setText (s ? tcText (s->tcKey) : String(), false);
        tcOn.setToggleState (s && s->tcOn, dontSendNotification); mType.setSelectedId (s ? s->midiType + 1 : 0, dontSendNotification); mCh.setSelectedId (s ? s->midiCh + 1 : 0, dontSendNotification); mNum.setText (s && s->midiType ? String (s->midiNum) : String(), false);
        sLearn.setButtonText (learn ? "Esperando MIDI..." : "Aprender MIDI");
        sLearn.setToggleState (learn, dontSendNotification);
    }

    int getNumRows() override { return (int) eng.scenes.size(); }
    void paintListBoxItem (int i, Graphics& g, int w, int h, bool selected) override
    {
        if (i >= (int) eng.scenes.size()) return; auto& s = eng.scenes[(size_t) i]; const bool cur = i == eng.currentScene;
        auto r = juce::Rectangle<int> (w, h).reduced (3, 2); g.setColour (cur ? Colour (0xff1f5c3d) : Colour (0xff2a2e35)); g.fillRoundedRectangle (r.toFloat(), 4);
        if (selected) { g.setColour (col::accent); g.drawRoundedRectangle (r.toFloat().reduced (1), 4, 1.5f); }
        auto go = r.removeFromRight (54); g.setColour (cur ? col::on : col::dim); g.setFont (Font (15.0f, Font::bold)); g.drawText ("IR", go, Justification::centred);
        r = r.reduced (9, 4); g.setColour (col::text); g.setFont (Font (16.0f, Font::bold)); g.drawText (String (i + 1) + "  " + s.name, r.removeFromTop (22), Justification::centredLeft);
        g.setColour (s.tcOn || s.midiType ? col::text.withAlpha (0.75f) : col::dim); g.setFont (12.5f); g.drawText ((s.tcOn ? "LTC " + tcText (s.tcKey) : String ("Sin LTC")) + "    " + s.midiText(), r.removeFromTop (18), Justification::centredLeft);
        g.setColour (s.limited() ? col::accent : col::dim); g.drawText ("Alcance: " + eng.scopeText (s), r, Justification::centredLeft);
    }
    void listBoxItemClicked (int i, const MouseEvent& e) override { if (e.x > list.getVisibleRowWidth() - 60) eng.recall (i, "clic"); }
    void listBoxItemDoubleClicked (int i, const MouseEvent&) override { eng.recall (i, "doble clic"); }
    void selectedRowsChanged (int) override { learn = eng.learning = false; fillEditor(); }

    void timerCallback() override
    {
        for (auto* v : views) v->tick();
        const bool lock = eng.ltc.lockedFlag; const int key = eng.ltc.publishedKey;
        tc.setText (tcText (key), dontSendNotification); tc.setColour (Label::textColourId, lock ? col::on : col::dim);
        ltcPeak = eng.ltcInput >= 0 ? eng.ltc.level.load() : 0.0f; ltcMeter.push (ltcPeak);
        tcInfo.setText (lock ? String (eng.ltc.fps, 2) + " fps" + (eng.ltc.dropFlag ? " DF" : "") : eng.ltcInput < 0 ? String ("Elige la entrada de LTC") : String (U ("Sin señal LTC")), dontSendNotification);
        if (++slow % 5 != 0) return;
        shownPeak = jmax (eng.peakLoad.exchange (0.0f), shownPeak * 0.9f);
        if (const int o = eng.overloads; o != lastOver)
        {
            if (o > lastOver)
            {
                String t = "Corte (" + String (o) + "): bloque al " + String (roundToInt (shownPeak * 100)) + "%.";
                for (auto& c : eng.chains) for (auto& s : c->slots) t << "  " << s->desc.name << " " << roundToInt (s->peakLoad.load() * 100) << "%";
                logLine (t);
            }
            lastOver = o;
        }
        for (auto& c : eng.chains) for (auto& s : c->slots) s->peakLoad = 0.0f;
        auto* d = eng.devices.getCurrentAudioDevice(); const bool ok = d != nullptr && d->isPlaying();
        stats.setColour (Label::textColourId, ! ok || eng.overloads > 0 ? col::warn : col::dim);
        stats.setText (! ok ? String ("AUDIO DETENIDO") : String (d->getCurrentSampleRate() / 1000.0, 1) + " kHz   buffer " + String (d->getCurrentBufferSizeSamples()) + "\nCarga " + String (roundToInt (eng.load * 100)) + "%  pico " + String (roundToInt (shownPeak * 100)) + "%\nCortes " + String (eng.overloads.load()) + "  (clic: a cero)", dontSendNotification);
        for (auto& c : eng.chains) for (auto& s : c->slots) if (s->dead && s->fault != 0) { logLine ("Plugin aislado: " + s->desc.name + "  codigo 0x" + String::toHexString ((int) s->fault.exchange (0))); }
        if (slow % 60 == 0) eng.reviveAudio();
        if (Time::getMillisecondCounter() - lastAuto > 20000) autosave (false);
    }
    void paint (Graphics& g) override { g.fillAll (col::bg); g.setColour (col::panel); g.fillRect (0, 0, getWidth(), 74); g.fillRoundedRectangle (list.getBounds().getUnion (eTc.getBounds()).toFloat().withBottom ((float) getHeight() - 10), 6); }
    void resized() override
    {
        auto r = getLocalBounds(); auto top = r.removeFromTop (74).reduced (12, 10);
        bShow.setBounds (top.removeFromRight (120)); top.removeFromRight (12); stats.setBounds (top.removeFromRight (165)); auto a = top.removeFromLeft (330); auto a1 = a.removeFromTop (25); a.removeFromTop (4);
        bOpen.setBounds (a1.removeFromLeft (80)); a1.removeFromLeft (5); bSave.setBounds (a1.removeFromLeft (90)); a1.removeFromLeft (5); bSaveAs.setBounds (a1.removeFromLeft (130));
        bAudio.setBounds (a.removeFromLeft (80)); a.removeFromLeft (5); bMidi.setBounds (a.removeFromLeft (80)); a.removeFromLeft (5); bScan.setBounds (a.removeFromLeft (140));
        auto t2 = top.removeFromRight (230); lLtc.setBounds (t2.removeFromTop (25).removeFromLeft (100)); ltcIn.setBounds (lLtc.getRight(), lLtc.getY(), 130, 25); t2.removeFromTop (3); follow.setBounds (t2.removeFromTop (25));
        ltcMeter.setBounds (top.removeFromRight (9)); top.removeFromRight (6); tcInfo.setBounds (top.removeFromBottom (17)); tcInfo.setJustificationType (Justification::centred); tc.setBounds (top);
        r.reduce (10, 8); auto rt = r.removeFromRight (340); r.removeFromRight (10);
        auto ed = rt.removeFromBottom (216).reduced (10, 6); auto b = ed.removeFromTop (28); const int bw = (b.getWidth() - 10) / 3;
        sNew.setBounds (b.removeFromLeft (bw + 12)); b.removeFromLeft (5); sUpd.setBounds (b.removeFromLeft (bw - 6)); b.removeFromLeft (5); sDel.setBounds (b); ed.removeFromTop (8);
        b = ed.removeFromTop (26); lName.setBounds (b.removeFromLeft (64)); eName.setBounds (b); ed.removeFromTop (6);
        b = ed.removeFromTop (26); lTc.setBounds (b.removeFromLeft (64)); eTc.setBounds (b.removeFromLeft (110)); b.removeFromLeft (6); sTake.setBounds (b); ed.removeFromTop (4);
        b = ed.removeFromTop (24); tcOn.setBounds (b.removeFromLeft (180)); ed.removeFromTop (4);
        b = ed.removeFromTop (26); lMidi.setBounds (b.removeFromLeft (64)); mType.setBounds (b.removeFromLeft (100)); b.removeFromLeft (5); mNum.setBounds (b.removeFromLeft (46)); b.removeFromLeft (5); mCh.setBounds (b); ed.removeFromTop (6);
        b = ed.removeFromTop (28); sLearn.setBounds (b.removeFromLeft (b.getWidth() / 2 - 3)); b.removeFromLeft (6); sScope.setBounds (b); list.setBounds (rt.reduced (4, 4));
        vp.setBounds (r); int y = 0; const int w = r.getWidth() - 10; for (auto* v : views) { v->setBounds (0, y, w, 118); y += 118; } bAdd.setBounds (0, y + 6, 120, 30); holder.setSize (w, y + 44);
    }
};

//==============================================================================
#if JUCE_WINDOWS
static LONG WINAPI onCrash (EXCEPTION_POINTERS* p)
{
    char mod[MAX_PATH] = "?"; HMODULE h = nullptr;
    if (GetModuleHandleExA (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR) p->ExceptionRecord->ExceptionAddress, &h)) GetModuleFileNameA (h, mod, MAX_PATH);
    char path[MAX_PATH]; const DWORD n = GetEnvironmentVariableA ("APPDATA", path, MAX_PATH - 40);
    if (n > 0 && n < MAX_PATH - 40)
    {
        lstrcatA (path, "\\VivoRack\\crash.txt"); char line[600]; const int len = wsprintfA (line, "%08lx en %s\r\n", p->ExceptionRecord->ExceptionCode, mod);
        HANDLE f = CreateFileA (path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile (f, line, (DWORD) len, &w, nullptr); CloseHandle (f); }
    }
    TerminateProcess (GetCurrentProcess(), 0xdead); return EXCEPTION_EXECUTE_HANDLER;
}
#endif

struct App : JUCEApplication
{
    struct Window : DocumentWindow
    {
        Window (Component* c) : DocumentWindow ("VivoRack", col::bg, allButtons) { setUsingNativeTitleBar (true); setContentOwned (c, true); setResizable (true, false); setResizeLimits (1080, 520, 8000, 8000); centreWithSize (getWidth(), getHeight()); setVisible (true); }
        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    Look look; std::unique_ptr<Window> win; MainView* view = nullptr;
    const String getApplicationName() override { return "VivoRack"; }
    const String getApplicationVersion() override { return "0.5.0"; }
    bool moreThanOneInstanceAllowed() override { return true; }
    void initialise (const String&) override
    {
        const auto args = getCommandLineParameterArray(); const int sc = args.indexOf ("--scan");
       #if JUCE_MAC
        if (sc >= 0) Process::setDockIconVisible (false);
       #endif
        if (sc >= 0 && args.size() > sc + 2) { scan (args[sc + 1], File (args[sc + 2])); return; }
       #if JUCE_WINDOWS
        SetUnhandledExceptionFilter (onCrash); SetPriorityClass (GetCurrentProcess(), HIGH_PRIORITY_CLASS); RealtimePool::disablePowerSaving(); SetThreadExecutionState (ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
       #else
        vr_install_guard(); Desktop::getInstance().setScreenSaverEnabled (false);
        Watch::start (File::getSpecialLocation (File::currentExecutableFile).getFullPathName().toStdString(), dataDir().getChildFile ("crash.txt").getFullPathName().toStdString());
       #endif
        LookAndFeel::setDefaultLookAndFeel (&look);
        view = new MainView (args.contains ("--recover"), args.contains ("--safe")); win = std::make_unique<Window> (view); view->updateTitle();
       #if JUCE_WINDOWS
        // Some plugins replace the crash handler with their own: put ours back.
        guardTimer.f = [] { SetUnhandledExceptionFilter (onCrash); }; guardTimer.startTimer (5000);
       #else
        guardTimer.f = [] { vr_install_guard(); }; guardTimer.startTimer (5000);
       #endif
    }
    MainView::Fast guardTimer;
    void scan (const String& path, const File& out)
    {
        VST3PluginFormat f; OwnedArray<PluginDescription> found; f.findAllTypesForFile (found, path);
       #if JUCE_MAC && JUCE_PLUGINHOST_AU
        AudioUnitPluginFormat au; if (found.isEmpty() && au.fileMightContainThisPluginType (path)) au.findAllTypesForFile (found, path);
       #endif
        XmlElement x ("FOUND"); for (auto* d : found) x.addChildElement (d->createXml().release()); if (! found.isEmpty()) x.writeTo (out);
        exitNow();
    }
    static void exitNow()   // leaves without running plugin clean-up code, a common source of crashes on exit
    {
       #if JUCE_WINDOWS
        TerminateProcess (GetCurrentProcess(), 0);
       #else
        Watch::cleanExit(); std::_Exit (0);
       #endif
    }
    void finish() { view->autosave (true); view->windows.clear(); view->eng.stop(); logLine ("Cierre normal"); exitNow(); }
    void systemRequestedQuit() override { if (view != nullptr && view->show) ask ("Modo show activo", U ("¿Cerrar y cortar el audio?"), [this] { view->show = false; finish(); }); else if (view != nullptr) finish(); else quit(); }
    void shutdown() override {}
};

JUCE_CREATE_APPLICATION_DEFINE (App)

#if JUCE_WINDOWS
// The program that the user opens only watches: it starts the engine and, if that ever dies, starts it again with the last session and scene.
static int supervise()
{
    HANDLE mx = CreateMutexW (nullptr, TRUE, L"VivoRackSupervisor");
    if (GetLastError() == ERROR_ALREADY_EXISTS) { MessageBoxW (nullptr, L"VivoRack ya est\u00e1 abierto.", L"VivoRack", MB_OK); return 0; }
    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    wchar_t exe[32768]; GetModuleFileNameW (nullptr, exe, 32768); std::vector<ULONGLONG> crashes; const wchar_t* extra = L"";
    for (;;)
    {
        std::wstring cmd = L"\"" + std::wstring (exe) + L"\" --engine" + extra; STARTUPINFOW si {}; si.cb = sizeof (si); PROCESS_INFORMATION pi {};
        if (! CreateProcessW (exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return 1;
        WaitForSingleObject (pi.hProcess, INFINITE); DWORD code = 0; GetExitCodeProcess (pi.hProcess, &code); CloseHandle (pi.hThread); CloseHandle (pi.hProcess);
        if (code == 0) break;
        const auto now = GetTickCount64(); crashes.push_back (now); int recent = 0; for (auto t : crashes) if (now - t < 60000) ++recent;
        extra = recent >= 3 ? L" --recover --safe" : L" --recover"; Sleep (150);
    }
    CloseHandle (mx); return 0;
}
int __stdcall WinMain (HINSTANCE, HINSTANCE, LPSTR cmd, int)
{
    const std::string a (cmd);
    if (a.find ("--engine") == std::string::npos && a.find ("--scan") == std::string::npos) return supervise();
    juce::JUCEApplicationBase::createInstance = &juce_CreateApplication; return juce::JUCEApplicationBase::main();
}
#else
int main (int argc, char* argv[])
{
    if (argc > 4 && std::string (argv[1]) == "--watch") return Watch::run (std::atoi (argv[2]), argv[3], argv[4]);
    juce::JUCEApplicationBase::createInstance = &juce_CreateApplication;
    return juce::JUCEApplicationBase::main (argc, (const char**) argv);
}
#endif
