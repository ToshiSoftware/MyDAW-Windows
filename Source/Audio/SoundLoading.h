// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Asks one of MyDAW's own sample instruments (installed apart from MyDAW)
// whether it is still reading its sounds (InstrumentSoundLoading on the Mac,
// where the question goes through an Audio Unit message channel). Here it is
// an interface of the VST3 component, got with queryInterface; a plug-in
// without it is never loading. The instruments hold the same definition:
// never change the ID or the functions.
//
// The first three functions are those of Steinberg::FUnknown, written out so
// that neither side needs the SDK's headers.

#pragma once

#include <cstdint>

namespace mydaw::SoundLoading
{
struct Unknown
{
    virtual int32_t queryInterface (const char* interfaceID, void** object) = 0;
    virtual uint32_t addRef() = 0;
    virtual uint32_t release() = 0;

protected:
    ~Unknown() = default;
};

struct Interface : Unknown
{
    /** 1 while sounds are being read, else 0. Message thread. */
    virtual int32_t isLoadingSounds() = 0;

protected:
    ~Interface() = default;
};

/** "MyDAW.sndLoading" */
inline constexpr char interfaceID[16] = { 'M', 'y', 'D', 'A', 'W', '.', 's', 'n', 'd', 'L', 'o', 'a', 'd', 'i', 'n', 'g' };

/** component: a Steinberg::Vst::IComponent, or nullptr. */
inline bool ask (void* component)
{
    if (component == nullptr)
        return false;
    void* object = nullptr;
    if (static_cast<Unknown*> (component)->queryInterface (interfaceID, &object) != 0 || object == nullptr)
        return false;
    auto* answer = static_cast<Interface*> (object);
    const bool loading = answer->isLoadingSounds() != 0;
    answer->release();
    return loading;
}
} // namespace mydaw::SoundLoading
