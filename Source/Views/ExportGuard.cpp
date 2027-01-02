// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ExportGuard.h"
#include "../Control/CommandRegistry.h"
#include "../Models/Localization.h"
#include "../Platform/ProcessUtils.h"

namespace mydaw
{
namespace
{
constexpr double waitingAfterSeconds = 5.0;

/** A question or dialog that is open, or a part of one. */
bool isModal (const juce::Component* window)
{
    auto& manager = *juce::ModalComponentManager::getInstance();
    for (int i = manager.getNumModalComponents(); --i >= 0;)
        if (auto* modal = manager.getModalComponent (i); modal != nullptr && modal->getTopLevelComponent() == window)
            return true;
    return false;
}
} // namespace

ExportGuard::ExportGuard (ProjectState& state, juce::Component& mainView, std::function<bool()> relaunch)
    : projectState (state), view (mainView), restart (std::move (relaunch))
{
    // At once: what was clicked during the first wait has not been handled yet.
    projectState.onExportEndAwaited = [this] { update(); };
    startTimerHz (20);
}

ExportGuard::~ExportGuard()
{
    unblockInput();
    projectState.onExportEndAwaited = nullptr;
    if (question != nullptr)
        question->exitModalState (0);
}

void ExportGuard::update()
{
    if (restarting)
        return;
    const bool cancelling = projectState.isExportCancelling();
    const double stalled = projectState.exportStallSeconds();
    // The export's own dialog is in front of MyDAW's windows, with its Cancel.
    const bool hasDialog = projectState.onMasterExportChanged != nullptr;
    const bool stalls = ! hasDialog && stalled > ProjectState::exportStallLimit;

    if (cancelling || stalls)
        blockInput();
    else
        unblockInput();   // first: Windows would bring another program to the front

    if (! cancelling && stalls && stalled > waitingAfterSeconds)
        showWaiting();
    else if (waiting != nullptr && (cancelling || ! stalls))
    {
        giveFrontToMain();
        waiting = nullptr;
    }

    if (projectState.isExportRenderHung())
        askToRestart();
    else if (question != nullptr)
    {
        question->exitModalState (0);
        question = nullptr;
        giveFrontToMain();
    }
}

/** Before a message of MyDAW closes, or Windows may pick another program. */
void ExportGuard::giveFrontToMain()
{
    if (auto* main = view.getTopLevelComponent(); main != nullptr && juce::Process::isForegroundProcess())
        main->toFront (true);
}

void ExportGuard::blockInput()
{
    auto& desktop = juce::Desktop::getInstance();
    for (int i = desktop.getNumComponents(); --i >= 0;)
    {
        auto* window = desktop.getComponent (i);
        if (window == nullptr || window == waiting.get() || ! window->isVisible()
            || isModal (window))
            continue;
        if (std::none_of (blocked.begin(), blocked.end(), [window] (const auto& b) { return b == window; }))
        {
            blocked.emplace_back (window);
            window->addKeyListener (this);   // the last one added is asked first
        }
        if (! window->getProperties().contains (plugInWindow))
            ProcessUtils::setWindowTakesInput (window->getWindowHandle(), false);
    }
}

void ExportGuard::unblockInput()
{
    for (auto& window : std::exchange (blocked, {}))
        if (window != nullptr)
        {
            window->removeKeyListener (this);
            ProcessUtils::setWindowTakesInput (window->getWindowHandle(), true);
        }
}

void ExportGuard::showWaiting()
{
    if (waiting != nullptr || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
        return;
    waiting = std::make_unique<juce::AlertWindow> (tr ("The export is waiting for a plug-in."),
                                                   tr ("When the plug-in responds, the export goes on and this message closes by itself."),
                                                   juce::MessageBoxIconType::InfoIcon, &view);
    waiting->addButton (tr ("Cancel Export"), 1);
    // Not modal, so that the plug-in's window can be used.
    waiting->getButton (0)->onClick = [this]
    {
        juce::MessageManager::callAsync ([weak = juce::WeakReference<ProjectState> (&projectState)]
        {
            if (auto* state = weak.get())
                control::cancelExportJob (*state);
        });
    };
    waiting->setVisible (true);
    if (auto* main = view.getTopLevelComponent(); main != nullptr && waiting->getWindowHandle() != nullptr)
        ProcessUtils::setOwnerWindow (waiting->getWindowHandle(), main->getWindowHandle());
    waiting->toFront (true);
}

/** Tried again every moment while another question is open. */
void ExportGuard::askToRestart()
{
    auto& manager = *juce::ModalComponentManager::getInstance();
    if (question != nullptr)
        return;
    for (int i = manager.getNumModalComponents(); --i >= 0;)
        if (auto* modal = manager.getModalComponent (i); modal != nullptr && ! modal->getProperties().contains (exportDialog))
            return;
    question = new juce::AlertWindow (tr ("A plug-in does not respond, so the export cannot be ended."),
                                      tr ("MyDAW needs to restart. You can save the project first; the plug-in settings are saved as they were when the export started. If the plug-in responds again, this message closes by itself."),
                                      juce::MessageBoxIconType::WarningIcon, &view);
    question->addButton (tr ("Save and Restart"), 1);
    question->addButton (tr ("Restart Without Saving"), 2);
    question->enterModalState (true, juce::ModalCallbackFunction::create (
        [self = juce::WeakReference<ExportGuard> (this)] (int result)
        {
            if (self == nullptr || result == 0)
                return;
            self->question = nullptr;
            // A failed save has said why, and the question comes again.
            if (result == 1 && self->projectState.isProjectOpen() && ! self->projectState.saveProject())
                return;
            self->restarting = self->restart();
        }), true);
}
} // namespace mydaw
