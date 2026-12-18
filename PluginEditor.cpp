#include "PluginEditor.h"
using namespace juce;

// ------------------------------------------------------------ WaveView
WaveView::WaveView (ChopSamplerProcessor& p, int& s, std::function<void()> cb)
    : proc (p), sel (s), onSelect (std::move (cb)), thumb (256, p.formats, cache) {}

void WaveView::reload()
{
    if (auto b = proc.getBuffer()) thumb.setSource (b.get(), proc.fileRate.load(), (int64) proc.sampleVersion.load() + 1);
    else thumb.clear();
    repaint();
}

float WaveView::toNorm (const MouseEvent& e) const { return jlimit (0.f, 1.f, (e.position.x - 4.f) / ((float) getWidth() - 8.f)); }

void WaveView::paint (Graphics& g)
{
    g.setColour (Colour (0xff0f1217)); g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.f);
    if (proc.getBuffer() == nullptr)
    {
        g.setColour (ui::muted); g.setFont (Font (FontOptions (15.f)));
        g.drawText ("Drop an audio file here, or press Load audio", getLocalBounds(), Justification::centred);
        return;
    }
    auto in = getLocalBounds().reduced (4);
    const float W = (float) in.getWidth();
    for (int i = 0; i < kNumSlices; ++i)
    {
        auto& s = proc.slices[(size_t) i];
        const float st = s.start.load(), en = s.end.load();
        if (en <= st) continue;
        Rectangle<float> a ((float) in.getX() + st * W, (float) in.getY(), (en - st) * W, (float) in.getHeight());
        g.setColour (ui::padColour (i).withAlpha (i == sel ? 0.36f : 0.14f)); g.fillRect (a);
        g.setColour (ui::padColour (i)); g.setFont (Font (FontOptions (12.f, Font::bold)));
        g.drawText (String (i + 1), a.withHeight (16.f).reduced (3.f, 0.f), Justification::topLeft);
    }
    g.setColour (Colour (0xffd5dbe6)); thumb.drawChannels (g, in, 0.0, thumb.getTotalLength(), 0.9f);
    auto& p = proc.slices[(size_t) sel];
    if (p.end.load() > p.start.load())
    {
        g.setColour (ui::accent);
        for (float t : { p.start.load(), p.end.load() }) g.fillRect ((float) in.getX() + t * W - 1.5f, (float) in.getY(), 3.f, (float) in.getHeight());
    }
    g.setColour (Colours::white);
    for (auto& s : proc.slices) if (s.active.load()) g.fillRect ((float) in.getX() + s.playPos.load() * W, (float) in.getY(), 2.f, (float) in.getHeight());
}

void WaveView::mouseDown (const MouseEvent& e)
{
    if (proc.getBuffer() == nullptr) return;
    const float t = toNorm (e), th = 10.f / ((float) getWidth() - 8.f);
    auto& p = proc.slices[(size_t) sel];
    const float s = p.start.load(), en = p.end.load();
    drag = 0;
    if (e.mods.isShiftDown()) { p.start = t; p.end = t; drag = 2; }
    else if (en > s && std::abs (t - s) < th) drag = 1;
    else if (en > s && std::abs (t - en) < th) drag = 2;
    else for (int i = 0; i < kNumSlices; ++i)
        if (proc.slices[(size_t) i].start.load() <= t && t < proc.slices[(size_t) i].end.load()) { sel = i; onSelect(); break; }
}

void WaveView::mouseDrag (const MouseEvent& e)
{
    if (drag == 0) return;
    auto& p = proc.slices[(size_t) sel];
    (drag == 1 ? p.start : p.end).store (toNorm (e));
    if (p.start.load() > p.end.load())
    {
        const float a = p.start.load(), b = p.end.load();
        p.start = b; p.end = a; drag = 3 - drag;
    }
    onSelect();
}

// ------------------------------------------------------------ PadButton
void PadButton::paint (Graphics& g)
{
    auto& s = proc.slices[(size_t) idx];
    const bool has = s.end.load() > s.start.load(), on = s.active.load();
    auto r = getLocalBounds().toFloat().reduced (3.f);
    auto c = ui::padColour (idx);
    g.setColour (on ? c : ui::panel); g.fillRoundedRectangle (r, 10.f);
    g.setColour (c.withAlpha (has ? 1.f : 0.25f)); g.drawRoundedRectangle (r, 10.f, 2.f);
    if (idx == sel) { g.setColour (Colours::white.withAlpha (0.9f)); g.drawRoundedRectangle (r.expanded (2.f), 12.f, 1.5f); }
    g.setColour (on ? Colours::black : ui::ink.withAlpha (has ? 1.f : 0.35f));
    g.setFont (Font (FontOptions (18.f, Font::bold))); g.drawText (String (idx + 1), r.reduced (9.f, 6.f), Justification::topLeft);
    g.setFont (Font (FontOptions (12.f)));
    g.drawText (MidiMessage::getMidiNoteName (proc.rootNote() + idx, true, true, 5), r.reduced (9.f, 6.f), Justification::bottomRight);
}

