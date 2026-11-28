// Stems (5g, W72): one file per channel playing into the mix, before the Pre-Master and master.
#include <engine/AudioFormats.h>
#include <engine/Editing.h>
#include <engine/Export.h>
#include <engine/Mixer.h>

using namespace carthage;

namespace
{
    struct Headless final : tracktion::EngineBehaviour
    {
        bool autoInitialiseDeviceManager() override   { return false; }
    };

    juce::File makeSound (const juce::File& folder, const juce::String& name, float seed)
    {
        const auto file = folder.getChildFile (name + ".wav");
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::FileOutputStream> (file);
        auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24));
        juce::AudioBuffer<float> b (1, 96000);

        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const auto t = static_cast<float> (i) / 48000.0f;
            b.setSample (0, i, ((i % 4800) < 8 ? 0.3f : 0.0f) + 0.15f * std::sin (juce::MathConstants<float>::twoPi * (seed + 300.0f * t) * t));
        }

        writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        return file;
    }

    juce::AudioBuffer<float> read (const juce::File& f, int skip = 0)
    {
        juce::AudioFormatManager formats;
        audio::registerReadable (formats);
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
        const auto length = r != nullptr ? static_cast<int> (r->lengthInSamples) - skip : 0;
        juce::AudioBuffer<float> b (2, juce::jmax (0, length));
        b.clear();

        if (r != nullptr && length > 0)
            r->read (&b, 0, length, skip, true, true);

        return b;
    }

    /** The mix before master, rendered another way: no Pre-Master (channels straight to master)
        and master's processing left out. Its file keeps the export's lead-in. */
    juce::Result renderMixBeforeMaster (tracktion::Edit& edit, const exporting::Range& range, const exporting::Settings& settings, const juce::File& file)
    {
        const tracktion::Edit::ScopedRenderStatus status (edit, true);
        auto p = exporting::parametersFor (edit, range, settings, file);
        p.destFile = file;
        p.useMasterPlugins = false;
        auto task = tracktion::render_utils::createRenderTask (p, "Mix", nullptr, nullptr);

        if (task == nullptr)
            return juce::Result::fail ("no task");

        while (task->runJob() == juce::ThreadPoolJob::jobNeedsRunningAgain)
            ;

        return file.existsAsFile() ? juce::Result::ok() : juce::Result::fail ("nothing written");
    }
}

class StemsTests final : public juce::UnitTest
{
public:
    StemsTests() : juce::UnitTest ("Stems", "engine") {}

