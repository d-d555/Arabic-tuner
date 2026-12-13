#include "PluginProcessor.h"
#include <cmath>
#include <algorithm>

namespace
{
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
        juce::NormalisableRange<float> (0.0f, 1.0f), 0.3f));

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

void ArabicTunerProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    detectBuf.assign ((size_t) detectSize, 0.0f);
    detectPos = 0;
    currentRatio = 1.0f;
    targetRatio = 1.0f;
    smoothedHz = 0.0f;
    heldTargetHz = 0.0f;
    unvoicedCount = 0;

    using RB = RubberBand::RubberBandStretcher;
    const RB::Options options = RB::OptionProcessRealTime
                              | RB::OptionPitchHighConsistency
                              | RB::OptionFormantPreserved;

    stretcher = std::make_unique<RB> ((size_t) sampleRate, 1, options);
    stretcher->setMaxProcessSize ((size_t) samplesPerBlock);
    stretcher->setPitchScale (1.0);
    stretcher->setTimeRatio (1.0);

    latency = juce::jlimit (0, dryRingSize - 1, (int) stretcher->getLatency());
    setLatencySamples (latency);

    inBuf.assign ((size_t) samplesPerBlock, 0.0f);
    tmpOut.assign (4096, 0.0f);
    outFifo.assign ((size_t) fifoSize, 0.0f);
    fifoCount = 0;
    dryRing.assign ((size_t) dryRingSize, 0.0f);
    dryPos = 0;
}

// Autocorrelation pitch detector with normalisation and parabolic refinement.
// Returns 0 when no clear pitch is found.
float ArabicTunerProcessor::detectPitch()
{
    const int minLag = (int) (sr / 800.0);
    const int maxLag = (int) (sr / 70.0);
    if (maxLag >= detectSize / 2) return 0.0f;

    double energy = 0.0;
    for (int i = 0; i < detectSize; ++i)
        energy += (double) detectBuf[(size_t) i] * detectBuf[(size_t) i];
    if (energy < 1.0e-2) return 0.0f;

    std::vector<double> corr ((size_t) maxLag + 2, 0.0);
    const int usable = detectSize - maxLag - 1;

    double e0 = 0.0;
    for (int i = 0; i < usable; ++i)
        e0 += (double) detectBuf[(size_t) i] * detectBuf[(size_t) i];

    for (int lag = minLag; lag <= maxLag; ++lag)
    {
        double sum = 0.0, e1 = 0.0;
        for (int i = 0; i < usable; ++i)
        {
            sum += (double) detectBuf[(size_t) i] * detectBuf[(size_t) (i + lag)];
            e1  += (double) detectBuf[(size_t) (i + lag)] * detectBuf[(size_t) (i + lag)];
        }
        corr[(size_t) lag] = sum / std::sqrt (e0 * e1 + 1.0e-9);
    }

    double best = 0.0;
    for (int lag = minLag + 1; lag < maxLag; ++lag)
        if (corr[(size_t) lag] > best) best = corr[(size_t) lag];

    if (best < 0.55) return 0.0f;

    int bestLag = 0;
    for (int lag = minLag + 1; lag < maxLag; ++lag)
    {
        const double c = corr[(size_t) lag];
        if (c > 0.9 * best && c >= corr[(size_t) lag - 1] && c >= corr[(size_t) lag + 1])
        {
            bestLag = lag;
            break;
        }
    }
    if (bestLag == 0) return 0.0f;

    double l = bestLag;
    const double a = corr[(size_t) bestLag - 1];
    const double b = corr[(size_t) bestLag];
    const double c = corr[(size_t) bestLag + 1];
    const double denom = (a - 2.0 * b + c);
    if (std::abs (denom) > 1.0e-9)
        l += 0.5 * (a - c) / denom;

    return (float) (sr / l);
}

