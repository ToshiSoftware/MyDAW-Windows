// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "SafeFile.h"

namespace mydaw::SafeFile
{
bool replaceWithText (const juce::File& file, const juce::String& text,
                      const std::function<void (const juce::File&)>& beforeCheck)
{
    const auto size = text.getNumBytesAsUTF8();
    juce::TemporaryFile temporary (file, juce::TemporaryFile::useHiddenFile);   // deleted when it goes
    {
        juce::FileOutputStream out (temporary.getFile());
        if (! out.openedOk() || ! out.write (text.toRawUTF8(), size))
            return false;
        out.flush();   // to the disk; a failure stays in the status
        if (out.getStatus().failed())
            return false;
    }
    if (beforeCheck)
        beforeCheck (temporary.getFile());
    return temporary.getFile().getSize() == (juce::int64) size && temporary.overwriteTargetFileWithTemporary();
}
} // namespace mydaw::SafeFile
