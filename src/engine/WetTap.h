#pragma once

#include "TakeRecorder.h"

#include <tracktion_engine/tracktion_engine.h>

#include <atomic>

namespace carthage::engine
{
    /** Records a channel's processed sound beside its dry take (5g, W72): Carthage's own, never
        offered as a plugin and never shown on a Line. While a channel that records its processed
        sound too is recording, one sits after its plugins and before its fader, and hands each
        block to a TakeRecorder (the same lock-free path the dry take takes). It changes nothing it
        passes through. Not in a project: added when recording starts, removed when it stops. */
    class WetTap final : public tracktion::Plugin
    {
    public:
        explicit WetTap (tracktion::PluginCreationInfo);
        ~WetTap() override;

        static const char* getPluginName()   { return "Processed take"; }
        static const char* xmlTypeName;

        juce::String getName() const override              { return getPluginName(); }
        juce::String getPluginType() override              { return xmlTypeName; }
        juce::String getShortName (int) override           { return "Wet"; }
        juce::String getSelectableDescription() override   { return getPluginName(); }
        bool shouldMeasureCpuUsage() const noexcept override   { return false; }

        void initialise (const tracktion::PluginInitialisationInfo&) override {}
        void deinitialise() override {}
        int getNumOutputChannelsGivenInputs (int numInputChannels) override   { return juce::jmin (numInputChannels, 2); }
        BusLayout getBusses() const override   { return BusLayout::singleStereoInOut(); }
        void applyToBuffer (const tracktion::PluginRenderContext&) override;

        /** Where its blocks go while recording (null: nowhere). Set on the message thread. */
        std::atomic<TakeRecorder*> recorder { nullptr };
    };
}
