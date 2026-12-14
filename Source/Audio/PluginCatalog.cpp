// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "PluginCatalog.h"
#include "../BuiltIn/BuiltInCatalog.h"
#include "../Models/ClipEditing.h"
#include "../Models/Vst3Preset.h"
#include "../Platform/ProcessUtils.h"

#include <juce_audio_processors/juce_audio_processors.h>   // VST3Interface::jucePluginId

// The VST3 SDK's factory interfaces (MIT; bundled with JUCE), for the child
// process that reads a module's classes.
#include <pluginterfaces/base/ipluginbase.h>

#include <set>
#include <thread>

namespace mydaw
{
namespace
{
const juce::String scanArgument { "--scan-vst3" };
constexpr int childTimeoutMs = 60000;
constexpr int maximumSearchDepth = 4;
/** The cache's layout; an older cache is read anew (format 2 added the instruments). */
constexpr int cacheFormat = 2;
/** componentType of an instrument, as the Mac writes an AU instrument's ('aumu'). */
constexpr juce::int64 instrumentType = 0x61756d75;
constexpr juce::int64 effectType = 0x61756678;   // 'aufx'

juce::String vstName (const char* text, size_t size)
{
    return juce::String::fromUTF8 (text, (int) strnlen (text, size)).trim();
}

bool hasInstrumentCategory (const juce::String& subCategories)
{
    // The list is "Fx|Delay" etc.; Mac's check: an entry "Instrument" or one starting "Instrument|".
    const auto parts = juce::StringArray::fromTokens (subCategories, "|", "");
    return parts.contains ("Instrument") || subCategories.startsWith ("Instrument|");
}

juce::String keyFor (const juce::String& path, const juce::String& uid)
{
    return "VST3:" + path + ":" + uid;
}

void searchFolder (const juce::File& folder, int depth, std::vector<juce::File>& bundles)
{
    if (depth > maximumSearchDepth || ! folder.isDirectory())
        return;
    for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFilesAndDirectories))
    {
        const auto& file = entry.getFile();
        if (file.isHidden())
            continue;
        if (file.hasFileExtension ("vst3"))
        {
            // A bundle (a folder with Contents) or a single-file module; a
            // .vst3 folder without Contents is just a folder.
            if (! entry.isDirectory() || file.getChildFile ("Contents").isDirectory())
                bundles.push_back (file);
            else
                searchFolder (file, depth + 1, bundles);
        }
        else if (entry.isDirectory())
        {
            searchFolder (file, depth + 1, bundles);
        }
    }
}
} // namespace

PluginCatalog::PluginCatalog() : juce::Thread ("MyDAW.PluginScan")
{
    // The built-in effects are there from the start.
    plugins = withBuiltIns ({});
    startThread (juce::Thread::Priority::low);
}

PluginCatalog::~PluginCatalog()
{
    cancelPendingUpdate();
    signalThreadShouldExit();
    stopThread (5000);
}

// Descriptors ------------------------------------------------------------------

juce::String PluginCatalog::menuDisplayName (const TrackPluginDescriptor& d)
{
    return (d.kind == "AU" ? "AU: " : "VST: ") + d.name;
}

bool PluginCatalog::isInstalled (const TrackPluginDescriptor& d)
{
    if (BuiltIn::isBuiltIn (d))
        return true;
    if (d.kind != "VST3" || ! d.bundleURL.has_value() || ! juce::File::isAbsolutePath (*d.bundleURL))
        return false;
    return juce::File (*d.bundleURL).exists();
}

TrackPluginDescriptor PluginCatalog::newInstance (const TrackPluginDescriptor& d)
{
    auto copy = d;
    copy.id = ClipEdit::newID();   // everything else as it is, ON / OFF too
    if (copy.kind == "AU")
    {
        copy.bundleURL.reset();
        copy.pluginUID.reset();
        copy.version.reset();
    }
    return copy;
}

juce::File PluginCatalog::locate (const TrackPluginDescriptor& d) const
{
    auto uid = d.pluginUID;
    if (d.kind != "VST3")
    {
        uid = ownInstrumentUID (d);
        if (! uid.has_value())
            return {};
    }
    else if (isInstalled (d))
    {
        return juce::File (*d.bundleURL);
    }
    if (uid.has_value())
        for (const auto* list : { &plugins, &instrumentList })
            for (const auto& p : *list)
                if (p.pluginUID == uid && p.bundleURL.has_value())
                    return juce::File (*p.bundleURL);
    return {};
}

juce::File PluginCatalog::moduleFile (const juce::File& bundle)
{
    if (! bundle.isDirectory())
        return bundle;
    return bundle.getChildFile ("Contents").getChildFile ("x86_64-win").getChildFile (bundle.getFileName());
}

