// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ClipARAEdit.h"
#include "Json.h"
#include "../Platform/UnicodeText.h"

#include <juce_cryptography/juce_cryptography.h>

#include <cmath>

namespace mydaw
{
namespace
{
/** A project file cannot ask for more memory than this. */
constexpr juce::int64 maximumArchiveSize = 1 << 30;

juce::String wholeNumber (double value)
{
    return juce::String ((juce::int64) juce::jlimit (-9.0e18, 9.0e18, std::round (value)));
}
} // namespace

ClipARAEdit::ClipARAEdit (const juce::String& plugin, const juce::String& archiveID, const juce::String& objectID, juce::MemoryBlock archive)
{
    juce::MemoryOutputStream hashed;
    for (const auto& text : { plugin, archiveID, objectID })
        hashed << text << "/";
    hashed.write (archive.getData(), archive.getSize());
    const auto id = juce::SHA256 (hashed.getData(), hashed.getDataSize()).toHexString().substring (0, 20);
    content = std::make_shared<const Content> (Content { plugin, archiveID, objectID, std::move (archive), id });
}

juce::String ClipARAEdit::fileName (const juce::String& original, double start, double duration) const
{
    const auto name = original.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);
    juce::String text;
    text << UnicodeText::precomposed (name) << "/" << id() << "/" << wholeNumber (start * 1000.0) << "/" << wholeNumber (duration * 100000.0);
    const auto hash = juce::SHA256 (text.toUTF8()).toHexString().substring (0, 10);
    return (name.containsChar ('.') ? name.upToLastOccurrenceOf (".", false, false) : name) + "_" + hash + ".wav";
}

juce::var ClipARAEdit::toVar() const
{
    juce::MemoryOutputStream compressed;
    {
        juce::GZIPCompressorOutputStream deflate (compressed, 6, juce::GZIPCompressorOutputStream::windowBitsRaw);
        deflate.write (archive().getData(), archive().getSize());
    }
    auto o = json::object();
    json::set (o, "id", id());
    json::set (o, "plugin", plugin());
    json::set (o, "archiveID", archiveID());
    json::set (o, "objectID", objectID());
    json::set (o, "data", juce::Base64::toBase64 (compressed.getData(), compressed.getDataSize()));
    return o;
}

std::optional<ClipARAEdit> ClipARAEdit::fromVar (const juce::var& value)
{
    juce::StringArray errors;
    const json::Reader r (errors);
    const auto id = r.requireString (value, "id"), plugin = r.requireString (value, "plugin"), archiveID = r.requireString (value, "archiveID"),
               objectID = r.requireString (value, "objectID"), data = r.requireString (value, "data");
    juce::MemoryOutputStream compressed;
    if (r.hasFailed() || ! juce::Base64::convertFromBase64 (compressed, data))
        return std::nullopt;
    juce::MemoryInputStream input (compressed.getData(), compressed.getDataSize(), false);
    juce::GZIPDecompressorInputStream inflate (&input, false, juce::GZIPDecompressorInputStream::deflateFormat);
    juce::MemoryBlock archive;
    inflate.readIntoMemoryBlock (archive, maximumArchiveSize);
    ClipARAEdit edit (plugin, archiveID, objectID, std::move (archive));
    return edit.id() == id ? std::optional<ClipARAEdit> (std::move (edit)) : std::nullopt;
}
} // namespace mydaw
