#pragma once

#include <tracktion_engine/tracktion_engine.h>

#include <optional>
#include <set>

namespace carthage::editing
{
    /** Phase 5a's model (W47, W49): lanes and mixer channels are separate (F5).

        - A **channel** is one of Tracktion's audio tracks, marked as a channel. It holds no clips:
          only its plugins, fader, pan and meter. Its output goes to master or to another channel.
        - A **lane** is only where clips are drawn: a name, colour, height, mute and solo kept in
          the edit (CARTHAGELANES), with undo where the timeline had it.
        - A **carrier** is a hidden audio track holding one lane's clips that play through one
          route (a channel, or master). It outputs into that channel. Carriers keep Tracktion's
          crossfades within a lane, and lane mute and solo act on them. They are made as needed
          and never shown.

        A clip's lane and route are its carrier's. Routing is per sample: every clip of a sample
        goes the same way (routeSample). Message thread. */
    class Lane
    {
    public:
        Lane() = default;
        explicit Lane (juce::ValueTree s) : state (std::move (s)) {}

        bool isValid() const noexcept           { return state.isValid(); }
        int id() const;
        juce::String getName() const;
        bool isMuted() const;
        bool isSoloed() const;

        bool operator== (const Lane& other) const noexcept   { return state == other.state; }

        juce::ValueTree state;   // its own properties; the timeline reads colour and height here
    };

    /** Lanes in order. */
    juce::Array<Lane> lanes (const tracktion::Edit&);
    Lane laneWithID (const tracktion::Edit&, int id);
    int indexOf (const tracktion::Edit&, const Lane&);

    /** The lane takes are recorded on (the first lane until another is chosen). */
    Lane recordingLane (const tracktion::Edit&);

    /** Where a take goes (owner, FL-style): the first lane, from `from` down, with nothing in
        `time`; a new lane at the end when every lane has something there. Inside the caller's
        undo step. */
    Lane freeLaneFor (tracktion::Edit&, tracktion::TimeRange time, const Lane& from);

    /** A new lane below `after` (or at the end), inside the caller's undo step. */
    Lane insertLaneAfter (tracktion::Edit&, const Lane& after);

    /** A clip's lane, and its index among the lanes (-1 if it has none). */
    Lane laneOfClip (const tracktion::Clip&);
    int laneOf (const tracktion::Clip&);

    /** Every clip on a lane, whatever its route; every clip on every lane. */
    juce::Array<tracktion::Clip*> clipsOn (tracktion::Edit&, const Lane&);
    juce::Array<tracktion::Clip*> allClips (tracktion::Edit&);

    /** The clips of every lane in one pass, indexed as lanes() (for painting). */
    std::vector<juce::Array<tracktion::Clip*>> clipsByLane (tracktion::Edit&);

    /** Lane edits. Each of these is one undo step (it begins its own), except mute and solo,
        which stay outside undo as mixers keep them. */
    juce::String nextLaneName (const tracktion::Edit&);

    /** Adds a lane below `after` (or at the end), named by nextLaneName. */
    Lane addLane (tracktion::Edit&, const Lane& after = {});

    /** Adds `count` lanes below `after` (or at the end); returns the first. */
    Lane addLanes (tracktion::Edit&, int count, const Lane& after = {});

    /** Moves a lane to `newIndex` among the lanes, clips and all. */
    void moveLane (tracktion::Edit&, const Lane&, int newIndex);

    /** Deletes a lane and its clips. The caller keeps the recording lane and the last lane. */
    void deleteLane (tracktion::Edit&, const Lane&);
    bool canDeleteLane (const tracktion::Edit&, const Lane&);

    /** An empty or blank name keeps the old one. */
    void renameLane (tracktion::Edit&, const Lane&, const juce::String&);

    void setLaneMuted (tracktion::Edit&, const Lane&, bool);
    void setLaneSoloed (tracktion::Edit&, const Lane&, bool);

    /** Cmd-click on M: every other lane muted and this one playing; if that is already so, every
        lane plays again. Cmd-click on S: this lane soloed alone; again, no lane is soloed. */
    void muteOthers (tracktion::Edit&, const Lane&);
    void soloAlone (tracktion::Edit&, const Lane&);

    //==============================================================================================
    /** Channels in mixer order (master is not one of them: it is the edit's own). */
    juce::Array<tracktion::AudioTrack*> channels (const tracktion::Edit&);
    bool isChannel (const tracktion::Track&);
    bool isCarrier (const tracktion::Track&);

