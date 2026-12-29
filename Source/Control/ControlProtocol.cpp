// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ControlProtocol.h"
#include "../Models/Json.h"

#include <cmath>

namespace mydaw::control
{
ControlError::ControlError (Reason reasonToUse, const juce::String& messageToUse,
                            const juce::String& fieldToUse, const juce::String& hintToUse,
                            const juce::var& dataToUse)
    : reason (reasonToUse), message (messageToUse), field (fieldToUse), hint (hintToUse), data (dataToUse)
{
}

juce::String ControlError::reasonName (Reason reason)
{
    switch (reason)
    {
        case Reason::noProject:         return "NO_PROJECT";
        case Reason::notFound:          return "NOT_FOUND";
        case Reason::invalidParams:     return "INVALID_PARAMS";
        case Reason::engineRunning:     return "ENGINE_RUNNING";
        case Reason::recording:         return "RECORDING";
        case Reason::needsConfirmation: return "NEEDS_CONFIRMATION";
        case Reason::busy:              return "BUSY";
        case Reason::disabled:          return "DISABLED";
        case Reason::methodNotFound:    return "METHOD_NOT_FOUND";
        case Reason::parseError:        return "PARSE_ERROR";
        case Reason::internalError:     return "INTERNAL";
    }
    return "INTERNAL";
}

int ControlError::code() const
{
    switch (reason)
    {
        case Reason::parseError:     return -32700;
        case Reason::methodNotFound: return -32601;
        case Reason::invalidParams:  return -32602;
        case Reason::internalError:  return -32603;
        default:                     return -32001;
    }
}

juce::var ControlError::toVar() const
{
    auto details = obj();
    if (auto* object = data.getDynamicObject())
        for (const auto& property : object->getProperties())
            set (details, property.name, property.value);
    set (details, "reason", reasonName (reason));
    if (field.isNotEmpty())
        set (details, "field", field);
    if (hint.isNotEmpty())
        set (details, "hint", hint);
    return obj ({ { "code", code() }, { "message", message }, { "data", details } });
}

ControlError ControlError::missing (const juce::String& field)
{
    return ControlError (Reason::invalidParams, "Missing parameter '" + field + "'.", field);
}

ControlError ControlError::invalid (const juce::String& field, const juce::String& expected)
{
    return ControlError (Reason::invalidParams, "Parameter '" + field + "' must be " + expected + ".", field);
}

// ---------------------------------------------------------------------------

juce::var obj (std::initializer_list<Entry> entries)
{
    auto* object = new juce::DynamicObject();
    for (const auto& entry : entries)
        object->setProperty (entry.first, entry.second);
    return juce::var (object);
}

void set (juce::var& object, const juce::Identifier& key, const juce::var& value)
{
    if (auto* dynamic = object.getDynamicObject())
        dynamic->setProperty (key, value);
}

juce::var arr (juce::Array<juce::var> items)
{
    return juce::var (std::move (items));
}

void append (juce::var& array, const juce::var& item)
{
    if (auto* items = array.getArray())
        items->add (item);
}

juce::var strings (const juce::StringArray& items)
{
    juce::Array<juce::var> result;
    for (const auto& item : items)
        result.add (item);
    return arr (std::move (result));
}

double rounded (double value, int places)
{
    if (! std::isfinite (value))
        return value;
    const double scale = std::pow (10.0, places);
    return std::round (value * scale) / scale;
}

// ---------------------------------------------------------------------------

bool Params::has (const juce::String& key) const
{
    auto* object = values.getDynamicObject();
    if (object == nullptr || ! object->hasProperty (key))
        return false;
    const auto& value = object->getProperty (key);
    return ! value.isVoid() && ! value.isUndefined();
}

juce::var Params::raw (const juce::String& key) const
{
    return has (key) ? values.getDynamicObject()->getProperty (key) : juce::var();
}

bool Params::isNumber (const juce::var& value)
{
    // JSON's 1e999 reads as infinity: not a number for any command.
    return ! value.isBool() && (value.isInt() || value.isInt64() || value.isDouble()) && std::isfinite ((double) value);
}

std::optional<double> Params::numberFromString (const juce::String& text)
{
    const auto trimmed = text.trim();
    if (trimmed.isEmpty() || ! trimmed.containsOnly ("0123456789+-.eE"))
        return std::nullopt;
    if (! trimmed.containsAnyOf ("0123456789"))
        return std::nullopt;
    const double value = trimmed.getDoubleValue();
    return std::isfinite (value) ? std::optional<double> (value) : std::nullopt;
}

std::optional<juce::String> Params::string (const juce::String& key) const
{
    const auto value = raw (key);
    if (value.isVoid())
        return std::nullopt;
    if (! value.isString())
        throw ControlError::invalid (key, "a string");
    return value.toString();
}

juce::String Params::requiredString (const juce::String& key) const
{
    if (auto value = string (key))
        return *value;
    throw ControlError::missing (key);
}

std::optional<double> Params::number (const juce::String& key) const
{
    const auto value = raw (key);
    if (value.isVoid())
        return std::nullopt;
    if (isNumber (value))
        return (double) value;
    if (value.isString())
        if (auto number = numberFromString (value.toString()))
            return number;
    throw ControlError::invalid (key, "a number");
}

std::optional<juce::int64> Params::integer (const juce::String& key) const
{
    const auto value = number (key);
    if (! value)
        return std::nullopt;
    if (std::round (*value) != *value || std::abs (*value) >= 1e15)
        throw ControlError::invalid (key, "a whole number");
    return (juce::int64) *value;
}

std::optional<bool> Params::boolean (const juce::String& key) const
{
    const auto value = raw (key);
    if (value.isVoid())
        return std::nullopt;
    if (! value.isBool())
        throw ControlError::invalid (key, "true or false");
    return (bool) value;
}

std::optional<juce::var> Params::object (const juce::String& key) const
{
    const auto value = raw (key);
    if (value.isVoid())
        return std::nullopt;
    if (value.getDynamicObject() == nullptr)
        throw ControlError::invalid (key, "an object");
    return value;
}

std::optional<juce::Array<juce::var>> Params::array (const juce::String& key) const
{
    const auto value = raw (key);
    if (value.isVoid())
        return std::nullopt;
    if (! value.isArray())
        throw ControlError::invalid (key, "an array");
    return *value.getArray();
}

bool Params::isConfirmed() const
{
    const auto value = raw ("confirm");
    return value.isBool() && (bool) value;
}

// ---------------------------------------------------------------------------

namespace Json
{
std::optional<juce::var> decode (const juce::String& line)
{
    juce::var result;
    if (mydaw::json::isNestedTooDeeply (line) || juce::JSON::parse (line, result).failed())
        return std::nullopt;
    return result;
}

juce::var sanitize (const juce::var& value)
{
    if (auto* object = value.getDynamicObject())
    {
        // Keys sorted, as the Mac version writes them.
        std::vector<std::pair<juce::String, juce::var>> entries;
        for (const auto& property : object->getProperties())
            entries.emplace_back (property.name.toString(), property.value);
        std::sort (entries.begin(), entries.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
        auto* copy = new juce::DynamicObject();
        for (const auto& entry : entries)
            copy->setProperty (entry.first, sanitize (entry.second));
        return juce::var (copy);
    }
    if (auto* items = value.getArray())
    {
        juce::Array<juce::var> copy;
        copy.ensureStorageAllocated (items->size());
        for (const auto& item : *items)
            copy.add (sanitize (item));
        return juce::var (std::move (copy));
    }
    if (value.isDouble())
    {
        const double number = value;
        if (std::isnan (number))
            return {};
        if (std::isinf (number))
            return number > 0 ? juce::var ("inf") : juce::var ("-inf");
    }
    return value;
}

juce::String encode (const juce::var& value)
{
    return juce::JSON::toString (sanitize (value), true);
}
} // namespace Json
} // namespace mydaw::control
