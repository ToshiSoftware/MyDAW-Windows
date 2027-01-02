// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MasterExportDialog.h"
#include "ExportGuard.h"
#include "Theme.h"
#include "../Models/ExportEncoder.h"
#include "../Models/Localization.h"

namespace mydaw
{
namespace
{
constexpr int dialogWidth = 460;
constexpr int margin = 24;
constexpr int labelWidth = 120;
constexpr int rowHeight = 26;
const juce::Colour background (0xff2a2a2d);

const std::vector<double> wavRates { 44100.0, 48000.0, 96000.0 };
const std::vector<double> mp3Rates { 44100.0, 48000.0 };
const std::vector<int> bitrates { 128, 192, 256, 320 };

void setUpNumberEditor (juce::TextEditor& editor, double value)
{
    editor.setText (juce::String (value, 3), false);
    editor.setInputRestrictions (16, "0123456789.");
    editor.setJustification (juce::Justification::centredRight);
}
} // namespace

/** Its close box and Escape are the Cancel button. */
class MasterExportDialog::Window final : public juce::DialogWindow
{
public:
    Window (MasterExportDialog* content, juce::Component* parent)
        : DialogWindow (tr ("Export Master Mix"), background, true, true,
                        parent != nullptr ? juce::Component::getApproximateScaleFactorForComponent (parent) : 1.0f),
          dialog (*content)
    {
        getProperties().set (ExportGuard::exportDialog, true);
        setContentOwned (content, true);
        centreAroundComponent (parent, getWidth(), getHeight());
        setResizable (false, false);
        setUsingNativeTitleBar (true);
    }
    void closeButtonPressed() override { dialog.cancelOrClose(); }

private:
    MasterExportDialog& dialog;
};

MasterExportDialog::MasterExportDialog (ProjectState& state)
    : projectState (state), mp3Available (ExportEncoder::isMP3Available())
{
    auto& ex = projectState.masterExport();

    nameEditor.setText (ex.baseName, false);
    nameEditor.onTextChange = [this]
    {
        projectState.masterExport().baseName = nameEditor.getText();
        projectState.masterExport().completed = false;
        refresh();
    };
    addAndMakeVisible (nameEditor);

    addAndMakeVisible (folderLabel);
    changeFolderButton.setButtonText (tr ("Change…"));
    changeFolderButton.onClick = [this]
    {
        juce::Component::SafePointer<MasterExportDialog> self (this);
        projectState.chooseMasterExportFolder ([self] { if (self != nullptr) self->refresh(); });
    };
    addAndMakeVisible (changeFolderButton);

    renderingBox.addItem (tr ("Offline"), 1);
    renderingBox.addItem (tr ("Real time"), 2);
    renderingBox.setTooltip (tr ("Offline is faster and silent. Choose Real time if a plug-in sounds wrong or is missing in the file."));
    formatBox.addItem ("WAV", 1);
    formatBox.addItem ("MP3", 2);
    bitDepthBox.addItem ("16 bit", 16);
    bitDepthBox.addItem ("24 bit", 24);
    modeBox.addItem (tr ("Constant"), 1);
    modeBox.addItem (tr ("VBR"), 2);
    for (auto b : bitrates)
        bitrateBox.addItem (juce::String (b) + " kbps", b);
    qualityBox.addItem (tr ("High (V0)"), 1);
    qualityBox.addItem (tr ("Standard (V2)"), 3);
    qualityBox.addItem (tr ("Low (V4)"), 5);
    for (auto* box : { &renderingBox, &formatBox, &rateBox, &bitDepthBox, &modeBox, &bitrateBox, &qualityBox })
    {
        box->onChange = [this] { settingsChanged(); };
        addAndMakeVisible (*box);
    }

    const auto range = projectState.masterExportDefaultRange();
    setUpNumberEditor (startEditor, range.first);
    setUpNumberEditor (endEditor, range.second);
    addAndMakeVisible (startEditor);
    addAndMakeVisible (endEditor);

    addChildComponent (progressBar);

    cancelButton.onClick = [this] { cancelOrClose(); };
    cancelButton.addShortcut (juce::KeyPress (juce::KeyPress::escapeKey));
    addAndMakeVisible (cancelButton);
    exportButton.setButtonText (tr ("Export"));
    exportButton.onClick = [this] { startExport(); };
    addAndMakeVisible (exportButton);

    projectState.onMasterExportChanged = [this] { refresh(); };

    setSize (dialogWidth, 10);
    fillChoices();
    refresh();
}

MasterExportDialog::~MasterExportDialog()
{
    projectState.onMasterExportChanged = nullptr;
    // Gone while running (MyDAW quits): the export stops too.
    if (projectState.masterExport().exporting)
        projectState.cancelMasterExport();
}

void MasterExportDialog::fillChoices()
{
    const auto& s = projectState.masterExport().settings;
    const bool mp3 = s.format == "mp3";
    renderingBox.setSelectedId (s.rendersInRealTime ? 2 : 1, juce::dontSendNotification);
    formatBox.setSelectedId (mp3 ? 2 : 1, juce::dontSendNotification);
    rateBox.clear (juce::dontSendNotification);
    const auto& rates = mp3 ? mp3Rates : wavRates;
    for (size_t i = 0; i < rates.size(); ++i)
    {
        rateBox.addItem (Theme::sampleRateLabel (rates[i]), (int) i + 1);
        if (std::abs (rates[i] - s.sampleRate) < 0.5)
            rateBox.setSelectedId ((int) i + 1, juce::dontSendNotification);
    }
    bitDepthBox.setSelectedId ((int) s.wavBitDepth, juce::dontSendNotification);
    modeBox.setSelectedId (s.mp3Mode == "variable" ? 2 : 1, juce::dontSendNotification);
    bitrateBox.setSelectedId ((int) s.mp3Bitrate, juce::dontSendNotification);
    qualityBox.setSelectedId ((int) s.mp3VBRQuality + 1, juce::dontSendNotification);
}

void MasterExportDialog::settingsChanged()
{
    // Any change (MP3 with 96 kHz, say) is pulled back to a valid choice, and
    // a finished export can be done again.
    auto& ex = projectState.masterExport();
    auto& s = ex.settings;
    s.rendersInRealTime = renderingBox.getSelectedId() == 2;
    s.format = formatBox.getSelectedId() == 2 ? "mp3" : "wav";
    // The rate list shown may still be the other format's: take the rate itself.
    const auto rateIndex = rateBox.getSelectedId() - 1;
    const auto& shown = rateBox.getNumItems() == (int) mp3Rates.size() ? mp3Rates : wavRates;
    if (rateIndex >= 0 && rateIndex < (int) shown.size())
        s.sampleRate = shown[(size_t) rateIndex];
    if (bitDepthBox.getSelectedId() > 0)
        s.wavBitDepth = bitDepthBox.getSelectedId();
    s.mp3Mode = modeBox.getSelectedId() == 2 ? "variable" : "constant";
    if (bitrateBox.getSelectedId() > 0)
        s.mp3Bitrate = bitrateBox.getSelectedId();
    if (qualityBox.getSelectedId() > 0)
        s.mp3VBRQuality = qualityBox.getSelectedId() - 1;
    s.normalize();
    ex.completed = false;
    ex.error.clear();
    fillChoices();
    refresh();
}

void MasterExportDialog::refresh()
{
    const auto& ex = projectState.masterExport();
    const bool busy = ex.exporting;
    if (closing && ! busy)
    {
        close();
        return;
    }
    const auto folder = projectState.masterExportFolder().getFullPathName();
    folderLabel.path = folder;
    folderLabel.setTooltip (folder);
    folderLabel.repaint();

    for (auto* c : std::initializer_list<juce::Component*> { &nameEditor, &changeFolderButton, &renderingBox, &formatBox, &rateBox, &bitDepthBox,
                                                            &modeBox, &bitrateBox, &qualityBox, &startEditor, &endEditor })
        c->setEnabled (! busy);

    progressValue = ex.progress;
    progressBar.setTextToDisplay (closing                 ? tr ("Cancelling…")
                                  : ex.converting                   ? tr ("Converting…")
                                  : ex.loadingInstruments ? tr ("Waiting for the instruments' sounds to load…")
                                                          : tr ("Exporting master mix…"));
    progressBar.setVisible (busy);

    cancelButton.setEnabled (! closing);
    cancelButton.setButtonText (ex.completed ? tr ("Close") : tr ("Cancel"));
    exportButton.setEnabled (! busy && ! ex.completed && ! (ex.settings.format == "mp3" && ! mp3Available));
    // Return: Export, or Close once done.
    exportButton.clearShortcuts();
    cancelButton.clearShortcuts();
    cancelButton.addShortcut (juce::KeyPress (juce::KeyPress::escapeKey));
    if (ex.completed)
        cancelButton.addShortcut (juce::KeyPress (juce::KeyPress::returnKey));
    else
        exportButton.addShortcut (juce::KeyPress (juce::KeyPress::returnKey));
    resized();
    repaint();
}

void MasterExportDialog::startExport()
{
    const auto startText = startEditor.getText().trim();
    const auto endText = endEditor.getText().trim();
    if (! startText.containsAnyOf ("0123456789") || ! endText.containsAnyOf ("0123456789"))
        return;
    const double start = startText.getDoubleValue();
    const double end = endText.getDoubleValue();
    if (! (start >= 0.0 && end > start && end <= ProjectFileLimits::maximumSeconds))
        return;
    projectState.masterExport().baseName = nameEditor.getText();
    projectState.exportMasterMix (start, end);
    refresh();
}

void MasterExportDialog::resized()
{
    captions.clear();
    const auto& ex = projectState.masterExport();
    const bool mp3 = ex.settings.format == "mp3";
    int y = margin;
    const int fullWidth = getWidth() - margin * 2;
    const int fieldX = margin + labelWidth + 10;
    const int fieldWidth = getWidth() - margin - fieldX;
    auto label = [&] (const juce::String& text) { captions.push_back ({ text, { margin, y, labelWidth, rowHeight }, 0 }); };
    auto row = [&] (const juce::String& text, juce::Component& c, int width)
    {
        label (text);
        c.setBounds (fieldX, y, width, rowHeight);
        c.setVisible (true);
        y += rowHeight + 10;
    };
    auto divider = [&] { captions.push_back ({ {}, { margin, y, fullWidth, 1 }, 3 }); y += 11; };

    captions.push_back ({ tr ("Export Master Mix"), { margin, y, fullWidth, 22 }, 1 });
    y += 30;
    captions.push_back ({ ex.settings.rendersInRealTime
                              ? tr ("The master output is rendered in real time, then converted to the chosen format.")
                              : tr ("The master output is rendered offline (without playing it), then converted to the chosen format."),
                          { margin, y, fullWidth, 30 }, 2 });
    y += 38;

    label (tr ("File name"));
    nameEditor.setBounds (fieldX, y, fieldWidth - 44, rowHeight);
    captions.push_back ({ "." + ex.settings.format, { fieldX + fieldWidth - 40, y, 40, rowHeight }, 6 });
    y += rowHeight + 10;
    label (tr ("Folder"));
    folderLabel.setBounds (fieldX, y, fieldWidth - 86, rowHeight);
    changeFolderButton.setBounds (fieldX + fieldWidth - 80, y, 80, rowHeight);
    y += rowHeight + 10;
    divider();

    row (tr ("Rendering"), renderingBox, 150);
    row (tr ("Format"), formatBox, 110);
    if (! mp3Available)
    {
        captions.push_back ({ tr ("MP3 is not available: the encoder library is missing."), { fieldX, y - 6, fieldWidth, 30 }, 2 });
        y += 28;
    }
    row (tr ("Sample rate"), rateBox, 110);
    bitDepthBox.setVisible (false);
    modeBox.setVisible (false);
    bitrateBox.setVisible (false);
    qualityBox.setVisible (false);
    if (! mp3)
    {
        row (tr ("Bit depth"), bitDepthBox, 110);
    }
    else
    {
        row (tr ("Mode"), modeBox, 110);
        if (ex.settings.mp3Mode == "variable")
            row (tr ("Quality"), qualityBox, 150);
        else
            row (tr ("Bitrate"), bitrateBox, 110);
    }
    divider();

    row (tr ("Start (seconds)"), startEditor, 110);
    row (tr ("End (seconds)"), endEditor, 110);

    if (ex.exporting)
    {
        progressBar.setBounds (margin, y, fullWidth, 20);
        y += 30;
    }
    else if (ex.error.isNotEmpty())
    {
        captions.push_back ({ trFormat ("Export failed: %@", { ex.error }), { margin, y, fullWidth, 32 }, 4 });
        y += 38;
    }
    else if (ex.completed)
    {
        captions.push_back ({ tr ("Export completed successfully."), { margin, y, fullWidth, 18 }, 5 });
        y += 26;
    }

    y += 4;
    exportButton.setBounds (getWidth() - margin - 96, y, 96, 28);
    cancelButton.setBounds (getWidth() - margin - 96 - 8 - 96, y, 96, 28);
    y += 28 + margin;
    if (getHeight() != y)
        setSize (getWidth(), y);
}

void MasterExportDialog::paint (juce::Graphics& g)
{
    g.fillAll (background);
    for (const auto& c : captions)
    {
        switch (c.style)
        {
            case 1:
                g.setColour (juce::Colours::white);
                g.setFont (Theme::font (17.0f, true));
                g.drawText (c.text, c.bounds, juce::Justification::centredLeft, true);
                break;
            case 2:
                g.setColour (juce::Colours::white.withAlpha (0.5f));
                g.setFont (Theme::font (11.5f));
                g.drawFittedText (c.text, c.bounds, juce::Justification::topLeft, 2, 1.0f);
                break;
            case 3:
                g.setColour (juce::Colours::white.withAlpha (0.15f));
                g.fillRect (c.bounds);
                break;
            case 4:
                g.setColour (juce::Colour (0xffff5f57));
                g.setFont (Theme::font (12.0f));
                g.drawFittedText (c.text, c.bounds, juce::Justification::topLeft, 2, 1.0f);
                break;
            case 5:
                g.setColour (juce::Colour (0xff32d74b));
                g.setFont (Theme::font (12.0f, true));
                g.drawText (c.text, c.bounds, juce::Justification::centredLeft, true);
                break;
            case 6:
                g.setColour (juce::Colours::white.withAlpha (0.5f));
                g.setFont (Theme::font (13.0f));
                g.drawText (c.text, c.bounds, juce::Justification::centredLeft, true);
                break;
            default:
                g.setColour (juce::Colours::white.withAlpha (0.9f));
                g.setFont (Theme::font (12.0f, true));
                g.drawText (c.text, c.bounds, juce::Justification::centredRight, true);
                break;
        }
    }
}

void MasterExportDialog::PathLabel::paint (juce::Graphics& g)
{
    g.setColour (juce::Colours::black.withAlpha (0.15f));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
    const juce::Font f (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain));
    const auto area = getLocalBounds().reduced (5, 0);
    auto text = path;
    if (juce::GlyphArrangement::getStringWidth (f, text) > (float) area.getWidth())
    {
        // Keep both ends: the drive and the last folders.
        auto head = path.length() / 2, tail = path.length() - head;
        while (head > 1 && tail > 1)
        {
            text = path.substring (0, head) + juce::String::charToString ((juce::juce_wchar) 0x2026) + path.substring (path.length() - tail);
            if (juce::GlyphArrangement::getStringWidth (f, text) <= (float) area.getWidth())
                break;
            if (head >= tail)
                --head;
            else
                --tail;
        }
    }
    g.setColour (juce::Colours::white.withAlpha (0.8f));
    g.setFont (f);
    g.drawText (text, area, juce::Justification::centredLeft, false);
}

/** Closes when the export has ended, at once as a rule: until then the engine is
    not free, and the dialog keeps the main window from it. */
void MasterExportDialog::cancelOrClose()
{
    if (closing)
        return;
    closing = true;
    juce::Component::SafePointer<MasterExportDialog> self (this);
    if (projectState.masterExport().exporting)
        projectState.cancelMasterExport();
    if (self != nullptr)
        self->refresh();
}

void MasterExportDialog::close()
{
    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0);
}

void MasterExportDialog::show (juce::Component* parent, ProjectState& state)
{
    if (! state.beginMasterExportDialog())
        return;
    (new Window (new MasterExportDialog (state), parent))->enterModalState (true, nullptr, true);
}
} // namespace mydaw
