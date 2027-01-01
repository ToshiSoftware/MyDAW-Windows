// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ProcessUtils.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>

namespace mydaw::ProcessUtils
{
unsigned long currentProcessId()
{
    return GetCurrentProcessId();
}

long long runningProcessStartTime (unsigned long processId)
{
    const auto process = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, processId);
    if (process == nullptr)
        return 0;
    long long result = 0;
    FILETIME created {}, exited {}, kernel {}, user {};
    // One that has ended stays known while another program holds a handle to it.
    if (WaitForSingleObject (process, 0) == WAIT_TIMEOUT && GetProcessTimes (process, &created, &exited, &kernel, &user))
        result = ((long long) created.dwHighDateTime << 32) | (long long) created.dwLowDateTime;
    CloseHandle (process);
    return result;
}

void waitForProcessExit (unsigned long processId, unsigned long timeoutMs)
{
    if (auto process = OpenProcess (SYNCHRONIZE, FALSE, processId))
    {
        WaitForSingleObject (process, timeoutMs);
        CloseHandle (process);
    }
}

void suppressErrorDialogs()
{
    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
}

void exitNow()
{
    TerminateProcess (GetCurrentProcess(), 0);
}

bool startProcess (const std::wstring& commandLine)
{
    auto writable = commandLine;   // CreateProcessW may change it
    STARTUPINFOW startup {};
    startup.cb = sizeof (startup);
    PROCESS_INFORMATION process {};
    if (! CreateProcessW (nullptr, writable.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
        return false;
    CloseHandle (process.hThread);
    CloseHandle (process.hProcess);
    return true;
}

void initialiseCom()
{
    CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
}

void setOwnerWindow (void* window, void* owner)
{
    if (window != nullptr)
        SetWindowLongPtrW (static_cast<HWND> (window), GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR> (owner));
}

void giveFrontToOwner (void* window)
{
    const auto handle = static_cast<HWND> (window);
    if (handle == nullptr || GetForegroundWindow() != handle)
        return;
    if (const auto owner = GetWindow (handle, GW_OWNER))
        SetForegroundWindow (owner);
}

int askAside (const std::wstring& title, const std::wstring& text, const std::wstring& firstButton,
              const std::wstring& secondButton, const std::function<bool()>& isOver)
{
    // Looked up by hand: only version 6 of the library has it.
    const auto library = LoadLibraryW (L"comctl32.dll");
    using Show = HRESULT (WINAPI*) (const TASKDIALOGCONFIG*, int*, int*, BOOL*);
    const auto show = library != nullptr ? reinterpret_cast<Show> (reinterpret_cast<void*> (GetProcAddress (library, "TaskDialogIndirect"))) : nullptr;
    if (show == nullptr)
        return 0;
    constexpr int firstID = 101, secondID = 102;
    const TASKDIALOG_BUTTON buttons[] = { { firstID, firstButton.c_str() }, { secondID, secondButton.c_str() } };
    TASKDIALOGCONFIG config {};
    config.cbSize = sizeof (config);
    config.dwFlags = TDF_CALLBACK_TIMER | TDF_SIZE_TO_CONTENT;
    config.pszWindowTitle = L"MyDAW";
    config.pszMainIcon = TD_WARNING_ICON;
    config.pszMainInstruction = title.c_str();
    config.pszContent = text.c_str();
    config.cButtons = 2;
    config.pButtons = buttons;
    config.nDefaultButton = firstID;
    config.lpCallbackData = reinterpret_cast<LONG_PTR> (&isOver);
    config.pfCallback = [] (HWND window, UINT what, WPARAM, LPARAM, LONG_PTR data) -> HRESULT
    {
        if (what == TDN_CREATED)
        {
            // Over the window that hangs, which cannot make room.
            SetWindowPos (window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            SetForegroundWindow (window);
        }
        else if (what == TDN_TIMER && (*reinterpret_cast<const std::function<bool()>*> (data))())
            SendMessageW (window, TDM_CLICK_BUTTON, IDCANCEL, 0);
        return S_OK;
    };
    config.dwFlags |= TDF_ALLOW_DIALOG_CANCELLATION;   // for the line above; Esc is the same as waiting
    int chosen = 0;
    if (FAILED (show (&config, &chosen, nullptr, nullptr)))
        return 0;
    return chosen == firstID ? 1 : chosen == secondID ? 2 : 0;
}

CharacterKey keyForCharacter (wchar_t character)
{
    const auto scan = VkKeyScanW (character);
    if (scan == -1)
        return {};
    return { (int) LOWORD (MapVirtualKeyW (LOBYTE (scan), MAPVK_VK_TO_CHAR)), (HIBYTE (scan) & 1) != 0 };
}
}
