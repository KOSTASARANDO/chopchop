#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <array>
#include <memory>

constexpr int kNumSlices = 16;

// One chop. Positions are normalised (0..1) over the loaded sample. All fields are
// atomics so the editor can change them while the audio thread is reading them.
struct Slice
{
    std::atomic<float> start { 0.f }, end { 0.f }, pitch { 0.f }, gain { 1.f }, playPos { 0.f };
    std::atomic<int>   mode { 0 };          // 0 one-shot, 1 gate (hold), 2 loop
    std::atomic<bool>  reverse { false }, active { false };
};

class ChopSamplerProcessor : public juce::AudioProcessor
{
public:
    ChopSamplerProcessor();
    ~ChopSamplerProcessor() override = default;

    void prepareToPlay (double sampleRate, int) override { hostRate = sampleRate; }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Chop Sampler"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // sample + chopping (message thread)
    bool loadFile (const juce::File&, bool chopAfter = true);
    void setBuffer (std::shared_ptr<juce::AudioBuffer<float>>, double rate, const juce::String& name);
    std::shared_ptr<juce::AudioBuffer<float>> getBuffer() const { juce::SpinLock::ScopedLockType l (lock); return buf; }
    void chopEqual (int n = 16);
    void chopHits();
    bool writeMidiFile (const juce::File&);
    int  rootNote() const { return (int) pBase->load(); }

    juce::AudioProcessorValueTreeState apvts;
    juce::MidiKeyboardState keyboard;           // UI pads feed this, so they play like MIDI
    juce::AudioFormatManager formats;
    std::array<Slice, kNumSlices> slices;
    std::atomic<double> fileRate { 44100.0 }, hostBpm { 120.0 };
    std::atomic<int> sampleVersion { 0 };
    juce::String sampleName;
    juce::File sampleFile;

private:
    struct Voice { bool on = false, releasing = false; double pos = 0, rate = 1; float vel = 1, env = 0; };
    void handleMidi (const juce::MidiMessage&, int base, int numSamples);
    void render (const juce::AudioBuffer<float>& src, juce::AudioBuffer<float>& out, int a, int b);

    std::array<Voice, kNumSlices> voices;
    mutable juce::SpinLock lock;
    std::shared_ptr<juce::AudioBuffer<float>> buf;
    double hostRate = 44100.0;
    std::atomic<float> *pGain, *pAttack, *pRelease, *pBase;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChopSamplerProcessor)
};
