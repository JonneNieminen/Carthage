#pragma once

#include <engine/platform/SharedMemory.h>
#include <engine/plughost/Link.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

namespace carthage::engine::plughost
{
    class RemotePlugin;

    /** One `carthage-plughost` process, from the app's side (5f, W65). Requests wait for the
        host's answer, so they are made off the audio thread (the message thread, or a worker). A
        host that goes away (a plugin crashed in it) leaves isRunning() false; its plugins then
        play silence. */
    class HostProcess final : private juce::ChildProcessCoordinator
    {
    public:
        explicit HostProcess (juce::File executable);
        ~HostProcess() override;

        juce::Result start (int timeoutMs = 10000);
        bool isRunning() const noexcept   { return running.load (std::memory_order_acquire); }

        /** Whether it ever ran (a process that never started has not gone). */
        bool hasStarted() const noexcept   { return started.load(); }

        /** Called when the process goes (a plugin crashed in it, or it was killed), on the
            connection's own thread: hand it on. Not called when this object closes it. */
        std::function<void()> onLost;

        /** The plugin a request was waiting on when the process went, if any: its slot, or for a
            load, -1 with the plugin's identifier (5f-4, to know which plugin to blame). */
        int slotAskedWhenLost() const noexcept       { return lostSlot.load(); }
        juce::String pluginLoadingWhenLost() const;

        /** The host's process id, from its first answer (0 until then). */
        int processID() const noexcept   { return pid.load(); }

        /** Loads a plugin in the host and links it: the plugin's processing from then on is the
            returned object's process(). Null and `error` if it could not. The plugin must not
            outlive this host. */
        std::unique_ptr<RemotePlugin> load (const juce::PluginDescription&, double sampleRate, int maxBlock,
                                            juce::String& error, int timeoutMs = 30000);

        /** Every plugin window of this host: kept above other windows or not, and whether
            Carthage is the app in front (they hide while neither it nor the host is, 5f-3).
            Sent without waiting. */
        void setWindows (bool onTop, bool carthageInFront);

    private:
        friend class RemotePlugin;

        struct Pending
        {
            juce::WaitableEvent done;
            juce::ValueTree reply;
        };

        juce::File executable;
        std::atomic<bool> running { false }, closing { false }, started { false };
        std::atomic<int> askingSlot { 0 }, lostSlot { 0 };   // 0: none
        std::atomic<int> pid { 0 };
        juce::String loading, loadingWhenLost;              // guarded by pendingLock
        std::atomic<int> nextID { 1 };
        mutable std::mutex pendingLock;   // never the audio thread
        std::map<int, std::shared_ptr<Pending>> pending;
        std::mutex listenersLock;   // the plugins hearing notices, by slot
        std::map<int, RemotePlugin*> listeners;

        void listen (int slot, RemotePlugin*);

        /** Sends `request` and waits for its reply; an invalid tree if none came in time. */
        juce::ValueTree ask (juce::ValueTree request, int timeoutMs);

        struct Linked
        {
            std::unique_ptr<platform::SharedMemory> memory;
            std::unique_ptr<platform::WakeSignal> wake;
            Link link;
        };

        /** A new link for a loaded plugin, and the host attached to it; empty and `error` if not. */
        Linked linkUp (int slot, int ins, int outs, int params, double sampleRate, int maxBlock, juce::String& error, int timeoutMs);

        void handleMessageFromWorker (const juce::MemoryBlock&) override;
        void handleConnectionLost() override;
        void failAll();
    };

    /** A plugin running in a host process. process() is the audio thread's: it never waits, and
        its output is latency() samples behind its input (the plugin's own latency and one block
        for the hop). */
    class RemotePlugin final
    {
    public:
        ~RemotePlugin();

        const juce::String& getName() const noexcept   { return name; }
        int slotID() const noexcept   { return slot; }
        HostProcess& getHost() const noexcept   { return host; }

