#include "PluginProcessor.h"
#include "PluginEditor.h"
using namespace juce;

static AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    std::vector<std::unique_ptr<RangedAudioParameter>> p;
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "gain", 1 }, "Master", NormalisableRange<float> (0.f, 1.5f, 0.01f), 0.8f));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "attack", 1 }, "Attack", NormalisableRange<float> (0.f, 500.f, 0.1f, 0.4f), 1.f));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "release", 1 }, "Release", NormalisableRange<float> (1.f, 3000.f, 0.1f, 0.4f), 40.f));
    p.push_back (std::make_unique<AudioParameterInt> (ParameterID { "base", 1 }, "Root note", 0, 108, 36));
    return { p.begin(), p.end() };
}

ChopSamplerProcessor::ChopSamplerProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    formats.registerBasicFormats();
    pGain = apvts.getRawParameterValue ("gain");
    pAttack = apvts.getRawParameterValue ("attack");
    pRelease = apvts.getRawParameterValue ("release");
    pBase = apvts.getRawParameterValue ("base");
}

AudioProcessorEditor* ChopSamplerProcessor::createEditor() { return new ChopSamplerEditor (*this); }

// ---------------------------------------------------------------- audio
void ChopSamplerProcessor::handleMidi (const MidiMessage& m, int base, int)
{
    if (m.isNoteOn())
    {
        const int i = m.getNoteNumber() - base;
        if (i < 0 || i >= kNumSlices) return;
        auto& s = slices[(size_t) i];
        if (s.end.load() - s.start.load() < 1e-4f) return;
        auto b = buf;                                    // only used for its length
        auto& v = voices[(size_t) i];
        if (! v.on) v.env = 0.f;
        v.on = true; v.releasing = false; v.vel = m.getFloatVelocity();
        const double N = b ? (double) b->getNumSamples() : 0.0;
        v.pos = (s.reverse.load() ? s.end.load() : s.start.load()) * N;
        v.rate = std::pow (2.0, s.pitch.load() / 12.0) * fileRate.load() / hostRate;
    }
    else if (m.isNoteOff())
    {
        const int i = m.getNoteNumber() - base;
        if (i >= 0 && i < kNumSlices && slices[(size_t) i].mode.load() != 0)
            voices[(size_t) i].releasing = true;
    }
    else if (m.isAllNotesOff() || m.isAllSoundOff())
        for (auto& v : voices) v.releasing = true;
}

void ChopSamplerProcessor::render (const AudioBuffer<float>& src, AudioBuffer<float>& out, int a, int bEnd)
{
    if (bEnd <= a) return;
    const int N = src.getNumSamples();
    const float* L = src.getReadPointer (0);
    const float* R = src.getReadPointer (src.getNumChannels() > 1 ? 1 : 0);
    float* oL = out.getWritePointer (0);
    float* oR = out.getWritePointer (1);
    const float master = pGain->load();
    const float atk = 1.f / jmax (1.f, pAttack->load() * 0.001f * (float) hostRate);
    const float rel = 1.f / jmax (1.f, pRelease->load() * 0.001f * (float) hostRate);

    for (int i = 0; i < kNumSlices; ++i)
    {
        auto& v = voices[(size_t) i];
        if (! v.on) continue;
        auto& s = slices[(size_t) i];
        const double st = s.start.load() * (double) N, en = s.end.load() * (double) N;
        const bool rev = s.reverse.load(), loop = s.mode.load() == 2;
        const double step = rev ? -v.rate : v.rate;
        const float g = s.gain.load() * v.vel * master;
        const double fadeLen = 64.0 * v.rate;

        for (int k = a; k < bEnd; ++k)
        {
            if (v.releasing) { v.env -= rel; if (v.env <= 0.f) { v.on = false; break; } }
            else if (v.env < 1.f) v.env = jmin (1.f, v.env + atk);

            if (rev ? v.pos <= st : v.pos >= en)
            {
                if (loop) v.pos = rev ? en : st; else { v.on = false; break; }
            }
            const int i0 = jlimit (0, N - 1, (int) v.pos);
            const int i1 = jmin (i0 + 1, N - 1);
            const float fr = (float) (v.pos - (double) i0);
            float e = v.env * g;
            if (! loop)                                 // short fade so slice ends never click
            {
                const double remain = rev ? v.pos - st : en - v.pos;
                if (remain < fadeLen) e *= (float) jmax (0.0, remain / fadeLen);
            }
            oL[k] += (L[i0] + (L[i1] - L[i0]) * fr) * e;
            oR[k] += (R[i0] + (R[i1] - R[i0]) * fr) * e;
            v.pos += step;
        }
        s.playPos.store (v.on ? (float) (v.pos / (double) N) : 0.f);
        s.active.store (v.on);
    }
}

void ChopSamplerProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    ScopedNoDenormals nd;
    buffer.clear();
    const int n = buffer.getNumSamples();
    keyboard.processNextMidiBuffer (midi, 0, n, true);

    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto bpm = pos->getBpm()) hostBpm.store (*bpm);

    std::shared_ptr<AudioBuffer<float>> b;
    { SpinLock::ScopedTryLockType l (lock); if (l.isLocked()) b = buf; }
    if (! b) return;
    const int base = (int) pBase->load();

    int done = 0;
    for (const auto meta : midi)
    {
        const int at = jlimit (done, n, meta.samplePosition);
        render (*b, buffer, done, at);
        done = at;
        handleMidi (meta.getMessage(), base, n);
    }
    render (*b, buffer, done, n);
}

// ---------------------------------------------------------------- sample + chops
bool ChopSamplerProcessor::loadFile (const File& f, bool chopAfter)
{
    std::unique_ptr<AudioFormatReader> r (formats.createReaderFor (f));
    if (r == nullptr || r->lengthInSamples <= 0 || r->lengthInSamples > (int64) (r->sampleRate * 60 * 20)) return false;
    const int len = (int) r->lengthInSamples;
    auto b = std::make_shared<AudioBuffer<float>> (2, len);
    r->read (b.get(), 0, len, 0, true, true);
    if (r->numChannels == 1) b->copyFrom (1, 0, *b, 0, 0, len);
    sampleFile = f;
    setBuffer (b, r->sampleRate, f.getFileNameWithoutExtension());
    if (chopAfter) chopEqual();
    return true;
}

void ChopSamplerProcessor::setBuffer (std::shared_ptr<AudioBuffer<float>> b, double rate, const String& name)
{
    { SpinLock::ScopedLockType l (lock); buf = std::move (b); }
    fileRate.store (rate); sampleName = name; ++sampleVersion;
}

void ChopSamplerProcessor::chopEqual (int n)
{
    n = jlimit (1, kNumSlices, n);
    for (int k = 0; k < kNumSlices; ++k)
    {
        slices[(size_t) k].start = k < n ? (float) k / n : 0.f;
        slices[(size_t) k].end   = k < n ? (float) (k + 1) / n : 0.f;
    }
}

void ChopSamplerProcessor::chopHits()
{
    auto b = getBuffer(); if (! b) return;
    const float* d = b->getReadPointer (0);
    const int N = b->getNumSamples(), w = jmax (1, (int) (fileRate.load() * 0.01));
    std::vector<float> en;
    for (int i = 0; i + w < N; i += w) { double s = 0; for (int j = 0; j < w; ++j) s += d[i + j] * d[i + j]; en.push_back ((float) (s / w)); }
    std::vector<double> on { 0.0 };
    int last = -99;
    for (int i = 3; i < (int) en.size(); ++i)
    {
        const float prev = (en[(size_t) i - 1] + en[(size_t) i - 2] + en[(size_t) i - 3]) / 3.f + 1e-6f;
        if (en[(size_t) i] > prev * 3.f && en[(size_t) i] > 1e-4f && i - last > 9)
        {
            if ((double) i * w > 0.05 * fileRate.load()) on.push_back ((double) i * w / N);
            last = i;
        }
    }
    if (on.size() < 2) { chopEqual(); return; }
    for (size_t k = 0; k < (size_t) kNumSlices; ++k)
    {
        slices[k].start = k < on.size() ? (float) on[k] : 0.f;
        slices[k].end   = k < on.size() ? (float) (k + 1 < on.size() ? on[k + 1] : 1.0) : 0.f;
    }
}

// Writes every slice as a MIDI note, laid out at its original position in the sample (timed with
// the host tempo), so dropping the clip into a piano roll replays the original loop.
bool ChopSamplerProcessor::writeMidiFile (const File& f)
{
    auto b = getBuffer(); if (! b) return false;
    const double dur = (double) b->getNumSamples() / fileRate.load();
    const double bpm = jmax (20.0, hostBpm.load());
    const int ppq = 960, base = rootNote();
    auto ticks = [&] (double norm) { return norm * dur * bpm / 60.0 * ppq; };

    MidiMessageSequence tempo, notes;
    tempo.addEvent (MidiMessage::tempoMetaEvent ((int) (60000000.0 / bpm)), 0);
    for (int i = 0; i < kNumSlices; ++i)
    {
        const double s = slices[(size_t) i].start.load(), e = slices[(size_t) i].end.load();
        if (e <= s || base + i > 127) continue;
        notes.addEvent (MidiMessage::noteOn (1, base + i, (uint8) 100), ticks (s));
        notes.addEvent (MidiMessage::noteOff (1, base + i), ticks (e) - 1.0);
    }
    notes.updateMatchedPairs();
    MidiFile mf; mf.setTicksPerQuarterNote (ppq); mf.addTrack (tempo); mf.addTrack (notes);
    f.deleteFile();
    FileOutputStream os (f);
    return os.openedOk() && mf.writeTo (os);
}

