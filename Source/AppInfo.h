// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

namespace mydaw::AppInfo
{
/** Shown on the start screen and in About (the Mac version's CFBundleShortVersionString). */
constexpr const char* version = "4.0";
constexpr const char* copyright = "Copyright (C) 2026 ToshiSoftware";
/** Where the complete source of this program is published (AGPLv3). */
constexpr const char* sourceUrl = "https://github.com/ToshiSoftware/MyDAW-Windows";
/** The operation manual, in the GUI language (as the Mac version's Help menu): the PDF the
    installer puts beside MyDAW.exe (made by scripts/make-manual.ps1 from docs/manual), or,
    when it is not there (a development build), the same file on GitHub. */
constexpr const char* manualFileJapanese = "OperationManual_jp.pdf";
constexpr const char* manualFileEnglish = "OperationManual_en.pdf";
constexpr const char* manualUrlJapanese = "https://github.com/ToshiSoftware/MyDAW-Windows/blob/main/docs/manual/OperationManual_jp.pdf";
constexpr const char* manualUrlEnglish = "https://github.com/ToshiSoftware/MyDAW-Windows/blob/main/docs/manual/OperationManual_en.pdf";
}
