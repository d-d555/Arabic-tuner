#include "PluginProcessor.h"
#include <cmath>

namespace
{
    // Each maqam is listed as steps above the root, in quarter tones (24 = one octave).
    // A quarter tone is 50 cents, so 1 step = 50 cents.
    struct Maqam { const char* name; std::vector<int> steps; };

    const std::vector<Maqam>& maqamList()
    {
        static const std::vector<Maqam> list = {
            { "Rast",     { 0, 4, 7, 10, 14, 18, 21 } },
            { "Bayati",   { 0, 3, 6, 10, 14, 16, 20 } },
            { "Sika",     { 0, 3, 7, 10, 13, 17, 21 } },
            { "Hijaz",    { 0, 2, 8, 10, 14, 16, 20 } },
            { "Saba",     { 0, 3, 6, 8, 12, 16, 20 } },
            { "Nahawand", { 0, 4, 6, 10, 14, 16, 20 } },
            { "Ajam",     { 0, 4, 8, 10, 14, 18, 22 } },
            { "Kurd",     { 0, 2, 6, 10, 14, 16, 20 } },
            { "Major (Western)", { 0, 4, 8, 10, 14, 18, 22 } },
            { "Chromatic (off)", { 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22 } }
        };
        return list;
    }
}

const juce::StringArray& ArabicTunerProcessor::maqamNames()
{
    static juce::StringArray names;
    if (names.isEmpty())
        for (auto& m : maqamList())
            names.add (m.name);
    return names;
}

juce::AudioProcessorValueTreeState::ParameterLayout ArabicTunerProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "maqam", 1 }, "Maqam", maqamNames(), 0));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "root", 1 }, "Root note",
        juce::StringArray { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" }, 2));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "speed", 1 }, "Retune speed",
        juce::NormalisableRange<float> (0.0f, 1.0f), 0.5f));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "mix", 1 }, "Mix",
        juce::NormalisableRange<float> (0.0f, 1.0f), 1.0f));

    return layout;
}

ArabicTunerProcessor::ArabicTunerProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::mono(), true)
                          .withOutput ("Output", juce::AudioChannelSet::mono(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
}

bool ArabicTunerProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainInputChannelSet() == juce::AudioChannelSet::mono()
        && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::mono();
}

void ArabicTunerProcessor::prepareToPlay (double sampleRate, int)
{
    sr = sampleRate;
    detectBuf.assign ((size_t) detectSize, 0.0f);
    ring.assign ((size_t) ringSize, 0.0f);
    detectPos = 0;
    writePos = 0;
    phase = 0.0f;
    currentRatio = 1.0f;
    targetRatio = 1.0f;
}

// Simple autocorrelation pitch detector. Returns 0 when no clear pitch is found.
float ArabicTunerProcessor::detectPitch()
{
    const int minLag = (int) (sr / 800.0);   // highest pitch: 800 Hz
    const int maxLag = (int) (sr / 70.0);    // lowest pitch: 70 Hz
    if (maxLag >= detectSize / 2) return 0.0f;

    double energy = 0.0;
    for (int i = 0; i < detectSize; ++i)
        energy += (double) detectBuf[(size_t) i] * detectBuf[(size_t) i];
    if (energy < 1.0e-3) return 0.0f;

    double best = 0.0;
    int bestLag = 0;
    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        double sum = 0.0;
        for (int i = 0; i < detectSize - lag; ++i)
            sum += (double) detectBuf[(size_t) i] * detectBuf[(size_t) (i + lag)];
        if (sum > best) { best = sum; bestLag = lag; }
    }

    if (bestLag == 0 || best < 0.3 * energy) return 0.0f;   // not a clear voiced sound
    return (float) (sr / (double) bestLag);
}

// Finds the nearest note of the chosen maqam, in any octave.
float ArabicTunerProcessor::snapToMaqam (float hz) const
{
    const int maqamIndex = (int) apvts.getRawParameterValue ("maqam")->load();
    const int root = (int) apvts.getRawParameterValue ("root")->load();
    const auto& steps = maqamList()[(size_t) maqamIndex].steps;

    // Position in quarter tones relative to the root, with A4 = 440 Hz as reference.
    const double semisFromA4 = 12.0 * std::log2 ((double) hz / 440.0);
    const double rootSemisFromA4 = (double) root - 9.0;          // C = -9, A = 0
    double quarterPos = (semisFromA4 - rootSemisFromA4) * 2.0;   // quarter tones above the root note

    double bestPos = quarterPos;
    double bestDist = 1.0e9;
    const int octave = (int) std::floor (quarterPos / 24.0);
    for (int o = octave - 1; o <= octave + 1; ++o)
        for (int s : steps)
        {
            double candidate = (double) (o * 24 + s);
            double d = std::abs (candidate - quarterPos);
            if (d < bestDist) { bestDist = d; bestPos = candidate; }
        }

    const double targetSemis = rootSemisFromA4 + bestPos / 2.0;
    return (float) (440.0 * std::pow (2.0, targetSemis / 12.0));
}

float ArabicTunerProcessor::readTap (float delaySamples) const
{
    float readPos = (float) writePos - delaySamples;
    while (readPos < 0.0f) readPos += (float) ringSize;
    int i0 = (int) readPos;
    float frac = readPos - (float) i0;
    int i1 = (i0 + 1) % ringSize;
    return ring[(size_t) i0] * (1.0f - frac) + ring[(size_t) i1] * frac;
}

void ArabicTunerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    auto* data = buffer.getWritePointer (0);
    const int n = buffer.getNumSamples();

    const float speed = apvts.getRawParameterValue ("speed")->load();
    const float mix   = apvts.getRawParameterValue ("mix")->load();
    const float smooth = 0.0005f + (1.0f - speed) * 0.0005f;   // higher speed = faster glide
    const float glide = 1.0f - std::pow (1.0f - smooth * 8.0f * (0.2f + speed * 4.0f), 1.0f);

    const float windowSamples = 2048.0f;   // length of the grain window

    for (int i = 0; i < n; ++i)
    {
        const float in = data[i];

        // Fill the detection buffer; when full, detect the pitch and choose a target ratio.
        detectBuf[(size_t) detectPos++] = in;
        if (detectPos >= detectSize)
        {
            float hz = detectPitch();
            if (hz > 0.0f)
                targetRatio = juce::jlimit (0.5f, 2.0f, snapToMaqam (hz) / hz);
            else
                targetRatio = 1.0f;
            detectPos = 0;
        }

        currentRatio += (targetRatio - currentRatio) * glide;

        ring[(size_t) writePos] = in;

        // Two overlapping taps with a triangular crossfade (simple pitch shifter).
        phase += (1.0f - currentRatio) / windowSamples;
        while (phase >= 1.0f) phase -= 1.0f;
        while (phase < 0.0f) phase += 1.0f;
        float phase2 = phase + 0.5f;
        if (phase2 >= 1.0f) phase2 -= 1.0f;

        float gain1 = 1.0f - std::abs (2.0f * phase - 1.0f);
        float gain2 = 1.0f - std::abs (2.0f * phase2 - 1.0f);

        float shifted = readTap (phase * windowSamples + 1.0f) * gain1
                      + readTap (phase2 * windowSamples + 1.0f) * gain2;

        writePos = (writePos + 1) % ringSize;
        data[i] = in * (1.0f - mix) + shifted * mix;
    }
}

void ArabicTunerProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void ArabicTunerProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

// ---- Simple editor: the host's generic controls are used for the parameters ----
juce::AudioProcessorEditor* ArabicTunerProcessor::createEditor()
{
    return new juce::GenericAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ArabicTunerProcessor();
}
