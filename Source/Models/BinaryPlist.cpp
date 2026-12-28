// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "BinaryPlist.h"

#include <cstring>

namespace mydaw::BinaryPlist
{
namespace
{
constexpr int maximumDepth = 64;
constexpr int maximumObjects = 1000000;   // read in all: objects may refer to the same ones again and again

struct Reader
{
    const juce::uint8* bytes = nullptr;
    size_t size = 0;
    int offsetSize = 0, refSize = 0;
    juce::uint64 objectCount = 0, tableOffset = 0;
    bool failed = false;
    int objectsRead = 0;

    juce::uint64 unsignedAt (size_t at, int width)
    {
        if (width <= 0 || width > 8 || at + (size_t) width > size)
        {
            failed = true;
            return 0;
        }
        juce::uint64 v = 0;
        for (int i = 0; i < width; ++i)
            v = (v << 8) | bytes[at + (size_t) i];
        return v;
    }

    std::optional<size_t> objectOffset (juce::uint64 index)
    {
        if (index >= objectCount)
            return std::nullopt;
        const auto v = unsignedAt ((size_t) (tableOffset + index * (juce::uint64) offsetSize), offsetSize);
        if (failed || v >= size)
            return std::nullopt;
        return (size_t) v;
    }

    /** The count of an object whose marker is at `at`; moves `at` past it. */
    std::optional<juce::uint64> countOf (size_t& at)
    {
        const int info = bytes[at] & 0x0f;
        ++at;
        if (info != 0x0f)
            return (juce::uint64) info;
        if (at >= size || (bytes[at] & 0xf0) != 0x10)
            return std::nullopt;
        const int width = 1 << (bytes[at] & 0x0f);
        const auto v = unsignedAt (at + 1, width);
        if (failed)
            return std::nullopt;
        at += 1 + (size_t) width;
        return v;
    }

