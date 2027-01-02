// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ProcessUtils.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <commctrl.h>
#include <objbase.h>

#include <vector>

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

void setWindowTakesInput (void* window, bool takesInput)
{
    const auto handle = (HWND) window;
    if (handle == nullptr || (IsWindowEnabled (handle) != FALSE) == takesInput)
        return;
    EnableWindow (handle, takesInput ? TRUE : FALSE);
    if (takesInput && GetForegroundWindow() == handle)
        SetFocus (handle);   // a window that is disabled loses it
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

void dispatchPluginMessages()
{
    // A plug-in's windows, hidden ones too, belong to its own DLL.
    std::vector<HWND> windows;
    const auto add = [] (HWND window, LPARAM list) -> BOOL
    {
        if (reinterpret_cast<HINSTANCE> (GetWindowLongPtrW (window, GWLP_HINSTANCE)) != GetModuleHandleW (nullptr))
            reinterpret_cast<std::vector<HWND>*> (list)->push_back (window);
        return TRUE;
    };
    EnumThreadWindows (GetCurrentThreadId(), add, reinterpret_cast<LPARAM> (&windows));
    for (HWND window = nullptr; (window = FindWindowExW (HWND_MESSAGE, window, nullptr, nullptr)) != nullptr;)
        if (GetWindowThreadProcessId (window, nullptr) == GetCurrentThreadId())
            add (window, reinterpret_cast<LPARAM> (&windows));
    windows.push_back (reinterpret_cast<HWND> ((LONG_PTR) -1));   // messages to the thread, without a window

    MSG message;
    for (const auto window : windows)
        for (int i = 0; i < 100 && PeekMessageW (&message, window, 0, 0, PM_REMOVE); ++i)
        {
            if (message.message == WM_QUIT)
            {
                PostQuitMessage ((int) message.wParam);   // for MyDAW's own loop, later
                break;
            }
            TranslateMessage (&message);
            DispatchMessageW (&message);
        }
}

bool isPortHeldByAnotherProcess (unsigned short port)
{
    DWORD size = 0;
    std::vector<unsigned char> data;
    // The table may grow between the two calls.
    for (int i = 0; i < 4; ++i)
    {
        const auto result = GetExtendedTcpTable (data.empty() ? nullptr : data.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
        if (result == ERROR_INSUFFICIENT_BUFFER)
        {
            data.resize (size);
            continue;
        }
        if (result != NO_ERROR || data.empty())
            return false;
        const auto* table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*> (data.data());
        for (DWORD row = 0; row < table->dwNumEntries; ++row)
        {
            const auto big = (unsigned short) table->table[row].dwLocalPort;   // network byte order
            if ((unsigned short) ((big >> 8) | (big << 8)) == port && table->table[row].dwOwningPid != GetCurrentProcessId())
                return true;
        }
        return false;
    }
    return false;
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
