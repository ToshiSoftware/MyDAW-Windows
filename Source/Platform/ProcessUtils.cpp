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

void initialiseCom()
{
    CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
}

void setOwnerWindow (void* window, void* owner)
{
    if (window != nullptr)
        SetWindowLongPtrW (static_cast<HWND> (window), GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR> (owner));
}

CharacterKey keyForCharacter (wchar_t character)
{
    const auto scan = VkKeyScanW (character);
    if (scan == -1)
        return {};
    return { (int) LOWORD (MapVirtualKeyW (LOBYTE (scan), MAPVK_VK_TO_CHAR)), (HIBYTE (scan) & 1) != 0 };
}
}
