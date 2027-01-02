// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TextFieldRelease.h"

namespace phazite::ui
{
TextFieldRelease::TextFieldRelease()
{
    auto& desktop = juce::Desktop::getInstance();
    desktop.addGlobalMouseListener (this);
    desktop.addFocusChangeListener (this);
    field = dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent());
}

TextFieldRelease::~TextFieldRelease()
{
    auto& desktop = juce::Desktop::getInstance();
    desktop.removeFocusChangeListener (this);
    desktop.removeGlobalMouseListener (this);
}

void TextFieldRelease::mouseDown (const juce::MouseEvent& e)
{
    // JUCE has given the keys to what the press landed on already, if it takes them; this hears the press after that.
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    auto* focusedField = dynamic_cast<juce::TextEditor*> (focused);
    auto* pressed = e.eventComponent;

    if ((focusedField == nullptr && dynamic_cast<juce::Slider*> (focused) == nullptr) || pressed == nullptr || pressed == focused
        || focused->isParentOf (pressed))
        return;

    // The scroll bar of a view that the field is in: the user looks at what else is there, and types on.
    if (const auto* bar = dynamic_cast<const juce::ScrollBar*> (pressed); focusedField != nullptr && bar != nullptr)
        if (const auto* view = dynamic_cast<const juce::Viewport*> (bar->getParentComponent());
            view != nullptr && view->isParentOf (focused))
            return;

    // While a menu, a call-out or a dialog is up: only a press in the one the field is in lets it go (its menu's items,
    // over it, are the field's; a press outside its dialog does nothing).
    // The window's hold on its input is none of these: a press under it does nothing, and a value half typed stays as it is.
    if (auto* modal = juce::Component::getCurrentlyModalComponent())
        if ((isHold != nullptr && isHold (modal)) || modal->isParentOf (focused) == pressed->isCurrentlyBlockedByAnotherModalComponent())
            return;

    if (focusedField != nullptr)
        clearSelection (*focusedField);

    focused->giveAwayKeyboardFocus();
}

void TextFieldRelease::globalFocusChanged (juce::Component* focused)
{
    // The keys left the app (its window went behind another app's), or a press let the field go and took its selection:
    // the field keeps what it shows.
    if (focused == nullptr)
        return;

    if (auto* left = field.getComponent(); left != nullptr && left != focused)
        clearSelection (*left);

    field = dynamic_cast<juce::TextEditor*> (focused);
}

void clearSelection (juce::TextEditor& field)
{
    if (! field.getHighlightedRegion().isEmpty())
        field.setCaretPosition (field.getCaretPosition());
}
} // namespace phazite::ui
