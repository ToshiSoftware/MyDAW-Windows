// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Calls into a plug-in from the message thread. A C++ exception the plug-in
// throws ends here instead of ending MyDAW (guarded in the Mac's
// VST3PluginInstance.cpp). An access violation cannot be caught this way.

#pragma once

#include <juce_core/juce_core.h>

#include <exception>
#include <utility>

namespace mydaw
{
/** What call() gives, or onFailure when it throws; the reason goes to the log
    and, when given, to error. */
template <typename Result, typename Call>
Result guardedPluginCall (const char* what, Result onFailure, Call&& call, juce::String* error = nullptr)
{
    juce::String reason;
    try
    {
        return call();
    }
    catch (const std::exception& exception)
    {
        reason = juce::String::fromUTF8 (exception.what());
    }
    catch (...)
    {
        reason = "unknown exception";
    }
    const auto message = "exception in " + juce::String (what) + ": " + reason;
    juce::Logger::writeToLog ("Plug-in: " + message);
    if (error != nullptr)
        *error = message;
    return onFailure;
}
} // namespace mydaw
