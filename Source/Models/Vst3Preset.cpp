// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "Vst3Preset.h"

namespace mydaw::Vst3Preset
{
namespace
{
constexpr int classIDSize = 32;
constexpr int headerSize = 4 + 4 + classIDSize + 8;
constexpr int entrySize = 4 + 8 + 8;

bool hasID (const juce::MemoryBlock& data, size_t at, const char* id)
{
    return at + 4 <= data.getSize() && std::memcmp (static_cast<const char*> (data.getData()) + at, id, 4) == 0;
}

std::optional<juce::int64> readInt64 (const juce::MemoryBlock& data, size_t at)
{
    if (at + 8 > data.getSize())
        return std::nullopt;
    return (juce::int64) juce::ByteOrder::littleEndianInt64 (static_cast<const char*> (data.getData()) + at);
}

std::optional<int> readInt32 (const juce::MemoryBlock& data, size_t at)
{
    if (at + 4 > data.getSize())
        return std::nullopt;
    return (int) juce::ByteOrder::littleEndianInt (static_cast<const char*> (data.getData()) + at);
}

void writeInt32 (juce::MemoryOutputStream& out, int value) { out.writeInt (value); }
void writeInt64 (juce::MemoryOutputStream& out, juce::int64 value) { out.writeInt64 (value); }
} // namespace

juce::String classID (const juce::MemoryBlock& preset)
{
    if (preset.getSize() < (size_t) headerSize || ! hasID (preset, 0, "VST3"))
        return {};
    return juce::String (static_cast<const char*> (preset.getData()) + 8, (size_t) classIDSize);
}

std::optional<juce::MemoryBlock> componentState (const juce::MemoryBlock& preset)
{
    if (classID (preset).isEmpty())
        return std::nullopt;
    const auto listOffset = readInt64 (preset, 8 + classIDSize);
    if (! listOffset.has_value() || *listOffset < headerSize || ! hasID (preset, (size_t) *listOffset, "List"))
        return std::nullopt;
    const auto count = readInt32 (preset, (size_t) *listOffset + 4);
    if (! count.has_value())
        return std::nullopt;
    for (int i = 0; i < *count; ++i)
    {
        const auto entry = (size_t) *listOffset + 8 + (size_t) i * entrySize;
        const auto offset = readInt64 (preset, entry + 4);
        const auto size = readInt64 (preset, entry + 12);
        if (! offset.has_value() || ! size.has_value())
            return std::nullopt;
        if (! hasID (preset, entry, "Comp"))
            continue;
        if (*offset < 0 || *size < 0 || (juce::uint64) (*offset + *size) > preset.getSize())
            return std::nullopt;
        return juce::MemoryBlock (static_cast<const char*> (preset.getData()) + *offset, (size_t) *size);
    }
    return std::nullopt;
}

juce::MemoryBlock make (const juce::String& id, const juce::MemoryBlock& state)
{
    juce::MemoryOutputStream out;
    out.write ("VST3", 4);
    writeInt32 (out, 1);
    auto idText = id.substring (0, classIDSize).paddedRight ('0', classIDSize);
    out.write (idText.toRawUTF8(), (size_t) classIDSize);
    const juce::int64 dataOffset = headerSize;
    const juce::int64 listOffset = dataOffset + (juce::int64) state.getSize();
    writeInt64 (out, listOffset);
    out.write (state.getData(), state.getSize());
    out.write ("List", 4);
    writeInt32 (out, 1);
    out.write ("Comp", 4);
    writeInt64 (out, dataOffset);
    writeInt64 (out, (juce::int64) state.getSize());
    return out.getMemoryBlock();
}

juce::String uidString (const unsigned char (&b)[16])
{
    // Data1 (4 bytes), Data2, Data3 (2 bytes each) little-endian, Data4 as is.
    const auto data1 = (juce::uint32) b[0] | ((juce::uint32) b[1] << 8) | ((juce::uint32) b[2] << 16) | ((juce::uint32) b[3] << 24);
    const auto data2 = (juce::uint32) b[4] | ((juce::uint32) b[5] << 8);
    const auto data3 = (juce::uint32) b[6] | ((juce::uint32) b[7] << 8);
    juce::String s = juce::String::toHexString ((juce::int64) data1).paddedLeft ('0', 8)
                   + juce::String::toHexString ((juce::int64) data2).paddedLeft ('0', 4)
                   + juce::String::toHexString ((juce::int64) data3).paddedLeft ('0', 4);
    for (int i = 8; i < 16; ++i)
        s << juce::String::toHexString ((int) b[i]).paddedLeft ('0', 2);
    return s.toUpperCase();
}
} // namespace mydaw::Vst3Preset
