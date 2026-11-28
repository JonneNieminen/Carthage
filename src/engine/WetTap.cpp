#include "WetTap.h"

namespace carthage::engine
{
    const char* WetTap::xmlTypeName = "carthageWetTap";

    WetTap::WetTap (tracktion::PluginCreationInfo info) : tracktion::Plugin (std::move (info)) {}

    WetTap::~WetTap()
    {
        notifyListenersOfDeletion();
    }

    void WetTap::applyToBuffer (const tracktion::PluginRenderContext& rc)
    {
        auto* target = recorder.load (std::memory_order_acquire);

        if (target == nullptr || rc.destBuffer == nullptr || rc.bufferNumSamples <= 0)
            return;

        // The block's device time, as the dry take's recorder stamps it: inside the engine's
        // callback the stream time is still this block's start.
        const auto streamTime = edit.engine.getDeviceManager().getCurrentStreamTime();
        std::array<const float*, 2> channels { nullptr, nullptr };
        const auto n = juce::jmin (2, rc.destBuffer->getNumChannels());

        for (int c = 0; c < n; ++c)
            channels[static_cast<size_t> (c)] = rc.destBuffer->getReadPointer (c, rc.bufferStartSample);

        target->pushBlock (channels.data(), n, rc.bufferNumSamples, streamTime);
    }
}
