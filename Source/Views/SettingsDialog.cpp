// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "SettingsDialog.h"
#include "Theme.h"
#include "../Audio/ARAClipHost.h"
#include "../Chat/ChatCenter.h"
#include "../Control/ControlCenter.h"
#include "../Models/AutosaveController.h"
#include "../Models/Localization.h"
#include "../Models/Resources.h"

namespace mydaw
{
namespace
{
// Two columns: environment, audio and compensation on the left; autosave,
// other and external control on the right (one column was taller than many screens).
constexpr int margin = 24;
constexpr int columnWidth = 452;
constexpr int columnGap = 40;
constexpr int dialogWidth = margin + columnWidth + columnGap + columnWidth + margin;
constexpr int labelWidth = 190;
constexpr int rowHeight = 26;
constexpr int asioDeviceTypeIndexNone = 0;
const juce::String asioTypeName = "ASIO";

juce::String formatMs (double value)
{
    return juce::String (value, 1);
}

void setUpNumberEditor (juce::TextEditor& editor, const juce::String& text, const juce::String& allowed)
{
    editor.setText (text, false);
    editor.setInputRestrictions (10, allowed);
    editor.setJustification (juce::Justification::centredRight);
}
} // namespace

SettingsDialog::SettingsDialog (AudioDeviceService& audioService, ProjectState& state, std::function<void (bool)> onApplied)
    : audio (audioService), projectState (state), applied (std::move (onApplied))
{
    // Environment
    languageBox.addItem (Localization::displayName (AppLanguage::english), 1);
    languageBox.addItem (Localization::displayName (AppLanguage::japanese), 2);
    languageBox.setSelectedId (Localization::current() == AppLanguage::japanese ? 2 : 1, juce::dontSendNotification);
    addAndMakeVisible (languageBox);

    // Audio
    recordingsPath.setText (projectState.isProjectOpen() ? projectState.recordingsFolder().getFullPathName() : juce::String ("-"),
                            juce::dontSendNotification);
    recordingsPath.setFont (Theme::font (12.0f));
    recordingsPath.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.6f));
    recordingsPath.setMinimumHorizontalScale (1.0f);
    addAndMakeVisible (recordingsPath);

    auto& types = audio.manager().getAvailableDeviceTypes();
    for (int i = 0; i < types.size(); ++i)
    {
        driverBox.addItem (types[i]->getTypeName(), i + 1);
        if (types[i]->getTypeName() == asioTypeName)
            asioAvailable = true;
        if (types[i]->getTypeName() == audio.manager().getCurrentAudioDeviceType())
            driverBox.setSelectedId (i + 1, juce::dontSendNotification);
    }
    driverBox.onChange = [this] { refreshDevices (false); };
    addAndMakeVisible (driverBox);

    inputBox.onChange = [this] { refreshRatesAndBuffers(); };
    outputBox.onChange = [this] { refreshRatesAndBuffers(); };
    addAndMakeVisible (inputBox);
    addAndMakeVisible (outputBox);
    addAndMakeVisible (sampleRateBox);
    addAndMakeVisible (bufferBox);

    asioPanelButton.setButtonText (tr ("ASIO Control Panel…"));
    asioPanelButton.onClick = [this]
    {
        if (auto* device = audio.manager().getCurrentAudioDevice())
            if (device->hasControlPanel() && device->showControlPanel())
                audio.manager().restartLastAudioDevice();
        refreshRatesAndBuffers();
    };
    addChildComponent (asioPanelButton);

    if (asioAvailable)
        asioLogo = Resources::getImage ("ASIO-compatible-logo-Steinberg-TM-BW.png");

    refreshDevices (true);

    // Compensation
    const auto& doc = projectState.document();
    setUpNumberEditor (latencyEditor, formatMs (doc.manualRecordingCompensationMs), "0123456789.-");
    setUpNumberEditor (clickTimingEditor, formatMs (doc.metronomeTimingOffsetMs), "0123456789.-");
    addAndMakeVisible (latencyEditor);
    addAndMakeVisible (clickTimingEditor);

    // Other
    clickVolume.setSliderStyle (juce::Slider::LinearHorizontal);
    clickVolume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    clickVolume.setRange (0.0, 1.0);
    clickVolume.setValue (doc.metronomeVolume, juce::dontSendNotification);
    clickVolume.onValueChange = [this]
    {
        clickVolumeValue.setText (juce::String (juce::roundToInt (clickVolume.getValue() * 100.0)) + "%", juce::dontSendNotification);
    };
    clickVolume.onValueChange();
    clickVolumeValue.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (clickVolume);
    addAndMakeVisible (clickVolumeValue);

    setUpNumberEditor (rollbackEditor, juce::String (projectState.recordRollbackBars()), "0123456789");
    addAndMakeVisible (rollbackEditor);

    // Autosave
    setUpNumberEditor (autosaveIntervalEditor, juce::String (AutosaveSettings::intervalMinutes()), "0123456789");
    setUpNumberEditor (autosaveFilesEditor, juce::String (AutosaveSettings::fileCount()), "0123456789");
    addAndMakeVisible (autosaveIntervalEditor);
    addAndMakeVisible (autosaveFilesEditor);

    // External control (AI)
    auto toggle = [this] (juce::ToggleButton& button, const juce::String& text, bool on)
    {
        button.setButtonText (text);
        button.setToggleState (on, juce::dontSendNotification);
        button.setColour (juce::ToggleButton::textColourId, juce::Colours::white.withAlpha (0.9f));
        addAndMakeVisible (button);
    };
    auto* control = control::ControlCenter::instance();
    toggle (araToggle, tr ("Use ARA plug-ins for pitch correction, voice synthesis and more"), ARAClipHost::isOn());
    toggle (externalControlToggle, tr ("Accept commands from AI and other programs"), control != nullptr && control->isEnabled());
    toggle (chatAllowMyDAWToggle, tr ("Chat: operate MyDAW without asking"), ChatCenter::autoAllowsMyDAW());
    toggle (chatAllowAllToggle, tr ("Chat: run commands and edit files without asking"), ChatCenter::autoAllowsAll());
    copyCommandButton.setButtonText (tr ("Copy Command for Claude Code"));
    copyCommandButton.onClick = [this]
    {
        juce::SystemClipboard::copyTextToClipboard (control::ControlCenter::claudeCodeRegistrationCommand());
        copiedLabel.setText (tr ("Copied. Paste it in PowerShell."), juce::dontSendNotification);
    };
    addAndMakeVisible (copyCommandButton);
    copiedLabel.setFont (Theme::font (11.5f));
    copiedLabel.setColour (juce::Label::textColourId, juce::Colours::white.withAlpha (0.6f));
    addAndMakeVisible (copiedLabel);
    serverErrorLabel.setFont (Theme::font (11.5f));
    serverErrorLabel.setColour (juce::Label::textColourId, juce::Colour (0xffff453a));
    serverErrorLabel.setText (control != nullptr ? control->serverError() : juce::String(), juce::dontSendNotification);
    addChildComponent (serverErrorLabel);
    serverErrorLabel.setVisible (serverErrorLabel.getText().isNotEmpty());

    cancelButton.setButtonText (tr ("Cancel"));
    cancelButton.onClick = [this] { close(); };
    cancelButton.addShortcut (juce::KeyPress (juce::KeyPress::escapeKey));
    addAndMakeVisible (cancelButton);

    applyButton.setButtonText (tr ("Apply"));
    applyButton.onClick = [this] { apply(); };
    applyButton.addShortcut (juce::KeyPress (juce::KeyPress::returnKey));
    addAndMakeVisible (applyButton);

    setSize (dialogWidth, 10);   // the height is set by resized()
    resized();
}

