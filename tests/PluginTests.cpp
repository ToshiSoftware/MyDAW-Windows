// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the plug-in settings format (phase 5): the .vstpreset wrapping of
// a component state (Vst3Preset) and the pluginUID text of a class ID, which
// must match what the Mac version writes.

#include "../Source/Audio/PluginGuard.h"
#include "../Source/Models/Vst3Preset.h"

#include <iostream>

namespace
{
int failures = 0;

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

void guard()
{
    using namespace mydaw;
    std::cout << "PluginGuard" << std::endl;
    juce::String error;
    check (guardedPluginCall ("test", 0, [] { return 5; }, &error) == 5 && error.isEmpty(), "the result comes back");
    check (guardedPluginCall ("test", -1, []() -> int { throw std::runtime_error ("broken"); }, &error) == -1
               && error.contains ("broken"), "a std::exception gives the failure value and its reason");
    error.clear();
    check (guardedPluginCall ("test", -1, []() -> int { throw 7; }, &error) == -1 && error.isNotEmpty(), "anything else thrown");
}

void presets()
{
    using namespace mydaw;
    std::cout << "Vst3Preset" << std::endl;
    const juce::String classID = "0123456789ABCDEF0123456789ABCDEF";
    const char bytes[] = { 1, 2, 3, 0, -1, 42 };
    const juce::MemoryBlock state (bytes, sizeof (bytes));

    const auto preset = Vst3Preset::make (classID, state);
    check (preset.getSize() == 48 + sizeof (bytes) + 8 + 20, "header, data and a one-entry list");
    check (Vst3Preset::classID (preset) == classID, "the class ID is in the header");
    const auto back = Vst3Preset::componentState (preset);
    check (back.has_value() && *back == state, "the component state comes back unchanged");

    const auto empty = Vst3Preset::componentState (Vst3Preset::make (classID, {}));
    check (empty.has_value() && empty->getSize() == 0, "an empty state");

    check (! Vst3Preset::componentState (juce::MemoryBlock ("nonsense", 8)).has_value(), "not a preset");
    auto truncated = preset;
    truncated.setSize (preset.getSize() - 4);
    check (! Vst3Preset::componentState (truncated).has_value(), "a cut-off list is refused");

    // A preset with a controller chunk before the component's (as plug-ins write them).
    juce::MemoryOutputStream out;
    out.write ("VST3", 4);
    out.writeInt (1);
    out.write (classID.toRawUTF8(), 32);
    out.writeInt64 (48 + 3 + 6);
    out.write ("abc", 3);
    out.write (bytes, sizeof (bytes));
    out.write ("List", 4);
    out.writeInt (2);
    out.write ("Cont", 4); out.writeInt64 (48); out.writeInt64 (3);
    out.write ("Comp", 4); out.writeInt64 (51); out.writeInt64 (6);
    const auto other = Vst3Preset::componentState (out.getMemoryBlock());
    check (other.has_value() && *other == state, "the 'Comp' chunk is found among others");
}

void uids()
{
    using namespace mydaw;
    std::cout << "pluginUID" << std::endl;
    // INLINE_UID (0x0007B650, 0xF24B4C0B, 0xA464EDB9, 0xF00B2ABB) as Windows stores it (COM order).
    // l1 little-endian; l2 as Data2 = 0xF24B, Data3 = 0x4C0B (each little-endian); l3, l4 as they are.
    const unsigned char tuid[16] = { 0x50, 0xB6, 0x07, 0x00, 0x4B, 0xF2, 0x0B, 0x4C,
                                     0xA4, 0x64, 0xED, 0xB9, 0xF0, 0x0B, 0x2A, 0xBB };
    check (Vst3Preset::uidString (tuid) == "0007B650F24B4C0BA464EDB9F00B2ABB", "the GUID fields in order, as FUID::toString");
}
} // namespace

/** Returns the number of failures. */
int runPluginTests()
{
    failures = 0;
    guard();
    presets();
    uids();
    std::cout << "  plug-ins: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