std::vector<TrackPluginDescriptor> PluginCatalog::withBuiltIns (std::vector<TrackPluginDescriptor> list)
{
    for (const auto& effect : BuiltIn::effects())
        if (! effect.hiddenFromInserts)
            list.push_back (BuiltIn::descriptor (effect));
    sortByName (list);
    return list;
}

void PluginCatalog::sortByName (std::vector<TrackPluginDescriptor>& list)
{
    // By name, as on the Mac (case ignored).
    std::stable_sort (list.begin(), list.end(), [] (const auto& a, const auto& b)
    {
        return a.name.compareNatural (b.name) < 0;
    });
}

PluginCatalog::Scanned PluginCatalog::scanned (const juce::var& item)
{
    return { item["uid"].toString(), item["name"].toString(), item["vendor"].toString(), item["version"].toString(),
             (bool) item["instrument"] };
}

bool PluginCatalog::isInstrument (const TrackPluginDescriptor& d)
{
    return d.componentType == instrumentType;
}

std::optional<juce::String> PluginCatalog::ownInstrumentUID (const TrackPluginDescriptor& d)
{
    // An AU instrument of MyDAW's manufacturer code: the VST3 made of the
    // same codes by JUCE's rule (docs/PORTING_PLAN_jp.md §3).
    constexpr juce::int64 ownManufacturer = 0x4d794441;   // 'MyDA'
    if (d.kind != "AU" || d.componentType != instrumentType || d.componentManufacturer != ownManufacturer)
        return std::nullopt;
    const auto id = juce::VST3Interface::jucePluginId ((uint32_t) d.componentManufacturer, (uint32_t) d.componentSubType,
                                                       juce::VST3Interface::Type::component);
    unsigned char bytes[16];
    std::memcpy (bytes, id.data(), 16);
    return Vst3Preset::uidString (bytes);
}

std::optional<juce::int64> PluginCatalog::ownInstrumentSubType (const juce::String& pluginUID)
{
    // The subtype is 4 of the ID's 16 bytes: try each run of 4 (both byte
    // orders) and keep the one whose ID, made by the rule above, is this one.
    const auto hex = pluginUID.retainCharacters ("0123456789abcdefABCDEF");
    if (hex.length() != 32)
        return std::nullopt;
    juce::uint8 bytes[16];
    for (int i = 0; i < 16; ++i)
        bytes[i] = (juce::uint8) hex.substring (i * 2, i * 2 + 2).getHexValue32();
    for (int start = 0; start + 4 <= 16; ++start)
        for (bool bigEndian : { true, false })
        {
            juce::uint32 code = 0;
            for (int k = 0; k < 4; ++k)
                code |= (juce::uint32) bytes[start + k] << (bigEndian ? 8 * (3 - k) : 8 * k);
            TrackPluginDescriptor candidate;
            candidate.kind = "AU";
            candidate.componentType = instrumentType;
            candidate.componentManufacturer = 0x4d794441;   // 'MyDA'
            candidate.componentSubType = (juce::int64) code;
            if (ownInstrumentUID (candidate) == pluginUID.toUpperCase())
                return candidate.componentSubType;
        }
    return std::nullopt;
}

// The child process ------------------------------------------------------------

bool PluginCatalog::isScanChild (const juce::StringArray& arguments)
{
    return arguments.contains (scanArgument);
}

bool PluginCatalog::runScanChildIfRequested (const juce::StringArray& arguments, std::function<void()> finished)
{
    const int index = arguments.indexOf (scanArgument);
    if (index < 0)
        return false;
    if (index + 2 >= arguments.size())
    {
        juce::MessageManager::callAsync (std::move (finished));
        return true;
    }
    ProcessUtils::suppressErrorDialogs();
    const juce::File bundle (arguments[index + 1]);
    const juce::File output (arguments[index + 2]);

    // Read on a thread of its own while the message loop keeps running:
    // some plug-ins wait for messages while they load.
    std::thread ([bundle, output, finished = std::move (finished)]
    {
        ProcessUtils::initialiseCom();
        juce::Array<juce::var> list;
        for (const auto& s : scanModule (bundle))
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("uid", s.uid);
            o->setProperty ("name", s.name);
            o->setProperty ("vendor", s.vendor);
            o->setProperty ("version", s.version);
            o->setProperty ("instrument", s.instrument);
            list.add (juce::var (o));
        }
        output.replaceWithText (juce::JSON::toString (juce::var (list), true));
        juce::MessageManager::callAsync (finished);
    }).detach();
    return true;
}

