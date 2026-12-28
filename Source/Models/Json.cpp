// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "Json.h"

#include <charconv>
#include <cmath>
#include <cstdlib>

namespace mydaw::json
{
bool isNestedTooDeeply (const juce::String& text)
{
    constexpr int maximumDepth = 200;
    int depth = 0;
    bool inString = false;
    for (const char* p = text.toRawUTF8(); *p != 0; ++p)
    {
        if (inString)
        {
            if (*p == '\\' && p[1] != 0)
                ++p;
            else if (*p == '"')
                inString = false;
        }
        else if (*p == '"')
            inString = true;
        else if (*p == '{' || *p == '[')
        {
            if (++depth > maximumDepth)
                return true;
        }
        else if (*p == '}' || *p == ']')
            --depth;
    }
    return false;
}

namespace
{
void writeIndent (juce::MemoryOutputStream& out, int level)
{
    for (int i = 0; i < level; ++i)
        out << "  ";
}

void writeString (juce::MemoryOutputStream& out, const juce::String& s)
{
    out << '"';
    for (auto p = s.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        switch (c)
        {
            case '"':  out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '/':  out << "\\/";  break;   // as Swift's JSONEncoder
            case '\n': out << "\\n";  break;
            case '\r': out << "\\r";  break;
            case '\t': out << "\\t";  break;
            case '\b': out << "\\b";  break;
            case '\f': out << "\\f";  break;
            default:
                if (c < 0x20)
                    out << "\\u" << juce::String::toHexString ((int) c).paddedLeft ('0', 4);
                else
                    out << juce::String::charToString (c);
                break;
        }
    }
    out << '"';
}

void writeDouble (juce::MemoryOutputStream& out, double d)
{
    if (! std::isfinite (d))
    {
        // JSON has no infinity or NaN (Swift would refuse to encode them).
        out << "0";
        return;
    }
    char buffer[64];
    const auto result = std::to_chars (buffer, buffer + sizeof (buffer), d);
    out.write (buffer, (size_t) (result.ptr - buffer));
}

int compareKeys (const juce::String& a, const juce::String& b)
{
    // Same order as the Mac version's JSONEncoder(.sortedKeys): plain code-point order,
    // so "beatUnit" comes before "beatsPerBar" (checked against a file saved on the Mac).
    return a.compare (b);
}

void writeValue (juce::MemoryOutputStream& out, const juce::var& v, int level)
{
    if (v.isVoid() || v.isUndefined())
    {
        out << "null";
    }
    else if (v.isBool())
    {
        out << ((bool) v ? "true" : "false");
    }
    else if (v.isInt() || v.isInt64())
    {
        out << juce::String ((juce::int64) v);
    }
    else if (v.isDouble())
    {
        writeDouble (out, (double) v);
    }
    else if (v.isString())
    {
        writeString (out, v.toString());
    }
    else if (auto* array = v.getArray())
    {
        if (array->isEmpty())
        {
            out << "[\n\n";
            writeIndent (out, level);
            out << "]";
            return;
        }
        out << "[\n";
        for (int i = 0; i < array->size(); ++i)
        {
            writeIndent (out, level + 1);
            writeValue (out, array->getReference (i), level + 1);
            out << (i + 1 < array->size() ? ",\n" : "\n");
        }
        writeIndent (out, level);
        out << "]";
    }
    else if (auto* object = v.getDynamicObject())
    {
        const auto& props = object->getProperties();
        if (props.isEmpty())
        {
            out << "{\n\n";
            writeIndent (out, level);
            out << "}";
            return;
        }
        juce::StringArray keys;
        for (const auto& p : props)
            keys.add (p.name.toString());
        std::sort (keys.begin(), keys.end(),
                   [] (const juce::String& a, const juce::String& b) { return compareKeys (a, b) < 0; });

        out << "{\n";
        for (int i = 0; i < keys.size(); ++i)
        {
            writeIndent (out, level + 1);
            writeString (out, keys[i]);
            out << " : ";
            writeValue (out, props[juce::Identifier (keys[i])], level + 1);
            out << (i + 1 < keys.size() ? ",\n" : "\n");
        }
        writeIndent (out, level);
        out << "}";
    }
    else
    {
        out << "null";
    }
}
} // namespace

juce::String write (const juce::var& value)
{
    juce::MemoryOutputStream out;
    writeValue (out, value, 0);
    return out.toUTF8();
}

double fromFloat (float value)
{
    if (! std::isfinite (value))
        return 0.0;
    char buffer[64];
    const auto result = std::to_chars (buffer, buffer + sizeof (buffer) - 1, value);
    *result.ptr = 0;
    return std::strtod (buffer, nullptr);
}

juce::var object()
{
    return juce::var (new juce::DynamicObject());
}

void set (juce::var& object, const juce::Identifier& key, const juce::var& value)
{
    if (auto* o = object.getDynamicObject())
        o->setProperty (key, value);
}

juce::String newUuid()
{
    return juce::Uuid().toDashedString().toUpperCase();
}

//==============================================================================
Reader Reader::child (const juce::String& component) const
{
    return Reader (errors, path.isEmpty() ? component : path + "." + component);
}

juce::var Reader::get (const juce::var& v, const char* key)
{
    if (auto* o = v.getDynamicObject())
        return o->getProperty (juce::Identifier (key));
    return {};
}

bool Reader::has (const juce::var& v, const char* key)
{
    if (auto* o = v.getDynamicObject())
        return o->hasProperty (juce::Identifier (key));
    return false;
}

juce::String Reader::where (const char* key) const
{
    return path.isEmpty() ? juce::String (key) : path + "." + key;
}

void Reader::fail (const juce::String& message) const
{
    errors.add (message);
}

bool Reader::isValidUuid (const juce::String& s)
{
    if (s.length() != 36)
        return false;
    for (int i = 0; i < 36; ++i)
    {
        const auto c = s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23)
        {
            if (c != '-')
                return false;
        }
        else if (juce::CharacterFunctions::getHexDigitValue (c) < 0)
        {
            return false;
        }
    }
    return true;
}

