# HONOR Hardware Control

Native Win32 settings for the characterized HONOR MRB-XXX/C233 laptop. Build on Windows x64 with the Visual Studio C++ workload.

    powershell.exe -NoProfile -File desktop-prototypes/Build.ps1 -NativeOnly -NoVendorAudio

## Installer and background hotkeys

Build the MSI with WiX 6.0.2 on PATH.

    powershell.exe -NoProfile -File installer/Build-Msi.ps1 -Version 0.1.2

Open the MSI to install for the current Windows user. Setup starts the tray and hotkey host and registers it to run at sign-in. Click the tray icon or press Fn+F10 on the supported laptop to open Hardware Control. When starting a new settings window, Windows prompts for administrator access so firmware and device writes are available. The Start menu also lets you disable or re-enable the background. Close the settings window and turn off active display and fan workers before maintenance. Uninstall from Windows Settings.

## Dependencies and validation

The public build and MSI use Windows and the C++ toolchain. They ship without vendor DLLs. Hardware controls require the corresponding Windows device drivers and firmware interfaces. The original speaker presets use the Spatial and Awinic audio libraries. Original headphone modes also use the DTS library. The optional Senary input path requires its vendor library, while the Realtek input and call processing path queries the registered Realtek driver component.

The Windows workflow tests automatic background startup, the app and background privilege manifests, failed installation and upgrade rollback, upgrades with a running background, repair after opting out, uninstall, and reinstall. EC, HID, HDR, physical Fn input, audio endpoints, and resume behavior are verified separately on the target laptop.