std::vector<PluginCatalog::Scanned> PluginCatalog::scanModule (const juce::File& bundle)
{
    using namespace Steinberg;
    std::vector<Scanned> result;
    const auto module = moduleFile (bundle);
    juce::DynamicLibrary library;
    if (! module.existsAsFile() || ! library.open (module.getFullPathName()))
        return result;

    using InitFunction = bool (PLUGIN_API*)();
    using ExitFunction = bool (PLUGIN_API*)();
    using FactoryFunction = IPluginFactory* (PLUGIN_API*)();
    auto init = (InitFunction) library.getFunction ("InitDll");
    auto exit = (ExitFunction) library.getFunction ("ExitDll");
    auto getFactory = (FactoryFunction) library.getFunction ("GetPluginFactory");
    if (getFactory == nullptr || (init != nullptr && ! init()))
        return result;

    if (auto* factory = getFactory())
    {
        PFactoryInfo factoryInfo {};
        factory->getFactoryInfo (&factoryInfo);
        const auto factoryVendor = vstName (factoryInfo.vendor, sizeof (factoryInfo.vendor));

        IPluginFactory2* factory2 = nullptr;
        if (factory->queryInterface (IPluginFactory2_iid, (void**) &factory2) != kResultOk)
            factory2 = nullptr;

        const auto count = factory->countClasses();
        for (int32 i = 0; i < count; ++i)
        {
            Scanned s;
            juce::String category, subCategories;
            unsigned char uid[16];
            PClassInfo2 info2 {};
            if (factory2 != nullptr && factory2->getClassInfo2 (i, &info2) == kResultOk)
            {
                std::memcpy (uid, info2.cid, 16);
                category = vstName (info2.category, sizeof (info2.category));
                subCategories = vstName (info2.subCategories, sizeof (info2.subCategories));
                s.name = vstName (info2.name, sizeof (info2.name));
                s.vendor = vstName (info2.vendor, sizeof (info2.vendor));
                s.version = vstName (info2.version, sizeof (info2.version));
                if (s.vendor.isEmpty())
                    s.vendor = factoryVendor;
            }
            else
            {
                PClassInfo info {};
                if (factory->getClassInfo (i, &info) != kResultOk)
                    continue;
                std::memcpy (uid, info.cid, 16);
                category = vstName (info.category, sizeof (info.category));
                s.name = vstName (info.name, sizeof (info.name));
                s.vendor = factoryVendor;
            }
            if (category != "Audio Module Class")
                continue;
            s.instrument = hasInstrumentCategory (subCategories);
            s.uid = Vst3Preset::uidString (uid);
            result.push_back (s);
        }
        if (factory2 != nullptr)
            factory2->release();
        factory->release();
    }
    if (exit != nullptr)
        exit();
    return result;
}

// The scan ---------------------------------------------------------------------

juce::File PluginCatalog::cacheFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("MyDAW").getChildFile ("vst3-scan-cache.json");
}

std::vector<juce::File> PluginCatalog::findBundles()
{
    std::vector<juce::File> bundles;
    juce::StringArray roots;
    const auto common = juce::SystemStats::getEnvironmentVariable ("CommonProgramFiles", "C:\\Program Files\\Common Files");
    roots.add (juce::File (common).getChildFile ("VST3").getFullPathName());
    const auto local = juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {});
    if (local.isNotEmpty())
        roots.add (juce::File (local).getChildFile ("Programs").getChildFile ("Common").getChildFile ("VST3").getFullPathName());
    roots.removeDuplicates (true);
    for (const auto& root : roots)
        searchFolder (juce::File (root), 0, bundles);
    return bundles;
}

std::optional<std::vector<PluginCatalog::Scanned>> PluginCatalog::scanInChild (const juce::File& bundle)
{
    const auto output = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getNonexistentChildFile ("mydaw-vst3-scan", ".json", false);
    juce::StringArray command;
    command.add (juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName());
    command.add (scanArgument);
    command.add (bundle.getFullPathName());
    command.add (output.getFullPathName());

    juce::ChildProcess child;
    if (! child.start (command, 0))
        return std::vector<Scanned> {};
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) childTimeoutMs;
    while (child.isRunning())
    {
        if (threadShouldExit())
        {
            child.kill();
            output.deleteFile();
            return std::nullopt;
        }
        if (juce::Time::getMillisecondCounter() > deadline)
        {
            // Often a copy-protection or licence window waiting for an
            // answer: remembered as "no plug-ins" until the bundle changes,
            // so the window does not come back at every start.
            child.kill();
            output.deleteFile();
            juce::Logger::writeToLog ("VST3 scan timed out: " + bundle.getFullPathName());
            return std::vector<Scanned> {};
        }
        wait (50);
    }

    std::vector<Scanned> result;
    const auto exitCode = child.getExitCode();
    const auto json = juce::JSON::parse (output.loadFileAsString());
    output.deleteFile();
    if (exitCode != 0)
        juce::Logger::writeToLog ("VST3 scan failed (" + juce::String (exitCode) + "): " + bundle.getFullPathName());
    if (auto* array = json.getArray())
        for (const auto& item : *array)
            result.push_back (scanned (item));
    return result;
}

