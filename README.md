# HONOR Hardware Control

Native Win32 settings for the characterized HONOR MRB-XXX/C233 laptop. Build on Windows x64 with the Visual Studio C++ workload.

    powershell.exe -NoProfile -File desktop-prototypes/Build.ps1 -NativeOnly -NoVendorAudio

## Installer and background hotkeys

Build the MSI with WiX 6.0.2 on PATH.

    powershell.exe -NoProfile -File installer/Build-Msi.ps1 -Version 0.1.1

Install for the current Windows user by opening the MSI. Use the Start menu to open Hardware Control or to enable or disable background hotkeys at sign-in. The current background host handles Fn+F10 on the supported laptop. The display features continue to use separate workers when explicitly enabled. Close the settings window and turn off active display and fan workers before maintenance. Windows Settings lists the app for uninstall.

## Dependencies and validation

The public build and MSI use Windows and the C++ toolchain. They ship without vendor DLLs. Hardware controls require the corresponding Windows device drivers and firmware interfaces. The original speaker presets use the Spatial and Awinic audio libraries. Original headphone modes also use the DTS library. The optional Senary input path requires its vendor library, while the Realtek input and call processing path queries the registered Realtek driver component.

The Windows workflow installs two MSI versions on a clean runner, registers and starts the real user task, checks singleton behavior and rollback after an injected upgrade failure, upgrades a running background, then verifies disable, uninstall, and reinstall. EC, HID, HDR, physical Fn input, audio endpoints, and resume behavior are verified separately on the target laptop.
