// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ChordTones.h"
#include "MIDITiming.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <string_view>

namespace mydaw
{
namespace
{
using Text = std::u32string;

constexpr char32_t triangle = 0x25B3, slashedO = 0xF8, degree = 0xB0;

char32_t lowered (char32_t c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
bool isDigit (char32_t c) { return c >= '0' && c <= '9'; }

/** One spelling for the signs that have several, without spaces. */
Text plainText (const juce::String& name)
{
    Text text;
    for (auto p = name.getCharPointer(); ! p.isEmpty();)
    {
        auto c = (char32_t) p.getAndAdvance();
        if (c >= 0xFF01 && c <= 0xFF5E)   // full width
            c -= 0xFEE0;
        switch (c)
        {
            case 0x266F:              c = '#'; break;       // sharp sign
            case 0x266D:              c = 'b'; break;       // flat sign
            case 0x2212: case 0x2013: c = '-'; break;
            case 0x0394: case 0x2206: c = triangle; break;
            case 0x00D8:              c = slashedO; break;
            case 0x00BA:              c = degree; break;
            case '[':                 c = '('; break;
            case ']':                 c = ')'; break;
            default: break;
        }
        if (c != 0x3000 && c != 0xA0 && ! juce::CharacterFunctions::isWhitespace ((juce::juce_wchar) c))
            text += c;
    }
    return text;
}

/** Takes a note name off the front. */
std::optional<int> takeNote (Text& text, bool allowsLowercase = false)
{
    static const std::map<char32_t, int> letters { { 'C', 0 }, { 'D', 2 }, { 'E', 4 }, { 'F', 5 }, { 'G', 7 }, { 'A', 9 }, { 'B', 11 } };
    if (text.empty())
        return std::nullopt;
    auto first = text.front();
    if (allowsLowercase && first >= 'a' && first <= 'z')
        first -= 32;
    const auto found = letters.find (first);
    if (found == letters.end())
        return std::nullopt;
    int pitch = found->second;
    text.erase (0, 1);
    while (! text.empty() && (text.front() == '#' || text.front() == 'b'))
    {
        pitch += text.front() == '#' ? 1 : -1;
        text.erase (0, 1);
    }
    return ((pitch % 12) + 12) % 12;
}

/** Takes "/B" or "onB" off the end. "/9" is a tension and stays. */
std::optional<int> takeBass (Text& text)
{
    for (size_t length = 1; length <= 2; ++length)
        for (size_t start = text.size(); start-- > 0;)
        {
            if (start + length >= text.size())
                continue;
            const bool isMark = length == 1 ? text[start] == '/' : lowered (text[start]) == 'o' && lowered (text[start + 1]) == 'n';
            if (! isMark)
                continue;
            auto rest = text.substr (start + length);
            const auto bass = takeNote (rest);
            if (! bass.has_value() || ! rest.empty())
                continue;
            text.erase (start);
            return bass;
        }
    return std::nullopt;
}

/** Reads everything after the root's name. */
struct BodyReader
{
    const Text& body;
    size_t position = 0;

    std::set<int> third { 4 }, fifth { 7 }, added, removed;
    bool fifthIsAltered = false;
    std::optional<int> seventh;
    /** "M" before the number: 7, 9, 11 and 13 then hold the major seventh. */
    bool isMajorSeventh = false;

    bool take (std::u32string_view word, bool anyCase = true)
    {
        if (position + word.size() > body.size())
            return false;
        for (size_t i = 0; i < word.size(); ++i)
        {
            const auto c = body[position + i];
            if ((anyCase ? lowered (c) : c) != word[i])
                return false;
        }
        position += word.size();
        return true;
    }

    std::optional<int> takeNumber()
    {
        if (take (U"13"))
            return 13;
        if (take (U"11"))
            return 11;
        if (position < body.size() && body[position] >= '2' && body[position] <= '9' && body[position] != '8')
            return (int) (body[position++] - '0');
        return std::nullopt;
    }

    /** The note number of the scale, shift half tones off. */
    void addTone (int number, int shift)
    {
        if (number == 5 && shift != 0)
        {
            if (! fifthIsAltered)
                fifth.clear();
            fifthIsAltered = true;
            fifth.insert (7 + shift);
            return;
        }
        if (number == 7)
        {
            seventh = shift > 0 || isMajorSeventh ? 11 : 10;
            return;
        }
        static const std::map<int, int> scale { { 2, 2 }, { 3, 4 }, { 4, 5 }, { 5, 7 }, { 6, 9 }, { 9, 2 }, { 11, 5 }, { 13, 9 } };
        if (const auto found = scale.find (number); found != scale.end())
            added.insert ((found->second + shift + 12) % 12);
    }

    /** Half tones above the root. */
    std::optional<std::set<int>> read()
    {
        bool isDiminished = false;
        // In brackets or after "/": the number is that note alone.
        int depth = 0;
        bool afterSlash = false;

        while (position < body.size())
        {
            const bool isStart = position == 0;
            if (take (U"("))
            {
                ++depth;
                continue;
            }
            if (take (U")"))
            {
                depth = std::max (0, depth - 1);
                continue;
            }
            // Comma, full stop, and the Japanese middle dot and comma.
            if (take (U",") || take (U".") || take (U"\u30FB") || take (U"\u3001") || take (U"\uFF64") || take (U"\uFF65"))
                continue;
            if (take (U"/"))
            {
                afterSlash = true;
                continue;
            }
            if (take (U"add"))
            {
                const int shift = take (U"#") || take (U"+") ? 1 : take (U"b") || take (U"-") ? -1 : 0;
                const auto number = takeNumber();
                if (! number.has_value())
                    return std::nullopt;
                addTone (*number, shift);
                continue;
            }
            if (take (U"omit") || take (U"no"))
            {
                const auto number = takeNumber();
                if (! number.has_value())
                    return std::nullopt;
                if (! take (U"rd"))
                    take (U"th");
                if (*number == 3)
                    removed.insert ({ 3, 4 });
                if (*number == 5)
                    removed.insert (7);
                continue;
            }
            if (take (U"sus"))
            {
                third.clear();
                for (;;)
                {
                    if (take (U"2"))
                        third.insert (2);
                    else if (take (U"4"))
                        third.insert (5);
                    else
                        break;
                }
                if (third.empty())
                    third = { 5 };
                continue;
            }
            if (take (U"dim") || take (U"\u00B0") || (isStart && take (U"o", false)))
            {
                third = { 3 };
                fifth = { 6 };
                isDiminished = true;
                continue;
            }
            if (take (U"\u00F8"))
            {
                third = { 3 };
                fifth = { 6 };
                seventh = 10;
                continue;
            }
            if (take (U"aug"))
            {
                fifth = { 8 };
                continue;
            }
            if (take (U"alt"))
            {
                fifth = { 6, 8 };
                seventh = 10;
                added.insert ({ 1, 3 });
                continue;
            }
            if (take (U"dom"))
                continue;
            if (take (U"\u25B3"))
            {
                isMajorSeventh = true;
                // Alone it is the major seventh chord.
                if (position == body.size() || ! isDigit (body[position]))
                    seventh = 11;
                continue;
            }
            // "madd9" is a minor chord.
            const auto here = position;
            const bool isMinorAdd = take (U"madd");
            position = here;
            if (! isMinorAdd && (take (U"major") || take (U"maj") || take (U"ma") || take (U"M", false)))
            {
                isMajorSeventh = true;
                continue;
            }
            if (take (U"minor") || take (U"min") || take (U"mi") || take (U"m", false))
            {
                third = { 3 };
                continue;
            }
            const bool isSharp = take (U"#") || take (U"+");
            const bool isFlat = ! isSharp && (take (U"b") || take (U"-"));
            if (isSharp || isFlat)
            {
                const auto sign = body[position - 1];
                const auto mark = position;
                if (const auto number = takeNumber(); number.has_value() && (sign == '#' || sign == 'b' || ! isStart || *number == 5)
                                                      && (sign != '+' || *number == 5 || *number == 9 || *number == 11 || *number == 13))
                {
                    addTone (*number, isSharp ? 1 : -1);
                    continue;
                }
                position = mark;
                // "C+" and "C+7": augmented. "C-" and "C-7": minor.
                if (sign == '+')
                    fifth = { 8 };
                else if (sign == '-' && isStart)
                    third = { 3 };
                else
                    return std::nullopt;
                continue;
            }
            const auto number = takeNumber();
            if (! number.has_value())
                return std::nullopt;
            if (depth > 0 || afterSlash)
            {
                addTone (*number, 0);
                afterSlash = false;
                continue;
            }
            switch (*number)
            {
                case 2: added.insert (2); break;
                case 4: third = { 5 }; break;
                case 5: third.clear(); break;
                case 6: added.insert (9); break;
                case 7: seventh = isMajorSeventh ? 11 : isDiminished ? 9 : 10; break;
                case 9: case 11: case 13:
                    // "69" is a sixth chord with the ninth.
                    if (*number != 9 || added.count (9) == 0)
                        seventh = isMajorSeventh ? 11 : 10;
                    added.insert (2);
                    if (*number == 11)
                        added.insert (5);
                    if (*number == 13)
                        added.insert (9);
                    break;
                default: return std::nullopt;
            }
        }

        auto tones = third;
        tones.insert (fifth.begin(), fifth.end());
        for (const int tone : removed)
            tones.erase (tone);
        tones.insert (added.begin(), added.end());
        tones.insert (0);
        if (seventh.has_value())
            tones.insert (*seventh);
        return tones;
    }
};

juce::int64 ticksOf (double beat)
{
    return (juce::int64) std::llround (juce::jlimit (-1.0e12, 1.0e12, beat * (double) MIDITiming::ticksPerBeat));
}
} // namespace

std::optional<std::set<int>> ChordName::pitchClasses (const juce::String& name)
{
    auto text = plainText (name);
    const auto root = takeNote (text, true);
    if (! root.has_value())
        return std::nullopt;
    const auto bass = takeBass (text);
    const auto tones = BodyReader { text }.read();
    if (! tones.has_value())
        return std::nullopt;
    std::set<int> result;
    for (const int tone : *tones)
        result.insert ((tone + *root) % 12);
    if (bass.has_value())
        result.insert (*bass);
    return result;
}

ChordTones::ChordTones (std::vector<ChordEvent> source) : sourceChords (std::move (source))
{
    for (const auto& chord : sourceChords)
        spans.push_back ({ ticksOf (chord.startBeat), ticksOf (chord.endBeat()), ChordName::pitchClasses (chord.name) });
}

std::optional<bool> ChordTones::holds (int pitch, juce::int64 startTick, juce::int64 lengthTicks) const
{
    const auto tick = startTick + std::min (slackTicks, std::max<juce::int64> (0, lengthTicks) / 2);
    const auto span = std::partition_point (spans.begin(), spans.end(), [tick] (const Span& s) { return s.end <= tick; });
    if (span == spans.end() || span->start > tick || ! span->pitchClasses.has_value())
        return std::nullopt;
    return span->pitchClasses->count (pitch % 12) > 0;
}
} // namespace mydaw