    /** The channel a clip plays through, or null for master. */
    tracktion::AudioTrack* routeOf (const tracktion::Clip&);

    /** The carrier for `lane` playing into `channel` (null: master); made if there is none,
        inside the caller's undo step. */
    tracktion::AudioTrack* carrierFor (tracktion::Edit&, const Lane&, tracktion::AudioTrack* channel);

    /** Moves a clip to another lane, keeping its route. */
    void moveToLane (tracktion::Clip&, const Lane&);

    /** Routes every clip of `clip`'s sample to `channel` (null: master), each on its own lane. */
    void routeSample (tracktion::Clip&, tracktion::AudioTrack* channel);

    /** Where a channel's sound goes: another channel, or null for master. */
    tracktion::AudioTrack* outputOf (const tracktion::AudioTrack& channel);

    /** Sends a channel's output to `destination` (null: master). A route that would come back to
        the channel (a feedback loop) is refused with a reason. One undo step's worth. */
    juce::Result setOutput (tracktion::AudioTrack& channel, tracktion::AudioTrack* destination);

    /** Sends (W51, FL-style routing): besides its main output a channel plays into any number of
        other channels, each at its own level, after its fader. Implemented as Tracktion aux sends
        on the source and an aux return on each destination (a bus per destination channel). A send
        that would bring the sound back to where it started is refused. */
    struct Send
    {
        tracktion::AudioTrack* to = nullptr;
        float gainDb = 0.0f;
    };

    std::vector<Send> sendsOf (tracktion::AudioTrack& from);
    juce::Result addSend (tracktion::AudioTrack& from, tracktion::AudioTrack& to, float gainDb = 0.0f);
    void removeSend (tracktion::AudioTrack& from, tracktion::AudioTrack& to);
    void setSendLevel (tracktion::AudioTrack& from, tracktion::AudioTrack& to, float gainDb);

    /** Reset routing (owner): the channel's main output back on and into master (through the
        Pre-Master while it is on), and every send it has removed. Its input, its plugins and what
        plays into it stay. Inside the caller's undo step. */
    void resetRouting (tracktion::AudioTrack&);

    /** A channel's fader: its own volume and pan (never Tracktion's getVolumePlugin(), which
        returns the last such stage, and a channel may end in a "main output off" gate). */
    tracktion::VolumeAndPanPlugin* faderOf (tracktion::AudioTrack&);

    /** For a render (stems, 5g): the channel's main output goes silent while its sends play on;
        true if it did (it played before). Put back with restoreOutputAfterRender. Neither is an
        undo step. */
    bool silenceOutputForRender (tracktion::AudioTrack&);
    void restoreOutputAfterRender (tracktion::AudioTrack&);

    /** Whether the main output plays at all (FL: a channel can go only to its sends). */
    bool playsToOutput (const tracktion::AudioTrack&);
    void setPlaysToOutput (tracktion::AudioTrack&, bool);

    /** True if sound leaving `from` reaches `to`, through outputs and sends. */
    bool reaches (tracktion::AudioTrack& from, tracktion::AudioTrack& to);

    /** Sidechain: a plugin that takes a second input hears `source` there (null: none). Refused if
        the plugin's channel feeds `source` (the loop would go through the plugin). */
    bool canSidechain (tracktion::Plugin&);
    tracktion::AudioTrack* sidechainSourceOf (tracktion::Plugin&);
    juce::Result setSidechainSource (tracktion::Plugin&, tracktion::AudioTrack* source);

    /** "Channel N" with the lowest N no channel uses. */
    juce::String nextChannelName (const tracktion::Edit&);

    /** A new channel after `after` (or at the end); inside the caller's undo step. */
    tracktion::AudioTrack* addChannel (tracktion::Edit&, tracktion::AudioTrack* after = nullptr);

    /** The channels nothing plays into yet, in mixer order: no clip routed there, no channel's
        output or send into it, no input, not the Pre-Master. Where dropped sounds go (owner). */
    juce::Array<tracktion::AudioTrack*> freeChannels (tracktion::Edit&);

    /** Deletes a channel: its clips play to master, channels that went into it go to master. */
    void deleteChannel (tracktion::AudioTrack&);

    /** Moves a channel to `newIndex` among the channels. */
    void moveChannel (tracktion::AudioTrack&, int newIndex);