std::optional<double> Reader::toDouble (const juce::var& v) const
{
    if (v.isDouble() || v.isInt() || v.isInt64())
        return (double) v;
    return std::nullopt;
}

std::optional<juce::int64> Reader::toInt (const juce::var& v) const
{
    if (v.isInt() || v.isInt64())
        return (juce::int64) v;
    if (v.isDouble())
    {
        // JSONDecoder takes 4.0 as an Int, but not 4.5.
        const auto d = (double) v;
        if (std::isfinite (d) && d == std::floor (d) && std::abs (d) < 9.2e18)
            return (juce::int64) d;
    }
    return std::nullopt;
}

static bool isNull (const juce::var& v) { return v.isVoid() || v.isUndefined(); }

#define MYDAW_REQUIRE(TYPE_NAME, CONVERT)                                                       \
    if (! has (v, key)) { fail ("Missing key: " + where (key)); return {}; }                    \
    const auto value = get (v, key);                                                            \
    if (auto converted = CONVERT) return *converted;                                            \
    fail ("Expected " TYPE_NAME ": " + where (key));                                            \
    return {};

#define MYDAW_OPTIONAL(TYPE_NAME, CONVERT)                                                      \
    if (! has (v, key)) return std::nullopt;                                                    \
    const auto value = get (v, key);                                                            \
    if (isNull (value)) return std::nullopt;                                                    \
    if (auto converted = CONVERT) return converted;                                             \
    fail ("Expected " TYPE_NAME ": " + where (key));                                            \
    return std::nullopt;

namespace
{
std::optional<bool> boolOf (const juce::var& v) { return v.isBool() ? std::optional<bool> ((bool) v) : std::nullopt; }
std::optional<juce::String> stringOf (const juce::var& v) { return v.isString() ? std::optional<juce::String> (v.toString()) : std::nullopt; }
std::optional<juce::String> uuidOf (const juce::var& v)
{
    if (v.isString() && Reader::isValidUuid (v.toString()))
        return v.toString().toUpperCase();
    return std::nullopt;
}
std::optional<juce::Array<juce::var>> arrayOf (const juce::var& v)
{
    if (auto* a = v.getArray())
        return *a;
    return std::nullopt;
}
std::optional<juce::var> objectOf (const juce::var& v)
{
    return v.getDynamicObject() != nullptr ? std::optional<juce::var> (v) : std::nullopt;
}
} // namespace

double       Reader::requireDouble (const juce::var& v, const char* key) const { MYDAW_REQUIRE ("a number", toDouble (value)) }
juce::int64  Reader::requireInt    (const juce::var& v, const char* key) const { MYDAW_REQUIRE ("an integer", toInt (value)) }
bool         Reader::requireBool   (const juce::var& v, const char* key) const { MYDAW_REQUIRE ("a Boolean", boolOf (value)) }
juce::String Reader::requireString (const juce::var& v, const char* key) const { MYDAW_REQUIRE ("a string", stringOf (value)) }
juce::String Reader::requireUuid   (const juce::var& v, const char* key) const { MYDAW_REQUIRE ("a UUID", uuidOf (value)) }
juce::Array<juce::var> Reader::requireArray (const juce::var& v, const char* key) const { MYDAW_REQUIRE ("an array", arrayOf (value)) }
juce::var    Reader::requireObject (const juce::var& v, const char* key) const { MYDAW_REQUIRE ("an object", objectOf (value)) }

std::optional<double>       Reader::optionalDouble (const juce::var& v, const char* key) const { MYDAW_OPTIONAL ("a number", toDouble (value)) }
std::optional<juce::int64>  Reader::optionalInt    (const juce::var& v, const char* key) const { MYDAW_OPTIONAL ("an integer", toInt (value)) }
std::optional<bool>         Reader::optionalBool   (const juce::var& v, const char* key) const { MYDAW_OPTIONAL ("a Boolean", boolOf (value)) }
std::optional<juce::String> Reader::optionalString (const juce::var& v, const char* key) const { MYDAW_OPTIONAL ("a string", stringOf (value)) }
std::optional<juce::String> Reader::optionalUuid   (const juce::var& v, const char* key) const { MYDAW_OPTIONAL ("a UUID", uuidOf (value)) }
std::optional<juce::Array<juce::var>> Reader::optionalArray (const juce::var& v, const char* key) const { MYDAW_OPTIONAL ("an array", arrayOf (value)) }
std::optional<juce::var>    Reader::optionalObject (const juce::var& v, const char* key) const { MYDAW_OPTIONAL ("an object", objectOf (value)) }

#undef MYDAW_REQUIRE
#undef MYDAW_OPTIONAL

std::optional<juce::int64> Reader::asInt (const juce::var& v, const juce::String& what) const
{
    if (auto i = toInt (v))
        return i;
    fail ("Expected an integer: " + (path.isEmpty() ? what : path + "." + what));
    return std::nullopt;
}

} // namespace mydaw::json
