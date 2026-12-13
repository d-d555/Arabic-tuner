#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <vector>
#include <memory>
#include <rubberband/RubberBandStretcher.h>

class ArabicTunerProcessor : public juce::AudioProcessor
{
public:
    ArabicTunerProcessor();
    ~ArabicTunerProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Arabic Tuner"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static const juce::StringArray& maqamNames();

private:
    // Pitch detection (autocorrelation) and shifting (Rubber Band)
    static constexpr int detectSize = 2048;
    static constexpr int dryRingSize = 1 << 15;
    static constexpr int fifoSize = 1 << 15;

    double sr = 44100.0;
    std::vector<float> detectBuf;
    int detectPos = 0;
    float currentRatio = 1.0f;
    float targetRatio = 1.0f;
    float smoothedHz = 0.0f;
    float heldTargetHz = 0.0f;
    int unvoicedCount = 0;

    std::unique_ptr<RubberBand::RubberBandStretcher> stretcher;
    std::vector<float> inBuf;
    std::vector<float> tmpOut;
    std::vector<float> outFifo;
    int fifoCount = 0;
    std::vector<float> dryRing;
    int dryPos = 0;
    int latency = 0;

    float detectPitch();
    float snapToMaqam (float hz) const;
};