    void runTest() override
    {
        juce::TemporaryFile holder;
        const auto& folder = holder.getFile();
        folder.createDirectory();

        tracktion::Engine engine ("CarthageStemsTests", nullptr, std::make_unique<Headless>());
        engine.getPluginManager().createBuiltInType<tracktion::LatencyPlugin>();   // tests only

        auto edit = tracktion::createEmptyEdit (engine, folder.getChildFile ("Stems.tracktionedit"));
        editing::useConsistentFilePaths (*edit);
        editing::prepareMix (*edit, true);
        edit->clickTrackEnabled = false;
        const auto lanes = editing::lanes (*edit);
        const auto ch = editing::channels (*edit);

        // A on channel 1 (which delays its sound by 10 ms), B on channel 2, which also sends to
        // channel 5, a bus; channel 3 plays into channel 4, which has nothing of its own.
        auto* a = editing::insertFile (*edit, lanes[0], makeSound (folder, "A", 200.0f), 0.0);
        auto* b = editing::insertFile (*edit, lanes[1], makeSound (folder, "B", 500.0f), 0.0);
        auto* c = editing::insertFile (*edit, lanes[2], makeSound (folder, "C", 800.0f), 0.0);
        expect (a != nullptr && b != nullptr && c != nullptr);
        editing::routeSample (*a, ch[0]);
        editing::routeSample (*b, ch[1]);
        editing::routeSample (*c, ch[2]);
        expect (editing::addSend (*ch[1], *ch[4], -6.0f).wasOk());
        expect (editing::setOutput (*ch[2], ch[3]).wasOk());

        auto latency = edit->getPluginCache().createNewPlugin (tracktion::LatencyPlugin::xmlTypeName, {});
        dynamic_cast<tracktion::LatencyPlugin*> (latency.get())->latencyTimeSeconds = 0.01f;
        editing::placeInsert (editing::pluginListOf (*edit, ch[0]), -1, latency);
        edit->dispatchPendingUpdatesSynchronously();
        editing::syncMix (*edit, nullptr);
        edit->dispatchPendingUpdatesSynchronously();

        editing::setLoopRegion (*edit, 0.0, 4.0);
        const auto range = exporting::rangeOf (*edit);
        expect (range.has_value());

        if (! range.has_value())
            return;

        const exporting::Settings settings { exporting::Format::wav32Float, 48000.0 };

        beginTest ("The stems are the channels that play into the mix and sound");
        const auto stems = exporting::stemChannels (*edit);
        juce::StringArray names;

        for (auto* s : stems)
            names.add (s->getName());

        logMessage ("stems: " + names.joinIntoString (", "));
        expect (std::find (stems.begin(), stems.end(), ch[0]) != stems.end(), "channel 1");
        expect (std::find (stems.begin(), stems.end(), ch[1]) != stems.end(), "channel 2");
        expect (std::find (stems.begin(), stems.end(), ch[3]) != stems.end(), "channel 4, which channel 3 plays into");
        expect (std::find (stems.begin(), stems.end(), ch[4]) != stems.end(), "channel 5, the bus channel 2 sends to");
        expect (std::find (stems.begin(), stems.end(), ch[2]) == stems.end(), "not channel 3: it is in channel 4's stem");
        expect (std::find (stems.begin(), stems.end(), ch[5]) == stems.end(), "not an empty channel");

        beginTest ("Rendered, the stems add up to the mix before master, sample for sample");
        juce::AudioBuffer<float> sum;
        std::vector<std::pair<tracktion::AudioTrack*, juce::String>> outputsBefore;

        for (auto* t : tracktion::getAudioTracks (*edit))
            outputsBefore.emplace_back (t->getOutput().getDestinationTrack(), t->getOutput().getOutputDeviceID());

        for (auto* s : stems)
        {
            const auto file = exporting::stemFileFor (folder.getChildFile ("Stems"), *edit, *s, settings);
            file.getParentDirectory().createDirectory();
            const auto r = exporting::renderStem (*edit, *s, *range, settings, file);
            expect (r.wasOk(), r.getErrorMessage());
            const auto stem = read (file);

            if (sum.getNumSamples() == 0)
            {
                sum.setSize (2, stem.getNumSamples());
                sum.clear();
            }

            for (int c2 = 0; c2 < 2; ++c2)
                sum.addFrom (c2, 0, stem, c2, 0, juce::jmin (sum.getNumSamples(), stem.getNumSamples()));
        }

        {
            bool same = true;
            size_t i = 0;

            for (auto* t : tracktion::getAudioTracks (*edit))
            {
                same = same && i < outputsBefore.size() && outputsBefore[i].first == t->getOutput().getDestinationTrack()
                            && outputsBefore[i].second == t->getOutput().getOutputDeviceID();
                ++i;
            }

            expect (same, "the routing is put back after the render");
        }
        expect (folder.getChildFile ("Stems").getChildFile ("01 " + ch[0]->getName() + ".wav").existsAsFile(), "named by number and name");

        editing::setUsesPreMaster (*edit, false);   // the reference: channels straight to master
        editing::syncMix (*edit, nullptr);
        edit->dispatchPendingUpdatesSynchronously();
        const auto mixFile = folder.getChildFile ("Mix before master.wav");
        expect (renderMixBeforeMaster (*edit, *range, settings, mixFile).wasOk());
        const auto mix = read (mixFile, static_cast<int> (std::lround (exporting::leadInSeconds * settings.sampleRate)));

        float worst = 0.0f, peak = 0.0f;

        for (int c2 = 0; c2 < 2; ++c2)
            for (int i = 0; i < juce::jmin (mix.getNumSamples(), sum.getNumSamples()); ++i)
            {
                worst = juce::jmax (worst, std::abs (mix.getSample (c2, i) - sum.getSample (c2, i)));
                peak = juce::jmax (peak, std::abs (mix.getSample (c2, i)));
            }

        const auto db = juce::Decibels::gainToDecibels (worst / juce::jmax (peak, 1.0e-9f), -200.0f);
        logMessage ("stems against the mix before master: " + juce::String (db, 1) + " dB (peak " + juce::String (peak, 3) + ")");
        expect (peak > 0.1f, "the mix has sound");
        expect (db < -90.0f, "they null (" + juce::String (db, 1) + " dB), the delayed channel in time too");
    }
};

static StemsTests stemsTests;

#include <engine/TakeRecorder.h>
#include <engine/WetTap.h>