juce::AudioIODeviceType* SettingsDialog::selectedType() const
{
    auto& types = audio.manager().getAvailableDeviceTypes();
    const auto index = driverBox.getSelectedId() - 1;
    return juce::isPositiveAndBelow (index, types.size()) ? types[index] : nullptr;
}

bool SettingsDialog::isCurrentDeviceSelected() const
{
    auto* device = audio.manager().getCurrentAudioDevice();
    auto* type = selectedType();
    return device != nullptr && type != nullptr
        && type->getTypeName() == audio.manager().getCurrentAudioDeviceType()
        && outputBox.getText() == device->getName();
}

void SettingsDialog::refreshDevices (bool selectCurrent)
{
    inputBox.clear (juce::dontSendNotification);
    outputBox.clear (juce::dontSendNotification);
    auto* type = selectedType();
    if (type == nullptr)
        return;

    type->scanForDevices();
    inputNames = type->getDeviceNames (true);
    outputNames = type->getDeviceNames (false);
    separateInputs = type->hasSeparateInputsAndOutputs();

    const auto setup = audio.manager().getAudioDeviceSetup();
    const auto isCurrentType = type->getTypeName() == audio.manager().getCurrentAudioDeviceType();

    for (int i = 0; i < outputNames.size(); ++i)
        outputBox.addItem (outputNames[i], i + 1);
    auto outputIndex = (selectCurrent || isCurrentType) ? outputNames.indexOf (setup.outputDeviceName) : -1;
    if (outputIndex < 0)
        outputIndex = juce::jmax (0, type->getDefaultDeviceIndex (false));
    outputBox.setSelectedId (outputIndex + 1, juce::dontSendNotification);

    if (separateInputs)
    {
        inputBox.addItem (tr ("(none)"), 1);
        for (int i = 0; i < inputNames.size(); ++i)
            inputBox.addItem (inputNames[i], i + 2);
        auto inputIndex = (selectCurrent || isCurrentType) ? inputNames.indexOf (setup.inputDeviceName) : -1;
        if (inputIndex < 0 && ! (selectCurrent || isCurrentType))
            inputIndex = type->getDefaultDeviceIndex (true);
        inputBox.setSelectedId (inputIndex >= 0 ? inputIndex + 2 : 1, juce::dontSendNotification);
        inputBox.setEnabled (true);
    }
    else
    {
        // ASIO: one device for both directions.
        inputBox.addItem (tr ("(same as output)"), 1);
        inputBox.setSelectedId (1, juce::dontSendNotification);
        inputBox.setEnabled (false);
    }

    refreshRatesAndBuffers();
}

