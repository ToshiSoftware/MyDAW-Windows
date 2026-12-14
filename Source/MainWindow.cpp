// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MainWindow.h"
#include "Models/Resources.h"

namespace mydaw
{
MainWindow::MainWindow (AudioDeviceService& audio, ProjectState& state, RecentProjects& recent)
    : DocumentWindow ("MyDAW", juce::Colour (0xff1e1e1e), DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true);
    mainView = new MainDAWView (audio, state, recent);
    setMenuBar (mainView);
    setContentOwned (mainView, true);
    addKeyListener (mainView->commandManager().getKeyMappings());

    const auto icon = Resources::getImage ("AppIcon.png");
    if (icon.isValid())
        setIcon (icon);

    setResizable (true, false);
    setResizeLimits (900, 600, 10000, 10000);
    centreWithSize (1400, 900);
    setVisible (true);
    mainView->grabKeyboardFocus();
}

MainWindow::~MainWindow()
{
    setMenuBar (nullptr);
}

void MainWindow::closeButtonPressed()
{
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}
} // namespace mydaw
