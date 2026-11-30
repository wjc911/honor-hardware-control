# HONOR Hardware Control

Native Win32 hardware settings tested on the HONOR MagicBook Art 14 2025 (MRB-XXX/C233). Build on Windows x64 with the Visual Studio C++ workload.

    powershell.exe -NoProfile -File desktop-prototypes/Build.ps1 -NativeOnly -NoVendorAudio

## Installer and background hotkeys

Download the MSI from [GitHub Releases](https://github.com/wjc911/honor-hardware-control/releases). To build it locally, put WiX 6.0.2 on PATH.

    powershell.exe -NoProfile -File installer/Build-Msi.ps1 -Version 0.1.16

Open the MSI from Explorer while signed in to your Windows administrator account. Setup installs to Program Files, starts the tray and hotkey host, and registers a task with Windows Task Scheduler so that account can open the settings with hardware write access. Approve Windows authorization during installation. Click the tray icon or press Fn+F10 to open or restore the same settings window without an additional prompt. Fn+F7 toggles the current Windows input endpoint and displays the verified mute state. The keyboard indicator follows the mute state through a separate on-demand task. The right trackpad edge dispatches Windows shell volume commands while its preference is enabled. The Start menu also lets you disable or re-enable the background. Close the settings window and turn off active display and fan workers before maintenance. After a successful install, the tray host removes the earlier per-user MSI for the same account when present. Uninstall from Windows Settings.

## Dependencies and validation

The public build and MSI use Windows and the C++ toolchain. They ship without vendor DLLs. Hardware controls require the corresponding Windows device drivers and firmware interfaces. The original speaker presets use the Spatial and Awinic audio libraries. Original headphone modes also use the DTS library. The optional Senary input path requires its vendor library, while the Realtek input and call processing path queries the registered Realtek driver component.

The Windows workflow checks that the MSI allows the Windows Installer elevation prompt and tests automatic background startup, the task and process permissions, single-instance settings activation, failed installation and upgrade rollback, upgrades with a running background, repair after opting out, uninstall, and reinstall. EC, HID, HDR, physical Fn input, audio endpoints, and resume behavior are verified separately on the target laptop.