void PadButton::mouseDown (const MouseEvent& e)
{
    sel = idx; cb();
    held = proc.rootNote() + idx;
    proc.keyboard.noteOn (1, held, jlimit (0.3f, 1.f, 0.35f + 0.65f * e.position.y / (float) getHeight()));   // lower on the pad = harder hit
}

void PadButton::mouseUp (const MouseEvent&)
{
    if (held >= 0) proc.keyboard.noteOff (1, held, 0.f);
    held = -1;
}

// ------------------------------------------------------------ MidiDragBox
void MidiDragBox::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.f);
    g.setColour (ui::accent.withAlpha (0.2f)); g.fillRoundedRectangle (r, 6.f);
    g.setColour (ui::accent); g.drawRoundedRectangle (r, 6.f, 1.5f);
    g.setColour (ui::ink); g.setFont (Font (FontOptions (14.f)));
    g.drawText ("Drag MIDI to DAW", getLocalBounds(), Justification::centred);
}

void MidiDragBox::mouseDrag (const MouseEvent& e)
{
    if (busy || e.getDistanceFromDragStart() < 6) return;
    auto f = File::getSpecialLocation (File::tempDirectory).getChildFile ("ChopSampler_chops.mid");
    if (! proc.writeMidiFile (f)) return;
    busy = true;
    if (auto* c = DragAndDropContainer::findParentDragContainerFor (this))
        c->performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this, [this] { busy = false; });
}

// ------------------------------------------------------------ Editor
ChopSamplerEditor::ChopSamplerEditor (ChopSamplerProcessor& p)
    : AudioProcessorEditor (&p), proc (p), wave (p, sel, [this] { refresh(); }), dragBox (p)
{
    laf.setColour (Slider::rotarySliderFillColourId, ui::accent);
    laf.setColour (Slider::thumbColourId, ui::ink);
    laf.setColour (Slider::rotarySliderOutlineColourId, ui::panel);
    laf.setColour (Slider::textBoxTextColourId, ui::ink);
    laf.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    laf.setColour (TextButton::buttonColourId, ui::panel);
    laf.setColour (TextButton::textColourOffId, ui::ink);
    laf.setColour (ComboBox::backgroundColourId, ui::panel);
    laf.setColour (ComboBox::textColourId, ui::ink);
    laf.setColour (ToggleButton::textColourId, ui::ink);
    laf.setColour (ToggleButton::tickColourId, ui::accent);
    setLookAndFeel (&laf);

    addAndMakeVisible (wave);
    for (int i = 0; i < kNumSlices; ++i)
    {
        pads[(size_t) i] = std::make_unique<PadButton> (i, proc, sel, [this] { refresh(); });
        addAndMakeVisible (*pads[(size_t) i]);
    }
    for (Component* c : std::initializer_list<Component*> { &dragBox, &loadBtn, &eqBtn, &hitBtn, &saveBtn, &sampleLabel, &sliceLabel, &mode, &reverse })
        addAndMakeVisible (c);

    sampleLabel.setColour (Label::textColourId, ui::muted); sampleLabel.setJustificationType (Justification::centredLeft);
    sliceLabel.setColour (Label::textColourId, ui::ink);

    setupKnob (pitch, "Pitch"); setupKnob (gain, "Volume"); setupKnob (master, "Master");
    setupKnob (attack, "Attack"); setupKnob (release, "Release"); setupKnob (root, "Root note");
    pitch.s.setRange (-12, 12, 1); pitch.s.setTextValueSuffix (" st");
    gain.s.setRange (0, 1.5, 0.01);
    attack.s.setTextValueSuffix (" ms"); release.s.setTextValueSuffix (" ms");
    root.s.textFromValueFunction = [] (double v) { return MidiMessage::getMidiNoteName ((int) v, true, true, 5); };
    aMaster  = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "gain", master.s);
    aAttack  = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "attack", attack.s);
    aRelease = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "release", release.s);
    aRoot    = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, "base", root.s);
    root.s.updateText();

    pitch.s.onValueChange = [this] { proc.slices[(size_t) sel].pitch = (float) pitch.s.getValue(); };
    gain.s.onValueChange  = [this] { proc.slices[(size_t) sel].gain = (float) gain.s.getValue(); };
    mode.addItemList ({ "One-shot", "Gate (hold)", "Loop (until release)" }, 1);
    mode.onChange = [this] { proc.slices[(size_t) sel].mode = mode.getSelectedId() - 1; };
    reverse.onClick = [this] { proc.slices[(size_t) sel].reverse = reverse.getToggleState(); };

    loadBtn.onClick = [this]
    {
        chooser = std::make_unique<FileChooser> ("Choose audio", File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                              [this] (const FileChooser& fc) { if (fc.getResult().existsAsFile()) load (fc.getResult()); });
    };
    eqBtn.onClick  = [this] { proc.chopEqual (16); refresh(); };
    hitBtn.onClick = [this] { proc.chopHits(); refresh(); };
    saveBtn.onClick = [this]
    {
        chooser = std::make_unique<FileChooser> ("Save MIDI", File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("chops.mid"), "*.mid");
        chooser->launchAsync (FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting,
                              [this] (const FileChooser& fc) { if (fc.getResult() != File()) proc.writeMidiFile (fc.getResult()); });
    };

    setSize (900, 620);
    startTimerHz (30);
}

