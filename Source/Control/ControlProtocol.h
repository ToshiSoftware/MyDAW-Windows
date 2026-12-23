// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// External command control (docs/AI_CONTROL_PLAN_en.md of the Mac version;
// ControlProtocol.swift): JSON-RPC 2.0, one message per line, over the named
// pipe \\.\pipe\MyDAW-control. Values are juce::var (JSON objects are
// DynamicObjects), so commands read their parameters with Params below.

#pragma once

#include <juce_core/juce_core.h>

#include <optional>
#include <stdexcept>

namespace mydaw::control
{
/** Bumped when a command's parameters or results change incompatibly. */
constexpr int protocolVersion = 1;

/** The pipe MyDAW listens on (only this user can connect, never over the network). */
inline const char* const pipeName = "\\\\.\\pipe\\MyDAW-control";

/** Why a command failed. reason is what clients branch on; message is for
    people (and the AI) to read. */
struct ControlError : public std::exception
{
    enum class Reason
    {
        noProject, notFound, invalidParams, engineRunning, recording, needsConfirmation,
        busy, disabled, methodNotFound, parseError, internalError
    };

    ControlError (Reason reasonToUse, const juce::String& messageToUse,
                  const juce::String& fieldToUse = {}, const juce::String& hintToUse = {},
                  const juce::var& dataToUse = {});

    Reason reason;
    juce::String message, field, hint;
    juce::var data;   // an object with more details, or void

    static juce::String reasonName (Reason reason);
    /** JSON-RPC error code: the standard ones where they fit, else -32001. */
    int code() const;
    juce::var toVar() const;

    static ControlError missing (const juce::String& field);
    static ControlError invalid (const juce::String& field, const juce::String& expected);

    const char* what() const noexcept override { return "ControlError"; }
};

// Building results --------------------------------------------------------------

/** One key and value of an object built with obj(). */
using Entry = std::pair<juce::Identifier, juce::var>;

/** An object from keys and values: obj ({ { "id", id }, { "name", name } }). */
juce::var obj (std::initializer_list<Entry> entries = {});
/** Sets key on an object made by obj(). */
void set (juce::var& object, const juce::Identifier& key, const juce::var& value);
/** An array (juce::var holding an Array<var>). */
juce::var arr (juce::Array<juce::var> items = {});
void append (juce::var& array, const juce::var& item);
juce::var strings (const juce::StringArray& items);
/** Rounded to places decimals (positions to 0.001, dB to 0.01). */
double rounded (double value, int places);

/** A command's parameters with typed accessors that throw INVALID_PARAMS. */
class Params
{
public:
    Params() = default;
    explicit Params (const juce::var& valuesToUse) : values (valuesToUse) {}

    const juce::var& all() const { return values; }
    bool has (const juce::String& key) const;
    /** The value, or void when absent or null. */
    juce::var raw (const juce::String& key) const;

    std::optional<juce::String> string (const juce::String& key) const;
    juce::String requiredString (const juce::String& key) const;
    std::optional<double> number (const juce::String& key) const;
    std::optional<juce::int64> integer (const juce::String& key) const;
    std::optional<bool> boolean (const juce::String& key) const;
    /** An object (a var holding a DynamicObject). */
    std::optional<juce::var> object (const juce::String& key) const;
    std::optional<juce::Array<juce::var>> array (const juce::String& key) const;
    /** confirm: true, required by destructive commands. */
    bool isConfirmed() const;

    /** A number that is not a bool (JSON true / false are bools in a var). */
    static bool isNumber (const juce::var& value);
    /** A string that reads as a number ("12", "-1.5e3"). */
    static std::optional<double> numberFromString (const juce::String& text);

private:
    juce::var values;
};

/** One line of JSON in and out. */
namespace Json
{
    /** nullopt when the line is not JSON. */
    std::optional<juce::var> decode (const juce::String& line);
    /** One line (no raw newline: strings escape them), object keys sorted. */
    juce::String encode (const juce::var& value);
    /** Replaces what JSON cannot hold: infinite numbers become "inf" / "-inf", NaN null. */
    juce::var sanitize (const juce::var& value);
}
} // namespace mydaw::control