        /** The host's description of the plugin (Protocol.h, load's reply): buses, parameters. */
        const juce::ValueTree& getInfo() const noexcept   { return info; }

        /** A new link for another block size or sample rate. Never while process() may run. */
        bool relink (double sampleRate, int maxBlock, juce::String& error);

        double sampleRate() const noexcept   { return rate; }

        /** Sets a parameter (0 to 1); any thread, never waits. The host applies it before its next block. */
        void setParameter (int index, float value) noexcept   { link.setParameter (index, value); }

        /** Every parameter's value as the host last reported it (after load, getState or setState). */
        juce::Array<float> lastValues() const   { return values; }

        /** False once the host has gone. */
        bool isAlive() const noexcept   { return host.isRunning(); }

        /** What the plugin did by itself (Protocol.h, `notice`) goes to `handler`, on the host
            connection's own thread, never the message thread: hand anything more on. It is
            called under a lock, so it must not call back into this plugin's host. Null stops it. */
        void setNoticeHandler (std::function<void (const juce::ValueTree&)> handler);

        /** The plugin's window in its host (5f-3). Message thread; they wait for the host. */
        bool openEditor (const juce::String& title, juce::Colour background, bool onTop);
        void closeEditor();

        /** The latency the host last reported for the plugin itself. */
        void setPluginLatency (int samples) noexcept   { ownLatency = samples; }
        int numIns() const noexcept    { return link.numIns(); }
        int numOuts() const noexcept   { return link.numOuts(); }

        /** The plugin's own latency, as the host last reported it. */
        int pluginLatency() const noexcept   { return ownLatency; }

        /** The hop's latency: the device block size the link was made for. */
        int linkLatency() const noexcept   { return link.latency(); }

        int latency() const noexcept   { return ownLatency + link.latency(); }

        /** One block in place, as AudioProcessor::processBlock: real time, never waits. */
        void process (juce::AudioBuffer<float>&, const juce::MidiBuffer&) noexcept;

        /** The same block for export: waits (up to `timeoutMs`) for the host. False on timeout,
            with silence. */
        bool processWaiting (juce::AudioBuffer<float>&, const juce::MidiBuffer&, int timeoutMs);

        std::optional<juce::MemoryBlock> getState (int timeoutMs = 10000);

        /** A VST3's own preset file (.vstpreset), read by the plugin there (W64). */
        bool loadVST3Preset (const juce::MemoryBlock&, int timeoutMs = 10000);
        bool setState (const juce::MemoryBlock&, int timeoutMs = 10000);

        /** Time the host has spent in this plugin's processing, and the frames it processed, since
            the link was made (5g). */
        std::uint64_t busyNanos() const noexcept   { return link.state().busyNanos.load (std::memory_order_relaxed); }
        std::uint64_t framesDone() const noexcept  { return link.state().inRead.load (std::memory_order_relaxed); }
        const void* linkID() const noexcept        { return &link.state(); }

        /** Whether the host was inside this plugin's processing (when it died). */
        bool wasProcessing() const noexcept   { return link.state().busy.load() != 0; }

        /** Blocks whose output was not ready in time, since the plugin loaded. */
        std::uint32_t lateBlocks() const noexcept   { return link.state().late.load (std::memory_order_relaxed); }

        RemotePlugin (HostProcess&, int slot, juce::ValueTree info, double sampleRate, HostProcess::Linked);

    private:
        friend class HostProcess;   // calls onNotice

        HostProcess& host;
        const int slot;
        const juce::ValueTree info;
        const juce::String name;
        int ownLatency;
        double rate;
        std::unique_ptr<platform::SharedMemory> memory;
        std::unique_ptr<platform::WakeSignal> wake;
        Link link;
        juce::Array<float> values;
        std::function<void (const juce::ValueTree&)> onNotice;   // guarded by the host's listenersLock

        void takeValues (const juce::ValueTree& reply);

        JUCE_DECLARE_NON_COPYABLE (RemotePlugin)
    };
}
