// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "UnicodeText.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <vector>
 #pragma comment (lib, "Normaliz.lib")
#endif

namespace mydaw::UnicodeText
{
juce::String precomposed (const juce::String& text)
{
   #if JUCE_WINDOWS
    const auto* source = text.toWideCharPointer();
    // The first call only estimates; a failed one says how much it needs.
    int size = NormalizeString (NormalizationC, source, -1, nullptr, 0);
    for (int attempt = 0; attempt < 10 && size > 0; ++attempt)
    {
        std::vector<wchar_t> buffer ((size_t) size);
        const int written = NormalizeString (NormalizationC, source, -1, buffer.data(), size);
        if (written > 0)
            return juce::String (buffer.data());
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
            break;
        size = -written;
    }
    return text;
   #elif JUCE_MAC
    return text.convertToPrecomposedUnicode();
   #else
    return text;
   #endif
}
} // namespace mydaw::UnicodeText