ChopSamplerEditor::~ChopSamplerEditor() { setLookAndFeel (nullptr); }

void ChopSamplerEditor::setupKnob (Knob& k, const String& name)
{
    addAndMakeVisible (k.s); addAndMakeVisible (k.l);
    k.s.setTextBoxStyle (Slider::TextBoxBelow, false, 80, 18);
    k.l.setText (name, dontSendNotification); k.l.setJustificationType (Justification::centred);
    k.l.setColour (Label::textColourId, ui::muted);
}

void ChopSamplerEditor::placeKnob (Knob& k, int x, int y)
{
    k.l.setBounds (x, y, 100, 18);
    k.s.setBounds (x, y + 18, 100, 100);
}

void ChopSamplerEditor::resized()
{
    auto top = Rectangle<int> (16, 12, getWidth() - 32, 32);
    top.removeFromLeft (170);
    loadBtn.setBounds (top.removeFromLeft (100)); top.removeFromLeft (8);
    eqBtn.setBounds (top.removeFromLeft (110));   top.removeFromLeft (8);
    hitBtn.setBounds (top.removeFromLeft (110));  top.removeFromLeft (8);
    dragBox.setBounds (top.removeFromRight (150)); top.removeFromRight (8);
    saveBtn.setBounds (top.removeFromRight (100)); top.removeFromRight (12);
    sampleLabel.setBounds (top);
    wave.setBounds (16, 56, getWidth() - 32, 170);
    sliceLabel.setBounds (16, 234, getWidth() - 32, 22);
    for (int i = 0; i < kNumSlices; ++i)
        pads[(size_t) i]->setBounds (16 + (i % 4) * 105, 268 + (i / 4) * 86, 105, 86);
    placeKnob (pitch, 460, 292); placeKnob (gain, 566, 292);
    mode.setBounds (686, 310, 190, 28);
    reverse.setBounds (686, 350, 190, 28);
    placeKnob (master, 460, 462); placeKnob (attack, 566, 462); placeKnob (release, 672, 462); placeKnob (root, 778, 462);
}

void ChopSamplerEditor::paint (Graphics& g)
{
    g.fillAll (ui::bg);
    g.setColour (ui::ink); g.setFont (Font (FontOptions (22.f, Font::bold)));
    g.drawText ("Chop Sampler", 16, 12, 160, 32, Justification::centredLeft);
    g.setColour (ui::muted); g.setFont (Font (FontOptions (13.f)));
    g.drawText ("Selected slice", 460, 268, 200, 20, Justification::centredLeft);
    g.drawText ("Output", 460, 438, 200, 20, Justification::centredLeft);
    g.drawText ("Play the pads, or send MIDI notes starting at the root note. Shift+drag the waveform to redraw a slice.",
                460, 584, 424, 30, Justification::topLeft, 2);
}

bool ChopSamplerEditor::isInterestedInFileDrag (const StringArray& f)
{
    return f.size() > 0 && File (f[0]).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3");
}
void ChopSamplerEditor::filesDropped (const StringArray& f, int, int) { if (f.size() > 0) load (File (f[0])); }

void ChopSamplerEditor::load (const File& f)
{
    if (! proc.loadFile (f)) sampleLabel.setText ("Could not read that file", dontSendNotification);
    sel = 0; refresh();
}

void ChopSamplerEditor::refresh()
{
    auto& s = proc.slices[(size_t) sel];
    pitch.s.setValue (s.pitch.load(), dontSendNotification);
    gain.s.setValue (s.gain.load(), dontSendNotification);
    mode.setSelectedId (s.mode.load() + 1, dontSendNotification);
    reverse.setToggleState (s.reverse.load(), dontSendNotification);
    String info = "Slice " + String (sel + 1) + "  |  note " + MidiMessage::getMidiNoteName (proc.rootNote() + sel, true, true, 5);
    if (auto b = proc.getBuffer())
    {
        const double d = (double) b->getNumSamples() / proc.fileRate.load();
        if (s.end.load() > s.start.load()) info << "  |  " << String (s.start.load() * d, 2) << " s to " << String (s.end.load() * d, 2) << " s";
        else info << "  |  empty (Shift+drag on the waveform to set it)";
    }
    sliceLabel.setText (info, dontSendNotification);
}

void ChopSamplerEditor::timerCallback()
{
    const int v = proc.sampleVersion.load();
    if (v != lastVersion)
    {
        lastVersion = v; wave.reload(); refresh();
        sampleLabel.setText (proc.sampleName, dontSendNotification);
    }
    wave.repaint();
    for (auto& p : pads) p->repaint();
}