// ---------------------------------------------------------------- state (audio is embedded so projects stay portable)
void ChopSamplerProcessor::getStateInformation (MemoryBlock& dest)
{
    auto xml = apvts.copyState().createXml();
    auto* sx = xml->createNewChildElement ("SAMPLE");
    sx->setAttribute ("name", sampleName);
    sx->setAttribute ("path", sampleFile.getFullPathName());
    sx->setAttribute ("rate", fileRate.load());
    for (int i = 0; i < kNumSlices; ++i)
    {
        auto& s = slices[(size_t) i];
        auto* e = sx->createNewChildElement ("S");
        e->setAttribute ("i", i); e->setAttribute ("start", (double) s.start.load()); e->setAttribute ("end", (double) s.end.load());
        e->setAttribute ("pitch", (double) s.pitch.load()); e->setAttribute ("gain", (double) s.gain.load());
        e->setAttribute ("mode", s.mode.load()); e->setAttribute ("rev", s.reverse.load());
    }
    if (auto b = getBuffer())
        if (b->getNumSamples() <= fileRate.load() * 180.0)        // embed up to 3 minutes
        {
            MemoryBlock mb;
            {
                FlacAudioFormat flac;
                std::unique_ptr<AudioFormatWriter> w (flac.createWriterFor (new MemoryOutputStream (mb, false), fileRate.load(), 2, 16, {}, 0));
                if (w) w->writeFromAudioSampleBuffer (*b, 0, b->getNumSamples());
            }
            if (mb.getSize() > 0) sx->setAttribute ("audio", Base64::toBase64 (mb.getData(), mb.getSize()));
        }
    copyXmlToBinary (*xml, dest);
}

void ChopSamplerProcessor::setStateInformation (const void* data, int size)
{
    std::unique_ptr<XmlElement> xml (getXmlFromBinary (data, size));
    if (xml == nullptr) return;
    std::unique_ptr<XmlElement> sx;
    if (auto* c = xml->getChildByName ("SAMPLE")) { sx = std::make_unique<XmlElement> (*c); xml->removeChildElement (c, true); }
    if (xml->hasTagName (apvts.state.getType())) apvts.replaceState (ValueTree::fromXml (*xml));
    if (sx == nullptr) return;

    bool ok = false;
    MemoryBlock mb;
    if (sx->hasAttribute ("audio") && mb.fromBase64Encoding (sx->getStringAttribute ("audio")))
    {
        FlacAudioFormat flac;
        std::unique_ptr<AudioFormatReader> r (flac.createReaderFor (new MemoryInputStream (mb, true), true));
        if (r != nullptr && r->lengthInSamples > 0)
        {
            const int len = (int) r->lengthInSamples;
            auto b = std::make_shared<AudioBuffer<float>> (2, len);
            r->read (b.get(), 0, len, 0, true, true);
            if (r->numChannels == 1) b->copyFrom (1, 0, *b, 0, 0, len);
            setBuffer (b, r->sampleRate, sx->getStringAttribute ("name"));
            sampleFile = File (sx->getStringAttribute ("path"));
            ok = true;
        }
    }
    if (! ok) { File f (sx->getStringAttribute ("path")); if (f.existsAsFile()) ok = loadFile (f, false); }
    if (! ok) return;
    for (auto* e : sx->getChildIterator())
    {
        const int i = e->getIntAttribute ("i", -1);
        if (i < 0 || i >= kNumSlices) continue;
        auto& s = slices[(size_t) i];
        s.start = (float) e->getDoubleAttribute ("start"); s.end = (float) e->getDoubleAttribute ("end");
        s.pitch = (float) e->getDoubleAttribute ("pitch"); s.gain = (float) e->getDoubleAttribute ("gain", 1.0);
        s.mode = e->getIntAttribute ("mode"); s.reverse = e->getBoolAttribute ("rev");
    }
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ChopSamplerProcessor(); }
