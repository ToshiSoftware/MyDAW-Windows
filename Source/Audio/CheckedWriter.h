// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// An AudioFormatWriter that remembers a failed write. ThreadedWriter writes on
// its own thread and drops the result, so a full disk would go unnoticed.

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <memory>

namespace mydaw
{
class CheckedWriter final : public juce::AudioFormatWriter
{
public:
    using Flag = std::shared_ptr<std::atomic<bool>>;

    CheckedWriter (std::unique_ptr<juce::AudioFormatWriter> writer, Flag failedFlag)
        : juce::AudioFormatWriter (nullptr, writer->getFormatName(), writer->getSampleRate(),
                                   (unsigned int) writer->getNumChannels(), (unsigned int) writer->getBitsPerSample()),
          inner (std::move (writer)), failed (std::move (failedFlag))
    {
        usesFloatingPointData = inner->isFloatingPoint();
    }

    bool write (const int** samples, int numSamples) override { return checked (inner->write (samples, numSamples)); }
    bool flush() override { return checked (inner->flush()); }

private:
    std::unique_ptr<juce::AudioFormatWriter> inner;
    Flag failed;

    bool checked (bool ok)
    {
        if (! ok)
            failed->store (true);
        return ok;
    }
};
} // namespace mydaw
