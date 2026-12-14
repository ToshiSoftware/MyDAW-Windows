// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "StandardMIDIFile.h"
#include "MIDITiming.h"

#include <map>
#include <set>

namespace mydaw
{
namespace
{
enum class ReadError { notMIDI, unsupportedTiming, damaged };

struct ByteReader
{
    const juce::uint8* bytes = nullptr;
    size_t position = 0, end = 0;

    bool isAtEnd() const { return position >= end; }
    size_t count() const { return end - position; }

    juce::uint8 readByte()
    {
        if (position >= end)
            throw ReadError::damaged;
        return bytes[position++];
    }
    int readUInt16() { const int a = readByte(); return a << 8 | readByte(); }
    juce::uint32 readUInt32() { const auto a = (juce::uint32) readUInt16(); return a << 16 | (juce::uint32) readUInt16(); }
    juce::int64 readVariableLength()
    {
        juce::int64 value = 0;
        for (int i = 0; i < 4; ++i)
        {
            const auto b = readByte();
            value = value << 7 | (b & 0x7F);
            if ((b & 0x80) == 0)
                return value;
        }
        throw ReadError::damaged;
    }
    /** The next four bytes as text, or empty at the end. */
    juce::String readTag()
    {
        if (count() < 4)
            return {};
        const juce::String tag ((const char*) bytes + position, 4);
        position += 4;
        return tag;
    }
    void skip (juce::int64 length)
    {
        if (length < 0 || (size_t) length > count())
            throw ReadError::damaged;
        position += (size_t) length;
    }
    void rewind (size_t length) { position = position >= length ? position - length : 0; }
    ByteReader slice (juce::int64 length)
    {
        if (length < 0 || (size_t) length > count())
            throw ReadError::damaged;
        ByteReader r { bytes, position, position + (size_t) length };
        position += (size_t) length;
        return r;
    }
};

StandardMIDIFile::Track readTrack (ByteReader reader, const std::function<juce::int64 (juce::int64)>& scale,
                                   std::optional<double>& tempo, std::optional<MusicalMeter>& meter)
{
    StandardMIDIFile::Track track;
    juce::int64 tick = 0;
    int runningStatus = 0;
    // Open notes by channel and pitch, oldest first.
    std::map<int, std::vector<std::pair<juce::int64, int>>> open;

    auto close = [&] (int channel, int pitch, juce::int64 endTick)
    {
        auto it = open.find (channel << 7 | pitch);
        if (it == open.end() || it->second.empty())
            return;
        const auto start = it->second.front();
        it->second.erase (it->second.begin());
        MIDINote note;
        note.startTick = MIDITiming::clamped (std::max<juce::int64> (0, scale (start.first)));
        note.lengthTicks = MIDITiming::clamped (std::max<juce::int64> (1, scale (endTick) - scale (start.first)));
        note.pitch = pitch;
        note.velocity = juce::jlimit (1, 127, start.second);
        note.channel = channel;
        track.notes.push_back (note);
    };

    while (! reader.isAtEnd())
    {
        tick += reader.readVariableLength();
        int status = reader.readByte();
        if (status == 0xFF)
        {
            const int type = reader.readByte();
            auto data = reader.slice (reader.readVariableLength());
            if (type == 0x03 && ! track.name.has_value())
            {
                auto name = juce::String::fromUTF8 ((const char*) data.bytes + data.position, (int) data.count()).trim();
                name = name.removeCharacters (juce::String::charToString ((juce::juce_wchar) 0));
                if (name.isNotEmpty())
                    track.name = name;
            }
            else if (type == 0x51 && ! tempo.has_value() && data.count() >= 3)
            {
                const auto* b = data.bytes + data.position;
                const int microseconds = b[0] << 16 | b[1] << 8 | b[2];
                if (microseconds > 0)
                    tempo = 60000000.0 / microseconds;
            }
            else if (type == 0x58 && ! meter.has_value() && data.count() >= 2)
            {
                const auto* b = data.bytes + data.position;
                MusicalMeter m;
                m.beatsPerBar = std::max (1, (int) b[0]);
                m.beatUnit = 1 << std::min (6, (int) b[1]);
                meter = m;
            }
            continue;
        }
        if (status == 0xF0 || status == 0xF7)
        {
            reader.skip (reader.readVariableLength());
            continue;
        }
        if (status < 0x80)
        {
            // Running status: this byte is the first data byte.
            if (runningStatus == 0)
                throw ReadError::damaged;
            status = runningStatus;
            reader.rewind (1);
        }
        else
        {
            runningStatus = status;
        }
        const int kind = status & 0xF0;
        const int channel = status & 0x0F;
        const int data1 = reader.readByte() & 0x7F;
        const int data2 = kind == 0xC0 || kind == 0xD0 ? 0 : reader.readByte() & 0x7F;
        if (kind == 0x90 && data2 > 0)
            open[channel << 7 | data1].emplace_back (tick, data2);
        else if (kind == 0x80 || kind == 0x90)
            close (channel, data1, tick);
        else
        {
            MIDIChannelEvent e;
            e.tick = MIDITiming::clamped (std::max<juce::int64> (0, scale (tick)));
            e.status = status;
            e.data1 = data1;
            e.data2 = data2;
            track.events.push_back (e);
        }
    }
    // Notes never released end with the track.
    for (auto& [key, starts] : open)
        while (! starts.empty())
            close (key >> 7, key & 0x7F, tick);
    std::stable_sort (track.notes.begin(), track.notes.end(), [] (const MIDINote& a, const MIDINote& b)
                      { return a.startTick != b.startTick ? a.startTick < b.startTick : a.pitch < b.pitch; });
    return track;
}
} // namespace

std::optional<juce::int64> StandardMIDIFile::Track::firstTick() const
{
    std::optional<juce::int64> first;
    for (const auto& n : notes)
        first = first.has_value() ? std::min (*first, n.startTick) : n.startTick;
    for (const auto& e : events)
        first = first.has_value() ? std::min (*first, e.tick) : e.tick;
    return first;
}

std::optional<juce::int64> StandardMIDIFile::Track::lastTick() const
{
    std::optional<juce::int64> last;
    for (const auto& n : notes)
        last = last.has_value() ? std::max (*last, n.startTick + n.lengthTicks) : n.startTick + n.lengthTicks;
    for (const auto& e : events)
        last = last.has_value() ? std::max (*last, e.tick) : e.tick;
    return last;
}

std::optional<StandardMIDIFile> StandardMIDIFile::read (const juce::MemoryBlock& data, juce::String& error)
{
    StandardMIDIFile file;
    try
    {
        ByteReader reader { static_cast<const juce::uint8*> (data.getData()), 0, data.getSize() };
        if (reader.readTag() != "MThd")
            throw ReadError::notMIDI;
        const auto headerLength = (juce::int64) reader.readUInt32();
        file.format = reader.readUInt16();
        const int trackCount = reader.readUInt16();
        const int division = reader.readUInt16();
        if ((division & 0x8000) != 0)
            throw ReadError::unsupportedTiming;
        if (division <= 0)
            throw ReadError::damaged;
        reader.skip (headerLength - 6);

        auto scale = [division] (juce::int64 tick)
        {
            return (juce::int64) std::llround ((double) tick * (double) MIDITiming::ticksPerBeat / (double) division);
        };
        std::vector<Track> parsed;
        for (int i = 0; i < trackCount; ++i)
        {
            // Chunks other than MTrk are skipped, as the format requires.
            const auto tag = reader.readTag();
            if (tag.isEmpty())
                break;
            const auto length = (juce::int64) reader.readUInt32();
            if (tag != "MTrk")
            {
                reader.skip (length);
                continue;
            }
            parsed.push_back (readTrack (reader.slice (length), scale, file.tempo, file.meter));
        }

        if (file.format == 0 && ! parsed.empty())
        {
            const auto track = parsed.front();
            std::set<int> channels;
            for (const auto& n : track.notes)
                channels.insert (n.channel);
            for (const auto& e : track.events)
                channels.insert (e.status & 0x0F);
            if (channels.size() > 1)
            {
                parsed.clear();
                for (int channel : channels)
                {
                    Track t;
                    const auto suffix = "Ch" + juce::String (channel + 1);
                    t.name = track.name.has_value() ? *track.name + " " + suffix : suffix;
                    for (const auto& n : track.notes)
                        if (n.channel == channel)
                            t.notes.push_back (n);
                    for (const auto& e : track.events)
                        if ((e.status & 0x0F) == channel)
                            t.events.push_back (e);
                    parsed.push_back (std::move (t));
                }
            }
        }
        for (auto& t : parsed)
            if (! t.isEmpty())
                file.tracks.push_back (std::move (t));
        return file;
    }
    catch (ReadError e)
    {
        switch (e)
        {
            case ReadError::notMIDI: error = "The file is not a Standard MIDI File."; break;
            case ReadError::unsupportedTiming: error = "MIDI files timed in SMPTE frames are not supported."; break;
            case ReadError::damaged: error = "The MIDI file is damaged."; break;
        }
        return std::nullopt;
    }
}
} // namespace mydaw