void SettingsDialog::refreshRatesAndBuffers()
{
    const auto currentDevice = isCurrentDeviceSelected();
    auto* device = audio.manager().getCurrentAudioDevice();

    // Sample rates: the Mac version's list, limited to what the device runs at
    // when it is the open one.
    const auto previousRate = sampleRateBox.getSelectedId() > 0 ? AudioDeviceService::sampleRates[sampleRateBox.getSelectedId() - 1]
                                                                : audio.currentSampleRate();
    sampleRateBox.clear (juce::dontSendNotification);
    for (int i = 0; i < AudioDeviceService::sampleRates.size(); ++i)
    {
        const auto rate = AudioDeviceService::sampleRates[i];
        if (currentDevice && ! audio.supportsSampleRate (rate))
            continue;
        // "44 kHz", as on the Mac.
        sampleRateBox.addItem (trFormat ("%lld kHz", { juce::String ((int) (rate / 1000.0)) }), i + 1);
        if (std::abs (rate - previousRate) <= 0.5)
            sampleRateBox.setSelectedId (i + 1, juce::dontSendNotification);
    }
    if (sampleRateBox.getSelectedId() == 0 && sampleRateBox.getNumItems() > 0)
        sampleRateBox.setSelectedItemIndex (0, juce::dontSendNotification);

    // Buffer sizes: the Mac version's list, limited to what the device offers.
    juce::Array<int> sizes;
    if (currentDevice && device != nullptr)
    {
        const auto available = device->getAvailableBufferSizes();
        for (auto size : AudioDeviceService::bufferSizes)
            if (available.contains (size))
                sizes.add (size);
        if (sizes.isEmpty())
            sizes = available;   // an ASIO driver with sizes of its own
    }
    else
    {
        sizes = AudioDeviceService::bufferSizes;
    }
    const auto previousSize = bufferBox.getSelectedId() > 0 ? bufferBox.getSelectedId()
                                                            : (device != nullptr ? device->getCurrentBufferSizeSamples() : 512);
    const auto rateForMs = juce::jmax (1.0, audio.currentSampleRate());
    bufferBox.clear (juce::dontSendNotification);
    for (auto size : sizes)
        bufferBox.addItem (trFormat ("%lld frames (%@ ms)", { juce::String (size), juce::String ((double) size / rateForMs * 1000.0, 1) }), size);
    if (sizes.contains (previousSize))
        bufferBox.setSelectedId (previousSize, juce::dontSendNotification);
    else if (! sizes.isEmpty())
        bufferBox.setSelectedId (sizes.getFirst(), juce::dontSendNotification);

    auto* type = selectedType();
    asioPanelButton.setVisible (type != nullptr && type->getTypeName() == asioTypeName && currentDevice
                                && device != nullptr && device->hasControlPanel());
    resized();
    repaint();
}