    /** Channel mute and solo (W50): Carthage's own, outside undo as lane mute is. A soloed
        channel plays, with what plays into it and what it plays into; everything else is silent,
        clips playing straight to master too. (Tracktion's own solo would silence the carriers
        feeding a soloed channel.) */
    bool isChannelMuted (const tracktion::AudioTrack&);
    bool isChannelSoloed (const tracktion::AudioTrack&);
    void setChannelMuted (tracktion::AudioTrack&, bool);
    void setChannelSoloed (tracktion::AudioTrack&, bool);

    /** Cmd-click on a strip's M or S, as on the lanes: every other channel muted and this one
        playing (again: every channel plays), or this channel soloed alone (again: no solo). */
    void muteOtherChannels (tracktion::AudioTrack&);
    void soloChannelAlone (tracktion::AudioTrack&);

    /** A channel's input (W51): the interface input it takes, mono or a stereo pair, or none;
        and whether it is heard (monitored). Kept with the channel, inside the caller's undo step
        (every edit is undoable); the session puts it into effect (Session::applyInputRouting),
        and again after an undo. No input also turns hearing it off. */
    struct ChannelInput
    {
        int firstChannel = -1;   // the interface's input, from 0; -1: none
        bool stereo = false;

        bool isSet() const noexcept   { return firstChannel >= 0; }
        bool operator== (const ChannelInput&) const = default;
    };

    ChannelInput inputOf (const tracktion::AudioTrack&);
    void setInput (tracktion::AudioTrack&, ChannelInput);
    bool isMonitoring (const tracktion::AudioTrack&);
    void setMonitoring (tracktion::AudioTrack&, bool);

    /** Arming (5d, owner): the channels that record when recording starts, each its own input to
        its own take. Only what the person arms records; nothing is armed by default. Inside the
        caller's undo step. */
    bool isArmed (const tracktion::AudioTrack&);
    void setArmed (tracktion::AudioTrack&, bool);

    /** Records its processed sound too (5g, W72): each take of the channel also records what
        comes out of its plugins, before its fader, onto a muted lane below the take, playing
        straight to master. Needs the input heard (it is what the plugins hear). Off by default;
        kept with the channel, inside the caller's undo step. */
    bool recordsProcessed (const tracktion::AudioTrack&);
    void setRecordsProcessed (tracktion::AudioTrack&, bool);
    juce::Array<tracktion::AudioTrack*> armedChannels (const tracktion::Edit&);

    /** The channel the settings' input and hearing figures follow (the record channel before 5d). */
    tracktion::AudioTrack* recordChannel (const tracktion::Edit&);
    void setRecordChannel (tracktion::Edit&, tracktion::AudioTrack&);

    /** A channel's meters: the fader's peak meter, and the RMS meter Carthage adds beside it
        (Tracktion's measurer reports one or the other). Null on a channel without them. For
        master: the master's pair, added by prepareMix. */
    tracktion::LevelMeterPlugin* peakMeterOf (tracktion::AudioTrack&);
    tracktion::LevelMeterPlugin* rmsMeterOf (tracktion::AudioTrack&);
    tracktion::LevelMeterPlugin* masterPeakMeter (tracktion::Edit&);
    tracktion::LevelMeterPlugin* masterRMSMeter (tracktion::Edit&);

    /** The plugins a person put on a channel: not its fader or meters. */
    juce::Array<tracktion::Plugin*> insertsOf (tracktion::AudioTrack&);

    /** Insert Lines (5b, W51): the plugins on a channel, or on master (channel null), in order,
        before its own fader and meters. Each of these changes the model inside the caller's undo
        step. */
    tracktion::PluginList& pluginListOf (tracktion::Edit&, tracktion::AudioTrack* channel);
    juce::Array<tracktion::Plugin*> insertsOf (tracktion::PluginList&);

    /** Where in the plugin list the slot at `slot` goes: before that insert, or after the last. */
    int listIndexForSlot (tracktion::PluginList&, int slot);

    /** Puts `plugin` into a slot (it must not be in a list yet). */
    void placeInsert (tracktion::PluginList&, int slot, const tracktion::Plugin::Ptr& plugin);

    /** Moves an insert to another slot, in its own Line or another channel's. In its own Line it
        keeps running (its window stays open); across channels it is rebuilt from its saved state. */
    void moveInsert (tracktion::Plugin&, tracktion::PluginList& to, int slot);
    void removeInsert (tracktion::Plugin&);