/** 5g: the processed take's tap. A take itself needs an audio device (the bench's `takes`); here,
    where the tap sits and that it records what it is given. */
class ProcessedTakeTests final : public juce::UnitTest
{
public:
    ProcessedTakeTests() : juce::UnitTest ("Processed takes", "engine") {}

    void runTest() override
    {
        juce::TemporaryFile holder;
        const auto& folder = holder.getFile();
        folder.createDirectory();

        tracktion::Engine engine ("CarthageWetTests", nullptr, std::make_unique<Headless>());
        engine.getPluginManager().createBuiltInType<tracktion::LatencyPlugin>();
        engine.getPluginManager().createBuiltInType<engine::WetTap>();

        auto edit = tracktion::createEmptyEdit (engine, folder.getChildFile ("Wet.tracktionedit"));
        editing::useConsistentFilePaths (*edit);
        editing::prepareMix (*edit, true);
        edit->clickTrackEnabled = false;
        const auto ch = editing::channels (*edit);
        auto& list = ch[0]->pluginList;

        const auto tapIndex = [&]
        {
            for (int i = 0; i < list.size(); ++i)
                if (dynamic_cast<engine::WetTap*> (list[i]) != nullptr)
                    return i;

            return -1;
        };

        const auto faderIndex = [&]
        {
            for (int i = 0; i < list.size(); ++i)
                if (dynamic_cast<tracktion::VolumeAndPanPlugin*> (list[i]) != nullptr)
                    return i;

            return -1;
        };

        beginTest ("Off by default: no tap");
        editing::syncMix (*edit, nullptr);
        expect (! editing::recordsProcessed (*ch[0]));
        expectEquals (tapIndex(), -1);

        beginTest ("On, the tap sits after the plugins and right before the fader, and never shows on the Line");
        editing::setRecordsProcessed (*ch[0], true);
        editing::syncMix (*edit, nullptr);
        expect (tapIndex() >= 0);
        expectEquals (tapIndex(), faderIndex() - 1);
        auto plugin = edit->getPluginCache().createNewPlugin (tracktion::LatencyPlugin::xmlTypeName, {});
        editing::placeInsert (list, -1, plugin);
        editing::syncMix (*edit, nullptr);
        expectEquals (tapIndex(), faderIndex() - 1, "still right before the fader after a plugin is added");
        expect (list.indexOf (plugin.get()) < tapIndex(), "after the new plugin: it hears it");
        expectEquals (editing::insertsOf (list).size(), 1, "the Line shows the plugin, not the tap");

        beginTest ("It records what it is given, and passes it on unchanged");
        {
            auto* tap = dynamic_cast<engine::WetTap*> (list[tapIndex()]);
            engine::TakeRecorder recorder;
            recorder.prepare (2, 48000);
            const auto file = folder.getChildFile ("Processed.wav");
            engine::TakeRecorder::Format format;
            format.numChannels = 2;
            format.sampleFormat = engine::TakeRecorder::SampleFormat::float32;
            expect (recorder.start (file, format).wasOk());
            tap->recorder.store (&recorder);

            juce::AudioBuffer<float> buffer (2, 256);

            for (int i = 0; i < 256; ++i)
                for (int c = 0; c < 2; ++c)
                    buffer.setSample (c, i, 0.25f * static_cast<float> (c + 1));

            const auto before = buffer;
            tracktion::PluginRenderContext rc (&buffer, juce::AudioChannelSet::stereo(), 0, 256, nullptr, 0.0,
                                               tracktion::TimeRange(), false, false, false, false);

            for (int b = 0; b < 4; ++b)
                tap->applyToBuffer (rc);

            tap->recorder.store (nullptr);
            const auto result = recorder.stop();
            expect (result.succeeded(), result.error);
            expectEquals (static_cast<int> (result.framesWritten), 4 * 256);

            bool unchanged = true;

            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 256; ++i)
                    unchanged = unchanged && buffer.getSample (c, i) == before.getSample (c, i);

            expect (unchanged);
            const auto recorded = read (file);
            expectWithinAbsoluteError (recorded.getSample (1, 100), 0.5f, 1.0e-6f, "the second channel's sound");
        }

        beginTest ("Off again, the tap goes");
        editing::setRecordsProcessed (*ch[0], false);
        editing::syncMix (*edit, nullptr);
        expectEquals (tapIndex(), -1);
    }
};

static ProcessedTakeTests processedTakeTests;