void SettingsDialog::resized()
{
    captions.clear();
    int y = margin;
    // The column being laid out: its left edge and width.
    int left = margin;
    const int fullWidth = columnWidth;
    auto caption = [&] (const juce::String& text, juce::Rectangle<int> bounds, bool header = false, bool note = false)
    {
        captions.push_back ({ text, bounds, header, note });
    };
    auto header = [&] (const juce::String& text)
    {
        caption (text, { left, y, fullWidth, 20 }, true);
        y += 24;
    };
    auto field = [&] (const juce::String& label, juce::Component& component, int width = -1)
    {
        caption (label, { left, y, labelWidth, rowHeight });
        const auto w = width > 0 ? width : fullWidth - labelWidth;
        component.setBounds (left + labelWidth, y, w, rowHeight);
        y += rowHeight + 6;
    };
    auto note = [&] (const juce::String& text, int lines = 2)
    {
        caption (text, { left, y - 2, fullWidth, 16 * lines }, false, true);
        y += 16 * lines + 4;
    };
    auto divider = [&] { y += 8; caption ({}, { left, y, fullWidth, 1 }); y += 10; };

    caption (tr ("Settings"), { margin, y, getWidth() - margin * 2, 22 }, true);
    y += 34;
    const int columnTop = y;

    // Left column ------------------------------------------------------------------------
    header (tr ("Environment"));
    field (tr ("Language"), languageBox, 200);
    divider();

    header (tr ("Audio"));
    caption (tr ("Recordings folder"), { left, y, labelWidth, rowHeight });
    recordingsPath.setBounds (left + labelWidth, y, fullWidth - labelWidth, rowHeight);
    y += rowHeight + 6;
    field (tr ("Audio driver"), driverBox);
    field (tr ("Input device"), inputBox);
    field (tr ("Output device"), outputBox);
    field (tr ("Sample rate"), sampleRateBox, 140);
    field (tr ("Buffer size"), bufferBox, 220);
    if (asioPanelButton.isVisible())
    {
        asioPanelButton.setBounds (left + labelWidth, y, 220, rowHeight);
        y += rowHeight + 6;
    }
    note (separateInputs ? tr ("Changes to the audio device, sample rate and buffer size take effect at once.")
                         : tr ("Input and output use the same device and buffer size with ASIO."));
    if (asioLogo.isValid())
    {
        logoBounds = { left, y, 140, 70 };
        caption ("ASIO is a registered trademark of Steinberg Media Technologies GmbH.",
                 { left + 152, y + 18, fullWidth - 152, 36 }, false, true);
        y += 78;
    }
    else
    {
        logoBounds = {};
    }
    divider();

    header (tr ("Compensation"));
    caption (tr ("ms"), { left + labelWidth + 80, y, 40, rowHeight });
    field (tr ("Recording latency (optional)"), latencyEditor, 72);
    note (tr ("Corrects the position of recorded clips. Positive values move them earlier."));
    caption (tr ("ms"), { left + labelWidth + 80, y, 40, rowHeight });
    field (tr ("Click timing"), clickTimingEditor, 72);
    note (tr ("Corrects when the click sounds. Positive values make it sound later."));
    const int leftBottom = y;

    // Right column -----------------------------------------------------------------------
    y = columnTop;
    left = margin + columnWidth + columnGap;
    header (tr ("Autosave"));
    {
        // Both on one line, as on the Mac.
        const int half = fullWidth / 2;
        const int captionWidth = 84;
        caption (tr ("Interval"), { left, y, captionWidth, rowHeight });
        autosaveIntervalEditor.setBounds (left + captionWidth, y, 40, rowHeight);
        caption (tr ("min (1–60)"), { left + captionWidth + 46, y, half - captionWidth - 46, rowHeight });
        caption (tr ("Files kept"), { left + half + 8, y, captionWidth, rowHeight });
        autosaveFilesEditor.setBounds (left + half + 8 + captionWidth, y, 40, rowHeight);
        caption (tr ("(5–99)"), { left + half + captionWidth + 54, y, half - captionWidth - 54, rowHeight });
        y += rowHeight + 6;
    }
    note (tr ("Saves the project file to the autosave folder in the project folder. During playback and recording, it waits until they stop."));
    divider();

    header (tr ("Other"));
    clickVolumeValue.setBounds (left + labelWidth + 160, y, 50, rowHeight);
    field (tr ("Click volume"), clickVolume, 150);
    caption (tr ("bars"), { left + labelWidth + 56, y, 60, rowHeight });
    field (tr ("Rollback when recording"), rollbackEditor, 48);
    note (tr ("In normal recording, the playhead rolls back by this many bars. Recording starts at the current playhead position."));
    auto checkbox = [&] (juce::ToggleButton& button)
    {
        button.setBounds (left, y, fullWidth, rowHeight);
        y += rowHeight + 2;
    };
    checkbox (araToggle);
    note (tr ("When off, MyDAW does not open ARA plug-ins. Clips already edited still play their edited sound."));
    divider();

    header (tr ("External Control (AI)"));
    checkbox (externalControlToggle);
    note (tr ("Lets AI assistants such as Claude operate MyDAW. Commands come only from programs on this PC. The AI lamp in the transport bar lights while commands arrive."), 3);
    checkbox (chatAllowMyDAWToggle);
    note (tr ("The built-in chat runs MyDAW commands without the Allow prompt. Other operations, such as editing files or running commands, still ask."), 2);
    checkbox (chatAllowAllToggle);
    note (tr ("The built-in chat also runs commands (Bash, PowerShell) and reads, writes and edits files without asking. Claude can then delete or overwrite files on this PC on its own: turn this on only if you accept that."), 3);
    divider();
    note (tr ("Only needed to use MyDAW from Claude Code outside MyDAW (a terminal, VS Code and so on); the built-in chat does not need it. Copies the command that registers MyDAW with Claude Code: paste it in PowerShell and run it once."), 3);
    copyCommandButton.setBounds (left, y, 240, rowHeight);
    copiedLabel.setBounds (left + 248, y, fullWidth - 248, rowHeight);
    y += rowHeight + 6;
    if (serverErrorLabel.isVisible())
    {
        serverErrorLabel.setBounds (left, y, fullWidth, 32);
        y += 36;
    }

    // A line between the columns.
    y = juce::jmax (y, leftBottom);
    caption ({}, { margin + columnWidth + columnGap / 2, columnTop, 1, y - columnTop });

    y += 16;
    applyButton.setBounds (getWidth() - margin - 96, y, 96, 28);
    cancelButton.setBounds (getWidth() - margin - 96 - 8 - 96, y, 96, 28);
    y += 28 + margin;

    if (getHeight() != y)
        setSize (getWidth(), y);
}

