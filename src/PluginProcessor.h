#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "dsp/LoudnessMeter.h"
#include "dsp/SpectrumEngine.h"
#include "dsp/WaveformHistory.h"
#include "dsp/Audition.h"
#include "dsp/ReferencePlayer.h"
#include "dsp/Monitor.h"
#include "Layout.h"

namespace af
{

/** View settings. These are deliberately not host parameters: an analyser has
    nothing to automate, so they are simply saved with the plugin state. */
enum Setting
{
    sTheme = 0, sStyle, sGlow, sFps, sTooltips,
    sFft, sChannels, sSpeed, sSmooth, sTilt, sRange, sPeakHold, sRefMatch,
    sFieldStyle, sAutoRotate,
    sTarget, sResetOnPlay,
    sWaveColour, sScopeTime, sVuRef, sMeterScale, sLowFreq, sHistorySpan, sCheckProfile, sTonalTarget,
    sShowSpectrum, sShowField, sShowWaveform, sShowScope, sShowSpectrogram, sShowVu,
    sShowHistory, sShowLevels, sShowStats, sShowStreaming, sShowGonio, sShowPhase,
    sShowChecks, sShowDynamics, sShowTonal, sShowCompare,
    sPopTop,
    sCount
};

struct SettingInfo
{
    const char* id;
    const char* label;
    const char* section;
    juce::StringArray options;
    int defaultIndex;
};

const std::array<SettingInfo, sCount>& settingInfos();

class Workspace;

} // namespace af

//==============================================================================
class FrequenSeeProcessor final : public juce::AudioProcessor
{
public:
    FrequenSeeProcessor();
    ~FrequenSeeProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    using juce::AudioProcessor::processBlock;
    using juce::AudioProcessor::processBlockBypassed;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                         { return true; }

    const juce::String getName() const override             { return "FrequenSee"; }
    bool acceptsMidi() const override                       { return false; }
    bool producesMidi() const override                      { return false; }
    double getTailLengthSeconds() const override            { return 0.0; }

    int getNumPrograms() override                           { return 1; }
    int getCurrentProgram() override                        { return 0; }
    void setCurrentProgram (int) override                   {}
    const juce::String getProgramName (int) override        { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==============================================================================
    int  getSetting (af::Setting s) const noexcept          { return settings[(size_t) s].load (std::memory_order_relaxed); }
    void setSetting (af::Setting s, int index) noexcept;

    af::LoudnessMeter meter;
    af::AnalysisFifo fifo;
    af::WaveformHistory waveform;
    af::Audition audition;   // normalisation preview: never saved, off whenever no window is open

    /** Level-matched A/B: while `listenReference` is on, the output crossfades
        to the reference file at `referenceGainDb` (off whenever no window is open). */
    af::ReferencePlayer referencePlayer;
    std::atomic<bool> listenReference { false };
    std::atomic<float> referenceGainDb { 0.0f };

    /** Listening aids: mono, side, one channel, band solo (off whenever no window is open). */
    af::Monitor monitor;

    std::atomic<bool> editorOpen { false };
    std::atomic<double> analysisRate { 48000.0 };
    std::atomic<int> stateVersion { 0 };   // bumped when a host restores state
    int editorWidth = 1040, editorHeight = 640;
    /** Guards layout, reference, editor size and pop-out positions: hosts
        may save or restore state from a thread other than the message thread. */
    juce::CriticalSection stateLock;

    af::PanelLayout layout = af::PanelLayout::defaults();

    /** The views and their pop-out windows. Lives while the editor or any
        pop-out window is open, so pop-outs outlast the plugin window. */
    std::unique_ptr<af::Workspace> workspace;
    void releaseWorkspaceIfUnused();
    std::array<juce::Rectangle<int>, af::numPanels> popoutBounds;   // last position of each pop-out

    /** Captured reference spectrum, saved with the project (message thread only). */
    std::vector<float> reference;
    juce::String referenceName;
    float referenceLufs = -120.0f;
    juce::String referencePath;   // the file it came from, for A/B playback; empty when captured
    af::SpectrumEngine::BandProfile referenceProfile;
    bool hasReferenceProfile = false;

private:
    void analyse (const juce::AudioBuffer<float>&) noexcept;
    juce::SmoothedValue<float> auditionGain { 1.0f };
    juce::SmoothedValue<float> abMix { 0.0f };       // 0 = this track, 1 = the reference
    juce::AudioBuffer<float> referenceScratch;
    double currentRate = 48000.0;
    void mixReference (juce::AudioBuffer<float>&) noexcept;

    std::array<std::atomic<int>, af::sCount> settings;
    bool wasPlaying = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FrequenSeeProcessor)
};