    std::optional<juce::var> object (juce::uint64 index, int depth)
    {
        if (depth > maximumDepth || ++objectsRead > maximumObjects)
            return std::nullopt;
        const auto start = objectOffset (index);
        if (! start.has_value())
            return std::nullopt;
        size_t at = *start;
        const int marker = bytes[at];
        const int type = marker >> 4, info = marker & 0x0f;

        switch (type)
        {
            case 0x0:
                if (info == 0x8) return juce::var (false);
                if (info == 0x9) return juce::var (true);
                return juce::var();
            case 0x1:
            {
                const int width = 1 << info;
                if (width > 16)
                    return std::nullopt;
                // 16-byte integers: the low 8 bytes.
                const auto raw = unsignedAt (at + 1 + (size_t) (width > 8 ? width - 8 : 0), std::min (width, 8));
                if (failed)
                    return std::nullopt;
                if (width < 8)
                    return raw <= (juce::uint64) std::numeric_limits<int>::max() ? juce::var ((int) raw)
                                                                                 : juce::var ((juce::int64) raw);
                const auto v = (juce::int64) raw;
                if (v >= std::numeric_limits<int>::min() && v <= std::numeric_limits<int>::max())
                    return juce::var ((int) v);
                return juce::var (v);
            }
            case 0x2:
            case 0x3:
            {
                const int width = type == 0x3 ? 8 : 1 << info;
                const auto raw = unsignedAt (at + 1, width);
                if (failed || (width != 4 && width != 8))
                    return std::nullopt;
                if (width == 4)
                {
                    const auto bits = (juce::uint32) raw;
                    float f;
                    std::memcpy (&f, &bits, 4);
                    return juce::var ((double) f);
                }
                double d;
                std::memcpy (&d, &raw, 8);
                return juce::var (d);
            }
            case 0x4:
            case 0x5:
            case 0x6:
            case 0x7:
            {
                const auto count = countOf (at);
                if (! count.has_value() || *count > size)   // also keeps count * 2 from overflowing
                    return std::nullopt;
                const juce::uint64 length = type == 0x6 ? *count * 2 : *count;
                if (length > size || at + length > size)
                    return std::nullopt;
                const auto* p = bytes + at;
                if (type == 0x4)
                    return juce::var (juce::MemoryBlock (p, (size_t) length));
                if (type == 0x5)
                {
                    juce::String s;
                    s.preallocateBytes ((size_t) length);
                    for (size_t i = 0; i < length; ++i)
                        s += (juce::juce_wchar) p[i];   // ASCII (bytes above 127 as Latin-1)
                    return juce::var (s);
                }
                if (type == 0x7)
                    return juce::var (juce::String::fromUTF8 ((const char*) p, (int) length));
                std::vector<juce::CharPointer_UTF16::CharType> units ((size_t) *count + 1, 0);
                for (size_t i = 0; i < *count; ++i)
                    units[i] = (juce::CharPointer_UTF16::CharType) ((p[i * 2] << 8) | p[i * 2 + 1]);
                return juce::var (juce::String (juce::CharPointer_UTF16 (units.data())));
            }
            case 0x8:
            {
                const auto v = unsignedAt (at + 1, info + 1);
                if (failed)
                    return std::nullopt;
                return juce::var ((juce::int64) v);
            }
            case 0xA:
            case 0xC:
            case 0xD:
            {
                const auto count = countOf (at);
                if (! count.has_value() || *count > objectCount)
                    return std::nullopt;
                auto ref = [&] (juce::uint64 i) -> std::optional<juce::uint64>
                {
                    const auto v = unsignedAt ((size_t) (at + i * (juce::uint64) refSize), refSize);
                    if (failed)
                        return std::nullopt;
                    return v;
                };
                if (type == 0xD)
                {
                    auto* dict = new juce::DynamicObject();
                    juce::var result (dict);
                    for (juce::uint64 i = 0; i < *count; ++i)
                    {
                        const auto k = ref (i), v = ref (*count + i);
                        if (! k.has_value() || ! v.has_value())
                            return std::nullopt;
                        const auto key = object (*k, depth + 1);
                        const auto value = object (*v, depth + 1);
                        if (! key.has_value() || ! value.has_value() || ! key->isString())
                            return std::nullopt;
                        dict->setProperty (juce::Identifier (key->toString().isEmpty() ? juce::String (" ") : key->toString()), *value);
                    }
                    return result;
                }
                juce::Array<juce::var> list;
                for (juce::uint64 i = 0; i < *count; ++i)
                {
                    const auto r = ref (i);
                    if (! r.has_value())
                        return std::nullopt;
                    const auto item = object (*r, depth + 1);
                    if (! item.has_value())
                        return std::nullopt;
                    list.add (*item);
                }
                return juce::var (list);
            }
            default:
                return std::nullopt;
        }
    }
};

// Writing -------------------------------------------------------------------------

struct Node
{
    const juce::var* value = nullptr;
    juce::String key;               // for dictionary keys (value == nullptr)
    std::vector<size_t> children;   // arrays: items; dictionaries: keys then values
};

void flatten (const juce::var& v, std::vector<Node>& nodes)
{
    const size_t index = nodes.size();
    nodes.push_back ({ &v, {}, {} });
    if (auto* object = v.getDynamicObject())
    {
        const auto& properties = object->getProperties();
        std::vector<size_t> keys, values;
        for (const auto& p : properties)
        {
            keys.push_back (nodes.size());
            nodes.push_back ({ nullptr, p.name.toString(), {} });
        }
        for (const auto& p : properties)
        {
            values.push_back (nodes.size());
            flatten (p.value, nodes);
        }
        keys.insert (keys.end(), values.begin(), values.end());
        nodes[index].children = std::move (keys);
    }
    else if (auto* array = v.getArray())
    {
        std::vector<size_t> items;
        for (const auto& item : *array)
        {
            items.push_back (nodes.size());
            flatten (item, nodes);
        }
        nodes[index].children = std::move (items);
    }
}

void putUnsigned (juce::MemoryOutputStream& out, juce::uint64 v, int width)
{
    for (int i = width - 1; i >= 0; --i)
        out.writeByte ((char) ((v >> (i * 8)) & 0xff));
}

void putMarkerWithCount (juce::MemoryOutputStream& out, int type, juce::uint64 count)
{
    if (count < 15)
    {
        out.writeByte ((char) ((type << 4) | (int) count));
        return;
    }
    out.writeByte ((char) ((type << 4) | 0x0f));
    if (count < 0x100)          { out.writeByte ((char) 0x10); putUnsigned (out, count, 1); }
    else if (count < 0x10000)   { out.writeByte ((char) 0x11); putUnsigned (out, count, 2); }
    else if (count < 0x100000000ull) { out.writeByte ((char) 0x12); putUnsigned (out, count, 4); }
    else                        { out.writeByte ((char) 0x13); putUnsigned (out, count, 8); }
}

void putString (juce::MemoryOutputStream& out, const juce::String& s)
{
    bool ascii = true;
    for (auto p = s.getCharPointer(); ! p.isEmpty(); ++p)
        if (*p >= 128)
            ascii = false;
    if (ascii)
    {
        putMarkerWithCount (out, 0x5, (juce::uint64) s.length());
        for (auto p = s.getCharPointer(); ! p.isEmpty(); ++p)
            out.writeByte ((char) *p);
        return;
    }
    // The raw UTF-16 units (surrogate pairs as two).
    std::vector<juce::uint16> units;
    const auto utf16 = s.toUTF16();
    for (auto* u = utf16.getAddress(); *u != 0; ++u)
        units.push_back ((juce::uint16) *u);
    putMarkerWithCount (out, 0x6, units.size());
    for (auto u : units)
        putUnsigned (out, u, 2);
}

int widthFor (juce::uint64 v)
{
    if (v < 0x100) return 1;
    if (v < 0x10000) return 2;
    if (v < 0x100000000ull) return 4;
    return 8;
}
} // namespace

std::optional<juce::var> read (const void* data, size_t size)
{
    if (data == nullptr || size < 8 + 32 || std::memcmp (data, "bplist00", 8) != 0)
        return std::nullopt;
    Reader r;
    r.bytes = static_cast<const juce::uint8*> (data);
    r.size = size;
    const size_t trailer = size - 32;
    r.offsetSize = r.bytes[trailer + 6];
    r.refSize = r.bytes[trailer + 7];
    r.objectCount = r.unsignedAt (trailer + 8, 8);
    const auto top = r.unsignedAt (trailer + 16, 8);
    r.tableOffset = r.unsignedAt (trailer + 24, 8);
    if (r.failed || r.offsetSize < 1 || r.offsetSize > 8 || r.refSize < 1 || r.refSize > 8
        || r.objectCount == 0 || r.tableOffset >= size
        || r.objectCount > (size - r.tableOffset) / (juce::uint64) r.offsetSize)
        return std::nullopt;
    auto result = r.object (top, 0);
    if (r.failed)
        return std::nullopt;
    return result;
}

juce::MemoryBlock write (const juce::var& value)
{
    std::vector<Node> nodes;
    flatten (value, nodes);
    const int refSize = widthFor (nodes.size());

    juce::MemoryOutputStream out;
    out.write ("bplist00", 8);
    std::vector<juce::uint64> offsets;
    offsets.reserve (nodes.size());
    for (const auto& node : nodes)
    {
        offsets.push_back ((juce::uint64) out.getPosition());
        if (node.value == nullptr)
        {
            putString (out, node.key);
            continue;
        }
        const auto& v = *node.value;
        if (v.isBool())
        {
            out.writeByte ((char) ((bool) v ? 0x09 : 0x08));
        }
        else if (v.isInt() || v.isInt64())
        {
            const auto i = (juce::int64) v;
            if (i < 0)
            {
                out.writeByte ((char) 0x13);
                putUnsigned (out, (juce::uint64) i, 8);
            }
            else
            {
                const int width = widthFor ((juce::uint64) i);
                // An 8-byte integer is signed: values ≥ 2^63 do not occur here.
                out.writeByte ((char) (0x10 | (width == 1 ? 0 : width == 2 ? 1 : width == 4 ? 2 : 3)));
                putUnsigned (out, (juce::uint64) i, width);
            }
        }
        else if (v.isDouble())
        {
            const double d = (double) v;
            juce::uint64 bits;
            std::memcpy (&bits, &d, 8);
            out.writeByte ((char) 0x23);
            putUnsigned (out, bits, 8);
        }
        else if (v.isString())
        {
            putString (out, v.toString());
        }
        else if (auto* block = v.getBinaryData())
        {
            putMarkerWithCount (out, 0x4, block->getSize());
            out.write (block->getData(), block->getSize());
        }
        else if (v.getDynamicObject() != nullptr)
        {
            putMarkerWithCount (out, 0xD, node.children.size() / 2);
            for (auto c : node.children)
                putUnsigned (out, c, refSize);
        }
        else if (v.isArray())
        {
            putMarkerWithCount (out, 0xA, node.children.size());
            for (auto c : node.children)
                putUnsigned (out, c, refSize);
        }
        else
        {
            out.writeByte ((char) 0x00);   // null
        }
    }

    const auto tableOffset = (juce::uint64) out.getPosition();
    const int offsetSize = widthFor (tableOffset);
    for (auto o : offsets)
        putUnsigned (out, o, offsetSize);

    // Trailer: 5 unused, sort version, offset size, ref size, counts.
    for (int i = 0; i < 6; ++i)
        out.writeByte (0);
    out.writeByte ((char) offsetSize);
    out.writeByte ((char) refSize);
    putUnsigned (out, nodes.size(), 8);
    putUnsigned (out, 0, 8);
    putUnsigned (out, tableOffset, 8);
    return out.getMemoryBlock();
}
} // namespace mydaw::BinaryPlist
