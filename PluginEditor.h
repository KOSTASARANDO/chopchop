#pragma once
#include "PluginProcessor.h"

namespace ui
{
    inline juce::Colour padColour (int i) { return juce::Colour::fromHSV ((float) i / 16.f, 0.6f, 0.92f, 1.f); }
    const juce::Colour bg (0xff14171d), panel (0xff1d222b), ink (0xffe6e9ef), muted (0xff8a94a3), accent (0xff7d98ff);
}

// Waveform with the 16 slice regions. Drag handles of the selected slice to trim it,
// click a region to select it, Shift+drag to draw a new region for the selected slice.
class WaveView : public juce::Component
{
public:
    WaveView (ChopSamplerProcessor& p, int& selected, std::function<void()> onSelect);
    void reload();
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { drag = 0; }
private:
    float toNorm (const juce::MouseEvent&) const;
    ChopSamplerProcessor& proc; int& sel; std::function<void()> onSelect; int drag = 0;
    juce::AudioThumbnailCache cache { 4 };
    juce::AudioThumbnail thumb;
};

class PadButton : public juce::Component
{
public:
    PadButton (int i, ChopSamplerProcessor& p, int& selected, std::function<void()> onSelect)
        : idx (i), proc (p), sel (selected), cb (std::move (onSelect)) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    int idx; ChopSamplerProcessor& proc; int& sel; std::function<void()> cb; int held = -1;
};

// Drag this into FL Studio's piano roll / playlist to drop the slices as a MIDI clip.
class MidiDragBox : public juce::Component
{
public:
    explicit MidiDragBox (ChopSamplerProcessor& p) : proc (p) { setMouseCursor (juce::MouseCursor::DraggingHandCursor); }
    void paint (juce::Graphics&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { busy = false; }
private:
    ChopSamplerProcessor& proc; bool busy = false;
};

class ChopSamplerEditor : public juce::AudioProcessorEditor,
                          public juce::FileDragAndDropTarget,
                          public juce::DragAndDropContainer,
                          private juce::Timer
{
public:
    explicit ChopSamplerEditor (ChopSamplerProcessor&);
    ~ChopSamplerEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
private:
    struct Knob { juce::Slider s { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow }; juce::Label l; };
    void timerCallback() override;
    void refresh();
    void setupKnob (Knob&, const juce::String& name);
    void placeKnob (Knob&, int x, int y);
    void load (const juce::File&);

    ChopSamplerProcessor& proc;
    int sel = 0, lastVersion = -1;
    juce::LookAndFeel_V4 laf;
    WaveView wave;
    std::array<std::unique_ptr<PadButton>, kNumSlices> pads;
    MidiDragBox dragBox;
    juce::TextButton loadBtn { "Load audio" }, eqBtn { "Chop 16 equal" }, hitBtn { "Chop at hits" }, saveBtn { "Save MIDI" };
    juce::Label sampleLabel, sliceLabel;
    Knob pitch, gain, master, attack, release, root;
    juce::ComboBox mode;
    juce::ToggleButton reverse { "Reverse" };
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> aMaster, aAttack, aRelease, aRoot;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChopSamplerEditor)
};
