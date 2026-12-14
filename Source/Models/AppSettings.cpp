// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AppSettings.h"

namespace mydaw
{
AppSettings* AppSettings::instance = nullptr;

AppSettings::AppSettings()
{
    juce::PropertiesFile::Options options;
    options.applicationName = "MyDAW";
    options.folderName = "MyDAW";
    options.filenameSuffix = ".settings";
    options.osxLibrarySubFolder = "Application Support";
    options.storageFormat = juce::PropertiesFile::storeAsXML;
    applicationProperties.setStorageParameters (options);

    jassert (instance == nullptr);
    instance = this;
}

AppSettings::~AppSettings()
{
    saveNow();
    if (instance == this)
        instance = nullptr;
}

AppSettings& AppSettings::get()
{
    jassert (instance != nullptr);
    return *instance;
}

juce::PropertiesFile& AppSettings::properties()
{
    return *applicationProperties.getUserSettings();
}

void AppSettings::saveNow()
{
    applicationProperties.saveIfNeeded();
}
} // namespace mydaw
