#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <vector>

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
    // Pitch detection (autocorrelation) and shifting (two overlapping delay taps)
    static constexpr int detectSize = 2048;
    static constexpr int ringSize = 1 << 15;

    double sr = 44100.0;
    std::vector<float> detectBuf;
    int detectPos = 0;
    float currentRatio = 1.0f;
    float targetRatio = 1.0f;
    float smoothedHz = 0.0f;
    float heldTargetHz = 0.0f;
    int unvoicedCount = 0;

    std::vector<float> ring;
    int writePos = 0;
    float phase = 0.0f;

    float detectPitch();
    float snapToMaqam (float hz) const;
    float readTap (float delaySamples) const;
};