void SettingsDialog::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff2a2a2d));
    for (const auto& c : captions)
    {
        if (c.text.isEmpty())
        {
            g.setColour (juce::Colours::white.withAlpha (0.15f));
            g.fillRect (c.bounds);
            continue;
        }
        if (c.header)
        {
            g.setColour (juce::Colours::white);
            g.setFont (Theme::font (c.bounds.getHeight() > 20 ? 17.0f : 13.0f, true));
            g.drawText (c.text, c.bounds, juce::Justification::centredLeft, true);
        }
        else if (c.note)
        {
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.setFont (Theme::font (11.5f));
            g.drawFittedText (c.text, c.bounds, juce::Justification::topLeft, juce::jmax (1, c.bounds.getHeight() / 14), 1.0f);
        }
        else
        {
            g.setColour (juce::Colours::white.withAlpha (0.9f));
            g.setFont (Theme::font (13.0f));
            g.drawText (c.text, c.bounds, juce::Justification::centredLeft, true);
        }
    }
    if (asioLogo.isValid() && ! logoBounds.isEmpty())
    {
        // The logo is black on white: give it its white ground.
        g.setColour (juce::Colours::white);
        g.fillRoundedRectangle (logoBounds.toFloat(), 4.0f);
        g.drawImage (asioLogo, logoBounds.reduced (4).toFloat(), juce::RectanglePlacement::centred);
    }
}