    /** Mixer chains (owner, 5e): a channel's plugins in order, each with its settings, as one
        tree (`<CARTHAGECHAIN version="1">`), to save as a preset, load onto another channel, or
        copy with the rest of a channel. */
    juce::ValueTree chainOf (tracktion::AudioTrack&);

    /** Puts a chain on a channel in place of the plugins it has; inside the caller's undo step.
        Returns how many plugins were placed (a plugin no longer installed is skipped). */
    int loadChain (tracktion::AudioTrack&, const juce::ValueTree& chain);

    /** A chain as a file (".carthagechain"), and back; nothing when the file is not one. */
    juce::Result saveChain (tracktion::AudioTrack&, const juce::File&);
    std::optional<juce::ValueTree> readChain (const juce::File&);
    inline constexpr const char* chainExtension = ".carthagechain";

    /** Copy a channel (owner): everything that makes it sound as it does goes to `to`: level, pan,
        mute, solo, its plugins and their settings, where it plays and its sends. Not its name,
        colour, input or arm, which belong to `to`. A route that would feed `to` back into itself
        is left out, and the result says so. Inside the caller's undo step. */
    juce::Result copyChannel (tracktion::AudioTrack& from, tracktion::AudioTrack& to);

    /** The channel after `from`, and the first after it that is empty (no plugins, nothing
        playing into it, no input); null when there is none. */
    tracktion::AudioTrack* nextChannel (tracktion::AudioTrack& from);
    tracktion::AudioTrack* nextEmptyChannel (tracktion::AudioTrack& from);

    bool isBypassed (const tracktion::Plugin&);
    void setBypassed (tracktion::Plugin&, bool);

    /** The plugin volume knob (owner's name for wet/dry): 0 (the sound before it) to 1 (all plugin, the default), for plugins that offer it: hosted plugins that
        report no latency. Tracktion mixes a plugin's dry sound in undelayed, so with a plugin that
        delays its sound (a lookahead) part-dry would comb-filter: such a plugin stays fully wet
        (syncMix puts it back if it starts reporting latency later), and its own mix control is
        the one to use (W56). */
    double latencyOf (const tracktion::Plugin&);
    bool hasMix (const tracktion::Plugin&);
    float mixOf (const tracktion::Plugin&);
    void setMix (tracktion::Plugin&, float);

    /** Project loudness (owner): the master level a project starts at and its master fader returns
        to on a double-click, 0 dB unless the person chose -3 or -6 dB (Settings > Projects) to mix
        with that much room. Channels start at 0 dB. Kept with the project; 0 dB for projects made
        before it existed. */
    float projectLoudness (const tracktion::Edit&);
    void setProjectLoudness (tracktion::Edit&, float db);

    /** The Pre-Master (W51): a channel between everything that plays to master and master
        itself, on unless the setting turns it off. Routes still name master; while it is on they
        pass through it. It is not one of channels(). */
    tracktion::AudioTrack* preMaster (const tracktion::Edit&);
    bool usesPreMaster (const tracktion::Edit&);
    void setUsesPreMaster (tracktion::Edit&, bool);

    //==============================================================================================
    /** Sets up a project's lanes and channels: a new one gets 8 lanes and 50 channels; one saved
        before 5a keeps its sound, lane n's clips playing through channel n (W47). No undo step. */
    void prepareMix (tracktion::Edit&, bool isNew, int newLanes = 8);

    /** After any edit or undo: lane mute and solo onto the carriers, and only what could sound
        in the audio graph (an empty channel costs nothing, W49). `inputChannel` is processing
        while it has the live input (and so does any channel monitoring an input). Not an undo step. */
    void syncMix (tracktion::Edit&, const tracktion::AudioTrack* inputChannel);

    /** The channels a live input is heard through (5f, W65): `inputChannel` and every channel
        monitoring an input, with everything they play into (sends too). Their plugins stay in
        Carthage's own process, so what is heard live never waits on another process (F8). */
    std::set<const tracktion::AudioTrack*> livePath (tracktion::Edit&, const tracktion::AudioTrack* inputChannel);

    /** How much of the time its audio allows a plugin spends processing it, 0 to 1 (5g): measured
        in its own process when it runs there, by Tracktion when it runs in Carthage. Cheap: reads
        what was measured. Message thread. */
    double cpuOf (tracktion::Plugin&);

    /** Channels created by default (brief, feature 3). */
    constexpr int defaultChannels = 50;
}