// Finds the nearest note of the chosen maqam, in any octave.
float ArabicTunerProcessor::snapToMaqam (float hz) const
{
    const int maqamIndex = (int) apvts.getRawParameterValue ("maqam")->load();
    const int root = (int) apvts.getRawParameterValue ("root")->load();
    const auto& steps = maqamList()[(size_t) maqamIndex].steps;

    const double semisFromA4 = 12.0 * std::log2 ((double) hz / 440.0);
    const double rootSemisFromA4 = (double) root - 9.0;
    double quarterPos = (semisFromA4 - rootSemisFromA4) * 2.0;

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

void ArabicTunerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    auto* data = buffer.getWritePointer (0);
    const int n = buffer.getNumSamples();

    if (stretcher == nullptr) return;
    if ((int) inBuf.size() < n) inBuf.resize ((size_t) n);

    const float speed = apvts.getRawParameterValue ("speed")->load();
    const float mix   = apvts.getRawParameterValue ("mix")->load();

    // Gentle glide per sample; converted to a per-block step below.
    const float glide = 0.00005f + speed * speed * 0.003f;

    // 1. Pitch detection, sample by sample (same logic as before).
    for (int i = 0; i < n; ++i)
    {
        const float in = data[i];
        inBuf[(size_t) i] = in;

        detectBuf[(size_t) detectPos++] = in;
        if (detectPos >= detectSize)
        {
            std::copy (detectBuf.begin() + 512, detectBuf.end(), detectBuf.begin());
            detectPos = detectSize - 512;

            float hz = detectPitch();
            if (hz > 0.0f)
            {
                unvoicedCount = 0;

                if (smoothedHz <= 0.0f)
                    smoothedHz = hz;
                else
                {
                    const float semiJump = std::abs (12.0f * std::log2 (hz / smoothedHz));
                    if (semiJump < 3.0f)
                        smoothedHz += (hz - smoothedHz) * 0.35f;
                    else
                        smoothedHz = hz;
                }

                const float candidate = snapToMaqam (smoothedHz);
                if (heldTargetHz <= 0.0f)
                    heldTargetHz = candidate;
                else if (std::abs (candidate - heldTargetHz) > 1.0f)
                {
                    const float distToHeld = std::abs (12.0f * std::log2 (smoothedHz / heldTargetHz));
                    const float distToNew  = std::abs (12.0f * std::log2 (smoothedHz / candidate));
                    if (distToNew + 0.15f < distToHeld)
                        heldTargetHz = candidate;
                }

                targetRatio = juce::jlimit (0.7f, 1.4f, heldTargetHz / smoothedHz);
            }
            else
            {
                if (++unvoicedCount > 3)
                {
                    targetRatio = 1.0f;
                    smoothedHz = 0.0f;
                    heldTargetHz = 0.0f;
                }
            }
        }
    }

    // 2. Smooth the ratio once per block and give it to Rubber Band.
    const float blockGlide = 1.0f - std::pow (1.0f - glide, (float) n);
    currentRatio += (targetRatio - currentRatio) * blockGlide;
    stretcher->setPitchScale ((double) currentRatio);

    // 3. Feed the block and collect whatever output is ready.
    const float* inPtr[1] = { inBuf.data() };
    stretcher->process (inPtr, (size_t) n, false);

    int avail;
    while ((avail = stretcher->available()) > 0)
    {
        const int chunk = std::min (avail, (int) tmpOut.size());
        float* outPtr[1] = { tmpOut.data() };
        const int got = (int) stretcher->retrieve (outPtr, (size_t) chunk);
        if (got <= 0) break;
        const int room = fifoSize - fifoCount;
        const int take = std::min (got, room);
        std::copy (tmpOut.begin(), tmpOut.begin() + take, outFifo.begin() + fifoCount);
        fifoCount += take;
    }

    // 4. Pop n samples from the FIFO (zeros if not ready yet) and mix with delayed dry.
    for (int i = 0; i < n; ++i)
    {
        dryRing[(size_t) dryPos] = inBuf[(size_t) i];
        const int readPos = (dryPos - latency + dryRingSize) % dryRingSize;
        const float dry = dryRing[(size_t) readPos];
        dryPos = (dryPos + 1) % dryRingSize;

        const float wet = (i < fifoCount) ? outFifo[(size_t) i] : 0.0f;
        data[i] = dry * (1.0f - mix) + wet * mix;
    }

    const int used = std::min (n, fifoCount);
    std::move (outFifo.begin() + used, outFifo.begin() + fifoCount, outFifo.begin());
    fifoCount -= used;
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

juce::AudioProcessorEditor* ArabicTunerProcessor::createEditor()
{
    return new juce::GenericAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ArabicTunerProcessor();
}
