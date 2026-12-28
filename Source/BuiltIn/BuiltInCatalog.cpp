// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "BuiltInCatalog.h"
#include "BuiltInProcessor.h"
#include "MyAmbient.h"
#include "MyChannelStrip.h"
#include "MyChorusPan.h"
#include "MyDeEsser.h"
#include "MyDelay.h"
#include "MyExpander.h"
#include "MyMaximizer.h"
#include "MyOverDrive.h"
#include "MyReverb.h"
#include "MyTuner.h"
#include "Editor/Editors.h"
#include "../Models/ClipEditing.h"

namespace mydaw::BuiltIn
{
namespace
{
std::vector<BuiltInEffect> makeEffects()
{
    std::vector<BuiltInEffect> list;

    using MakeEditor = std::function<juce::AudioProcessorEditor* (BuiltInProcessor&)>;
    auto add = [&list] (const char* name, const char* subtype, juce::uint32 version, int height,
                        std::function<std::unique_ptr<fx::Kernel>()> makeKernel, MakeEditor makeEditor,
                        bool hidden = false)
    {
        BuiltInEffect e;
        e.name = name;
        e.subtype = fx::fourCC (subtype);
        e.version = version;
        e.stateKey = juce::String (name) + "Parameters";
        e.editorWidth = 300;
        e.editorHeight = height;
        e.hiddenFromInserts = hidden;
        e.makeKernel = std::move (makeKernel);
        e.makeEditor = std::move (makeEditor);
        list.push_back (std::move (e));
    };
    // MyPlugInCatalog.swift's order.
    add ("MyReverb", "MRev", 0x00020000, 609, [] { return std::make_unique<fx::ReverbKernel>(); }, fxui::makeReverbEditor);
    add ("MyDelay", "MDly", 0x00010000, 540, [] { return std::make_unique<fx::DelayKernel>(); }, fxui::makeDelayEditor);
    add ("MyChannelStrip", "MStp", 0x00010000, 494, [] { return std::make_unique<fx::ChannelStripKernel>(); }, fxui::makeChannelStripEditor);
    add ("MyMaximizer", "MMax", 0x00010000, 460, [] { return std::make_unique<fx::MaximizerKernel>(); }, fxui::makeMaximizerEditor);
    add ("MyChorusPan", "MChP", 0x00010000, 460, [] { return std::make_unique<fx::ChorusPanKernel>(); }, fxui::makeChorusPanEditor);
    add ("MyTuner", "MTun", 0x00010000, 300, [] { return std::make_unique<fx::TunerKernel>(); }, nullptr, true);
    add ("MyDeEsser", "MDes", 0x00010000, 500, [] { return std::make_unique<fx::DeEsserKernel>(); }, fxui::makeDeEsserEditor);
    add ("MyExpander", "MExp", 0x00010000, 402, [] { return std::make_unique<fx::ExpanderKernel>(); }, fxui::makeExpanderEditor);
    add ("MyOverDrive", "MOvd", 0x00010000, 424, [] { return std::make_unique<fx::OverDriveKernel>(); }, fxui::makeOverDriveEditor);
    add ("MyAmbient", "MAmb", 0x00010000, 416, [] { return std::make_unique<fx::AmbientKernel>(); }, fxui::makeAmbientEditor);

    return list;
}
} // namespace

const std::vector<BuiltInEffect>& effects()
{
    static const std::vector<BuiltInEffect> list = makeEffects();
    return list;
}

const BuiltInEffect* find (juce::uint32 subtype)
{
    for (const auto& e : effects())
        if (e.subtype == subtype)
            return &e;
    return nullptr;
}

const BuiltInEffect* find (const TrackPluginDescriptor& d)
{
    if (d.kind != "AU" || d.componentType != (juce::int64) componentType
        || d.componentManufacturer != (juce::int64) manufacturer)
        return nullptr;
    return find ((juce::uint32) d.componentSubType);
}

TrackPluginDescriptor descriptor (const BuiltInEffect& effect)
{
    TrackPluginDescriptor d;
    d.id = ClipEdit::newID();
    d.name = effect.fullName();
    d.kind = "AU";
    d.componentType = (juce::int64) componentType;
    d.componentSubType = (juce::int64) effect.subtype;
    d.componentManufacturer = (juce::int64) manufacturer;
    d.componentFlags = componentFlags;
    return d;
}
} // namespace mydaw::BuiltIn
