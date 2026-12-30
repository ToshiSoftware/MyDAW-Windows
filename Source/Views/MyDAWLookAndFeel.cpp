// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyDAWLookAndFeel.h"

namespace mydaw
{
namespace
{
const juce::Colour defaultButtonColour (0xff0a6cd6);

bool hasReturn (const juce::Button& button)
{
    return button.isRegisteredForShortcut (juce::KeyPress (juce::KeyPress::returnKey));
}
} // namespace

MyDAWLookAndFeel::MyDAWLookAndFeel()
{
    setDefaultLookAndFeel (this);
    juce::Desktop::getInstance().addFocusChangeListener (this);
}

MyDAWLookAndFeel::~MyDAWLookAndFeel()
{
    juce::Desktop::getInstance().removeFocusChangeListener (this);
    setDefaultLookAndFeel (nullptr);
}

bool MyDAWLookAndFeel::isPressedByReturn (const juce::Button& button)
{
    const auto* parent = button.getParentComponent();
    if (parent == nullptr || ! button.isEnabled())
        return false;
    const auto* focused = dynamic_cast<const juce::Button*> (juce::Component::getCurrentlyFocusedComponent());
    if (focused == nullptr || focused->getParentComponent() != parent)
        return hasReturn (button);
    if (focused != &button)
        return false;
    // Only in dialogs with a default button.
    for (const auto* child : parent->getChildren())
        if (const auto* sibling = dynamic_cast<const juce::Button*> (child); sibling != nullptr && hasReturn (*sibling))
            return true;
    return false;
}

void MyDAWLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& background, bool isHighlighted, bool isDown)
{
    LookAndFeel_V4::drawButtonBackground (g, button, isPressedByReturn (button) ? defaultButtonColour : background, isHighlighted, isDown);
}

juce::AlertWindow* MyDAWLookAndFeel::createAlertWindow (const juce::String& title, const juce::String& message, const juce::String& button1,
                                                        const juce::String& button2, const juce::String& button3, juce::MessageBoxIconType icon,
                                                        int numButtons, juce::Component* associatedComponent)
{
    auto* window = LookAndFeel_V4::createAlertWindow (title, message, button1, button2, button3, icon, numButtons, associatedComponent);
    if (auto* first = window->getButton (0); first != nullptr && numButtons == 3)
        first->addShortcut (juce::KeyPress (juce::KeyPress::returnKey));
    return window;
}

void MyDAWLookAndFeel::globalFocusChanged (juce::Component*)
{
    // The blue moves with the focus.
    if (auto* dialog = juce::ModalComponentManager::getInstance()->getModalComponent (0))
        dialog->repaint();
}
} // namespace mydaw
