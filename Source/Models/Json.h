// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// JSON helpers for .mydaw files.
//
// The Mac version writes projects with Swift's JSONEncoder
// (outputFormatting = [.prettyPrinted, .sortedKeys]) and reads them with
// JSONDecoder. This writer produces the same layout (two-space indent,
// "key" : value, sorted keys, "\/" for slashes) and, unlike juce::JSON, keeps
// integers and floating-point numbers apart: Swift refuses 4.0 where an Int
// is expected. Floating-point numbers are written in their shortest
// round-trip form, as Swift does.
//
// The Reader mirrors JSONDecoder's rules: decode() fails on a missing key or
// a wrong type, decodeIfPresent() accepts a missing key (or null) but still
// fails on a wrong type. Failures are collected so a load can report them.

#pragma once

#include <juce_core/juce_core.h>

#include <optional>

namespace mydaw::json
{
/** Swift-style pretty-printed JSON with sorted keys. */
juce::String write (const juce::var& value);

/** A double holding the shortest decimal form of a Float, so the file shows
    0.70794576 rather than 0.7079457640647888 (as Swift encodes a Float). */
double fromFloat (float value);

/** var holding an integer that is always written without a fraction. */
inline juce::var integer (juce::int64 value) { return juce::var (value); }

/** True when objects and arrays lie deeper in each other than any file or
    command of MyDAW: juce::JSON would run out of stack reading them. */
bool isNestedTooDeeply (const juce::String& text);

/** A new JSON object. */
juce::var object();

/** Sets a property on an object made with object(). */
void set (juce::var& object, const juce::Identifier& key, const juce::var& value);

/** Decoding with JSONDecoder's rules. */
class Reader
{
public:
    explicit Reader (juce::StringArray& errorsToAppendTo, juce::String pathPrefix = {})
        : errors (errorsToAppendTo), path (std::move (pathPrefix)) {}

    Reader child (const juce::String& component) const;

    bool isObject (const juce::var& v) const { return v.getDynamicObject() != nullptr; }

    /** The value for key, or void when the key is absent (or v is not an object). */
    static juce::var get (const juce::var& v, const char* key);
    static bool has (const juce::var& v, const char* key);

    // Required values: a missing key or wrong type records an error.
    double      requireDouble (const juce::var& v, const char* key) const;
    juce::int64 requireInt    (const juce::var& v, const char* key) const;
    bool        requireBool   (const juce::var& v, const char* key) const;
    juce::String requireString (const juce::var& v, const char* key) const;
    juce::String requireUuid  (const juce::var& v, const char* key) const;
    juce::Array<juce::var> requireArray (const juce::var& v, const char* key) const;
    juce::var   requireObject (const juce::var& v, const char* key) const;

    // Optional values: absent or null gives nullopt; a wrong type records an error.
    std::optional<double>       optionalDouble (const juce::var& v, const char* key) const;
    std::optional<juce::int64>  optionalInt    (const juce::var& v, const char* key) const;
    std::optional<bool>         optionalBool   (const juce::var& v, const char* key) const;
    std::optional<juce::String> optionalString (const juce::var& v, const char* key) const;
    std::optional<juce::String> optionalUuid   (const juce::var& v, const char* key) const;
    std::optional<juce::Array<juce::var>> optionalArray (const juce::var& v, const char* key) const;
    std::optional<juce::var>    optionalObject (const juce::var& v, const char* key) const;

    // Values that are not under a key (array elements).
    std::optional<juce::int64> asInt (const juce::var& v, const juce::String& what) const;

    void fail (const juce::String& message) const;
    bool hasFailed() const { return errors.size() > 0; }

    static bool isValidUuid (const juce::String& s);

private:
    juce::StringArray& errors;
    juce::String path;

    juce::String where (const char* key) const;
    std::optional<double> toDouble (const juce::var& v) const;
    std::optional<juce::int64> toInt (const juce::var& v) const;
};

/** Uppercase hyphenated UUID, as Swift's UUID().uuidString. */
juce::String newUuid();

} // namespace mydaw::json
