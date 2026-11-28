#pragma once

#include <tracktion_engine/tracktion_engine.h>

#include <functional>
#include <memory>
#include <optional>

namespace carthage::exporting
{
    /** Export (brief, feature 8; W43): Cmd+R renders the mix, after every channel, the
        Pre-Master and master with their plugins, to WAV (16-bit, 24-bit, 32-bit float) or FLAC
        (16-bit, 24-bit). It renders the loop region when there is one, otherwise the project from
        its first sound to its last, letting reverbs and delays ring out until they fall silent.
        The metronome is never in an export. */
    enum class Format { wav16, wav24, wav32Float, flac16, flac24 };

    inline constexpr Format formats[] = { Format::wav16, Format::wav24, Format::wav32Float, Format::flac16, Format::flac24 };

    /** "24-bit WAV", and the file's extension ("wav"). */
    juce::String describe (Format);
    juce::String extensionOf (Format);
    int bitDepthOf (Format);

    /** The sample rates an export may use (the brief's range), and how each reads. */
    inline constexpr double sampleRates[] = { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };

    /** What gets exported and why. */
    struct Range
    {
        tracktion::TimeRange time;
        bool isLoopRegion = false;
    };

    /** The loop region if the edit has one; else from the first clip's start to the last clip's
        end; nothing if the edit has no clips. */
    std::optional<Range> rangeOf (tracktion::Edit&);

    /** How long before the range the render starts; that much is cut off again (see parametersFor). */
    inline constexpr double leadInSeconds = 0.01;

    /** How long a whole-project export may ring on after the last clip ends, at most. */
    inline constexpr double tailSeconds = 10.0;

    struct Settings
    {
        Format format = Format::wav24;
        double sampleRate = 48000.0;
    };

    /** The render's parameters: every track (lanes play through channels and the Pre-Master), every
        plugin including master's, no dither, no normalising. A whole-project export gets a tail
        that stops when the sound does; a loop region is exported exactly. */
    tracktion::Renderer::Parameters parametersFor (tracktion::Edit&, const Range&, const Settings&, const juce::File& destination);

    /** Renders on the calling thread and returns when the file is written: for tests and the
        bench. The app uses start(). */
    juce::Result render (tracktion::Edit&, const Range&, const Settings&, const juce::File& destination);

    class StemsJob;

    /** A running export: its progress (0 to 1) can be read from any thread, cancel() stops it
        (the file is then removed), and destroying it cancels it too. */
    class Job
    {
    public:
        ~Job();
        float getProgress() const;
        void cancel();

    private:
        friend std::unique_ptr<Job> start (tracktion::Edit&, const Range&, const Settings&, const juce::File&,
                                           std::function<void (juce::Result)>);
        Job() = default;
        std::shared_ptr<tracktion::EditRenderer::Handle> handle;
        std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    };

    /** Starts rendering on a thread of its own (heavy work never runs on the message thread);
        `finished` is called on the message thread with the outcome. Playback stops first: the
        render takes the edit's graph while it runs. */
    std::unique_ptr<Job> start (tracktion::Edit&, const Range&, const Settings&, const juce::File& destination,
                                std::function<void (juce::Result)> finished);

    //==============================================================================================
    /** Stems (5g, W72): one file per channel that plays into the Pre-Master or master, after its
        fader, plugins and sends but before the Pre-Master's and master's processing. What plays
        into a channel (lanes, other channels, sends) is part of its stem, so the stems add up to
        the mix before the master chain. Each stem is a render of its own: the channel's output goes
        straight out for it, everything else stays silent but keeps feeding it, and delay
        compensation keeps every stem in time with the others. */

    /** The channels that get a stem: those playing into the Pre-Master or master that sound. */
    std::vector<tracktion::AudioTrack*> stemChannels (tracktion::Edit&);

    /** "03 Guitar.wav" in `folder`: the channel's number and name. */
    juce::File stemFileFor (const juce::File& folder, tracktion::Edit&, const tracktion::AudioTrack& channel, const Settings&);

    /** One stem, on the calling thread (tests and the bench). Message thread: the routing changes
        for the render and is put back after it. */
    juce::Result renderStem (tracktion::Edit&, tracktion::AudioTrack& channel, const Range&, const Settings&, const juce::File& destination);

    /** Every stem into `folder`, one after another, each rendered on a thread of its own; the
        routing changes on the message thread for each and is put back. `finished` gets the
        outcome and how many stems were written. Destroying the job cancels it. */
    class StemsJob
    {
    public:
        ~StemsJob();
        float getProgress() const;
        void cancel();
        int done() const noexcept   { return written; }

    private:
        friend std::unique_ptr<StemsJob> startStems (tracktion::Edit&, const Range&, const Settings&, const juce::File&,
                                                     std::function<void (juce::Result, int)>);
        StemsJob() = default;
        void next();

        tracktion::Edit* edit = nullptr;
        Range range;
        Settings settings;
        juce::File folder;
        std::function<void (juce::Result, int)> onFinished;
        std::vector<tracktion::EditItemID> channels;
        size_t index = 0;
        int written = 0;
        bool cancelled = false;
        std::shared_ptr<tracktion::EditRenderer::Handle> handle;
        std::unique_ptr<struct StemRouting> routing;
        std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    };

    std::unique_ptr<StemsJob> startStems (tracktion::Edit&, const Range&, const Settings&, const juce::File& folder,
                                          std::function<void (juce::Result, int)> finished);
}