void SettingsDialog::apply()
{
    bool needsRestart = false;

    const auto language = languageBox.getSelectedId() == 2 ? AppLanguage::japanese : AppLanguage::english;
    if (language != Localization::current())
    {
        Localization::select (language);
        needsRestart = true;
    }

    auto& doc = projectState.document();
    if (latencyEditor.getText().trim().containsAnyOf ("0123456789"))
        doc.manualRecordingCompensationMs = latencyEditor.getText().getDoubleValue();
    if (clickTimingEditor.getText().trim().containsAnyOf ("0123456789"))
        doc.metronomeTimingOffsetMs = clickTimingEditor.getText().getDoubleValue();
    doc.metronomeVolume = clickVolume.getValue();
    if (rollbackEditor.getText().trim().isNotEmpty())
        projectState.setRecordRollbackBars (rollbackEditor.getText().getIntValue());
    // Out-of-range numbers go to the nearest limit; an empty field is ignored.
    if (autosaveIntervalEditor.getText().trim().isNotEmpty())
        AutosaveSettings::setIntervalMinutes (autosaveIntervalEditor.getText().getIntValue());
    if (autosaveFilesEditor.getText().trim().isNotEmpty())
        AutosaveSettings::setFileCount (autosaveFilesEditor.getText().getIntValue());
    projectState.syncEngine();
    projectState.setUsesARA (araToggle.getToggleState());

    if (auto* control = control::ControlCenter::instance())
        control->setEnabled (externalControlToggle.getToggleState());
    if (auto* chat = ChatCenter::instance())
    {
        chat->setAutoAllowMyDAW (chatAllowMyDAWToggle.getToggleState());
        chat->setAutoAllowAll (chatAllowAllToggle.getToggleState());
    }

    // Audio device: applied at once.
    if (auto* type = selectedType())
    {
        auto& manager = audio.manager();
        const auto outputName = outputBox.getText();
        const auto inputName = separateInputs ? (inputBox.getSelectedId() > 1 ? inputBox.getText() : juce::String())
                                              : outputName;
        const auto rate = sampleRateBox.getSelectedId() > 0 ? AudioDeviceService::sampleRates[sampleRateBox.getSelectedId() - 1] : 0.0;
        const auto buffer = bufferBox.getSelectedId();
        const auto current = manager.getAudioDeviceSetup();
        const auto typeChanged = type->getTypeName() != manager.getCurrentAudioDeviceType();

        if (typeChanged || outputName != current.outputDeviceName || inputName != current.inputDeviceName
            || (rate > 0.0 && std::abs (rate - audio.currentSampleRate()) > 0.5)
            || (buffer > 0 && buffer != current.bufferSize))
        {
            if (typeChanged)
                manager.setCurrentAudioDeviceType (type->getTypeName(), true);
            auto setup = manager.getAudioDeviceSetup();
            setup.outputDeviceName = outputName;
            setup.inputDeviceName = inputName;
            if (rate > 0.0)
                setup.sampleRate = rate;
            if (buffer > 0)
                setup.bufferSize = buffer;
            setup.useDefaultInputChannels = true;
            setup.useDefaultOutputChannels = true;
            const auto error = manager.setAudioDeviceSetup (setup, true);
            if (error.isNotEmpty())
                ProjectState::presentError (trFormat ("The audio settings could not be applied: %@", { error }));
            audio.saveState();
        }
    }

    auto callback = applied;
    close();
    if (callback)
        callback (needsRestart);
}

void SettingsDialog::close()
{
    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0);
}

void SettingsDialog::show (juce::Component* parent, AudioDeviceService& audio, ProjectState& state,
                           std::function<void (bool)> onApplied)
{
    juce::DialogWindow::LaunchOptions options;
    auto* dialog = new SettingsDialog (audio, state, std::move (onApplied));
    // Taller than the screen (a small screen): scroll.
    const auto screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    const int available = screen != nullptr ? screen->userArea.getHeight() - 80 : 800;
    if (dialog->getHeight() > available)
    {
        auto* viewport = new juce::Viewport();
        viewport->setViewedComponent (dialog, true);
        viewport->setScrollBarsShown (true, false);
        viewport->setSize (dialog->getWidth() + viewport->getScrollBarThickness(), available);
        options.content.setOwned (viewport);
    }
    else
    {
        options.content.setOwned (dialog);
    }
    options.dialogTitle = tr ("Settings");
    options.dialogBackgroundColour = juce::Colour (0xff2a2a2d);
    options.componentToCentreAround = parent;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.escapeKeyTriggersCloseButton = true;
    options.launchAsync();
}
} // namespace mydaw