void PluginCatalog::run()
{
    const auto cachePath = cacheFile();
    auto cache = juce::JSON::parse (cachePath.loadFileAsString());
    auto* cacheObject = (int) cache["format"] == cacheFormat ? cache["bundles"].getDynamicObject() : nullptr;
    auto nextCache = std::make_unique<juce::DynamicObject>();

    std::vector<TrackPluginDescriptor> result, instrumentResult;
    std::set<juce::String> seen;
    for (const auto& bundle : findBundles())
    {
        if (threadShouldExit())
            return;
        const auto path = bundle.getFullPathName();
        const auto modified = (double) moduleFile (bundle).getLastModificationTime().toMilliseconds();

        std::optional<std::vector<Scanned>> scanned;
        if (cacheObject != nullptr)
        {
            const auto entry = cacheObject->getProperty (path);
            if (entry.isObject() && (double) entry["modified"] == modified)
            {
                std::vector<Scanned> list;
                if (auto* array = entry["plugins"].getArray())
                    for (const auto& item : *array)
                        list.push_back (PluginCatalog::scanned (item));
                scanned = std::move (list);
            }
        }
        if (! scanned.has_value())
        {
            juce::Logger::writeToLog ("VST3: " + bundle.getFileName());
            scanned = scanInChild (bundle);
        }
        if (! scanned.has_value())
            return;   // MyDAW is quitting: the cache stays as it was

        juce::Array<juce::var> list;
        for (const auto& s : *scanned)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("uid", s.uid);
            o->setProperty ("name", s.name);
            o->setProperty ("vendor", s.vendor);
            o->setProperty ("version", s.version);
            o->setProperty ("instrument", s.instrument);
            list.add (juce::var (o));

            // A bundle that lists the same class twice: keep the first.
            if (s.uid.isEmpty() || ! seen.insert (keyFor (path, s.uid)).second)
                continue;
            TrackPluginDescriptor d;
            d.id = ClipEdit::newID();
            d.name = s.name.isNotEmpty() ? s.name : bundle.getFileNameWithoutExtension();
            d.kind = "VST3";
            d.bundleURL = path;
            d.pluginUID = s.uid;
            if (s.version.isNotEmpty())
                d.version = s.version;
            d.componentType = s.instrument ? instrumentType : effectType;
            if (const auto subtype = s.instrument ? ownInstrumentSubType (s.uid) : std::nullopt)
            {
                // One of MyDAW's own instruments: listed as the Mac's AU
                // ("Vendor: Name", flags as the Mac records them); the bundle
                // and class ID stay here only to find it on this PC.
                d.kind = "AU";
                d.name = s.vendor.isNotEmpty() ? s.vendor + ": " + d.name : d.name;
                d.componentSubType = *subtype;
                d.componentManufacturer = 0x4d794441;   // 'MyDA'
                d.componentFlags = 20;
            }
            (s.instrument ? instrumentResult : result).push_back (d);
        }
        auto* entry = new juce::DynamicObject();
        entry->setProperty ("modified", modified);
        entry->setProperty ("plugins", list);
        nextCache->setProperty (path, juce::var (entry));
    }

    cachePath.getParentDirectory().createDirectory();
    auto* written = new juce::DynamicObject();
    written->setProperty ("format", cacheFormat);
    written->setProperty ("bundles", juce::var (nextCache.release()));
    cachePath.replaceWithText (juce::JSON::toString (juce::var (written)));

    juce::Logger::writeToLog ("Plug-in scan complete: " + juce::String ((int) result.size()) + " effects, "
                              + juce::String ((int) instrumentResult.size()) + " instruments");
    result = withBuiltIns (std::move (result));
    sortByName (instrumentResult);
    {
        const juce::ScopedLock sl (lock);
        found = std::move (result);
        foundInstruments = std::move (instrumentResult);
    }
    triggerAsyncUpdate();
}

void PluginCatalog::handleAsyncUpdate()
{
    {
        const juce::ScopedLock sl (lock);
        plugins = found;
        instrumentList = foundInstruments;
    }
    scanning = false;
    ++listGeneration;
    if (onListChanged)
        onListChanged();
    sendChangeMessage();
}
} // namespace mydaw
