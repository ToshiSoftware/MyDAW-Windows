// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "PluginWindowActivity.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <utility>

namespace mydaw::PluginWindowActivity
{
namespace
{
HWND watched = nullptr;
HHOOK hook = nullptr;
int count = 0;
std::function<void (bool)> undoKeys;

bool isWithin (HWND window)
{
    while (window != nullptr)
    {
        window = GetAncestor (window, GA_ROOT);
        if (window == watched)
            return true;
        window = window != nullptr ? GetWindow (window, GW_OWNER) : nullptr;
    }
    return false;
}

/** A button was let go, but the plug-in has not been told yet: its drag is not
    over. The state now is ahead of the messages (GetKeyState follows them). */
bool isReleasePending()
{
    bool isDownForPlugin = false, isDown = false;
    for (const int button : { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON })
    {
        isDownForPlugin = isDownForPlugin || GetKeyState (button) < 0;
        isDown = isDown || GetAsyncKeyState (button) < 0;
    }
    return isDownForPlugin && (isDown || GetInputState());
}

/** Undo or redo, not in a dialog of the plug-in's own or with a menu open. */
bool isUndoKey (const MSG& message, bool& isRedo)
{
    if (message.message != WM_KEYDOWN || (message.wParam != 'Z' && message.wParam != 'Y')
        || GetAncestor (message.hwnd, GA_ROOT) != watched
        || GetKeyState (VK_CONTROL) >= 0 || GetKeyState (VK_MENU) < 0)
        return false;
    const bool isShifted = GetKeyState (VK_SHIFT) < 0;
    if (message.wParam == 'Y' && isShifted)
        return false;
    isRedo = message.wParam == 'Y' || isShifted;
    return ! isBusy (watched);
}

LRESULT CALLBACK messageRead (int code, WPARAM removed, LPARAM data)
{
    if (code == HC_ACTION && removed == PM_REMOVE)
    {
        auto& message = *reinterpret_cast<MSG*> (data);
        bool isRedo = false;
        if (undoKeys && isUndoKey (message, isRedo))
        {
            message.message = WM_NULL;   // the plug-in never sees it
            undoKeys (isRedo);
            return CallNextHookEx (nullptr, code, removed, data);
        }
        switch (message.message)
        {
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONDBLCLK:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONDBLCLK:
            case WM_XBUTTONDOWN:
            case WM_POINTERDOWN:
            case WM_TOUCH:
                if (isWithin (message.hwnd))
                    ++count;
                break;
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
                // Ctrl, Shift or Alt alone is no action.
                if (message.wParam != VK_CONTROL && message.wParam != VK_SHIFT && message.wParam != VK_MENU && isWithin (message.hwnd))
                    ++count;
                break;
            default:
                break;
        }
    }
    return CallNextHookEx (nullptr, code, removed, data);
}
} // namespace

void watch (void* window)
{
    watched = static_cast<HWND> (window);
    if (watched != nullptr && hook == nullptr)
        hook = SetWindowsHookExW (WH_GETMESSAGE, messageRead, nullptr, GetCurrentThreadId());
    else if (watched == nullptr && hook != nullptr)
    {
        UnhookWindowsHookEx (hook);
        hook = nullptr;
    }
}

void setUndoKeys (std::function<void (bool)> handler) { undoKeys = std::move (handler); }

int actions() { return count; }

bool isBusy (void* window)
{
    if (isReleasePending())
        return true;
    GUITHREADINFO info {};
    info.cbSize = sizeof (info);
    if (GetGUIThreadInfo (GetCurrentThreadId(), &info)
        && (info.flags & (GUI_INMENUMODE | GUI_INMOVESIZE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE)) != 0)
        return true;
    return window != nullptr && ! IsWindowEnabled (static_cast<HWND> (window));
}
}
