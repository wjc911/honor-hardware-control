# HONOR Hardware Control

Native Win32 settings for the characterized HONOR MRB-XXX/C233 laptop. The source builds on Windows x64 with the Visual Studio C++ workload.

    powershell.exe -NoProfile -File desktop-prototypes/Build.ps1 -NativeOnly

The Windows CI runner builds without local HONOR software or optional vendor audio DLLs. Device support is detected at runtime. Demo mode opens the UI with sample data for software tests. EC, HID, Fn, HDR, audio endpoint, and wake behavior are verified separately on the target laptop.
