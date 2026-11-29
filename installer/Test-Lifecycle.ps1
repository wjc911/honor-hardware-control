#requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$First,
    [Parameter(Mandatory)][string]$Second,
    [Parameter(Mandatory)][string]$BrokenUpgrade,
    [string]$LogDirectory = (Join-Path $PSScriptRoot 'out\lifecycle')
)

$ErrorActionPreference = 'Stop'
$null = New-Item -ItemType Directory -Path $LogDirectory -Force
$logPath = (Resolve-Path -LiteralPath $LogDirectory).Path
$installRoot = Join-Path $env:ProgramFiles 'HonorHardwareControl'
$background = Join-Path $installRoot 'HonorBackground.exe'
$front = Join-Path $installRoot 'HonorWin32.exe'
$sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$taskName = "HonorHardwareControl.Tray-$sid"
$settingsTaskName = "HonorHardwareControl.Settings-$sid"
$ledTaskName = "HonorHardwareControl.MicLed-$sid"
$prefs = 'HKCU:\Software\HonorHardwareControl'

$shortcutFolder = Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'HONOR Hardware Control'

function Assert([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw $Message }
}

function PackageValue([string]$Msi, [string]$Name) {
    $database = (New-Object -ComObject WindowsInstaller.Installer).OpenDatabase($Msi, 0)
    $query = 'SELECT Value FROM Property WHERE Property = ''{0}''' -f $Name
    $view = $database.OpenView($query)
    $null = $view.Execute()
    $view.Fetch().StringData(1).Trim()
}

function Assert-PackageElevation([string]$Msi) {
    Assert ((PackageValue $Msi 'ALLUSERS') -eq '1') 'The MSI must request a per-machine install'
    $database = (New-Object -ComObject WindowsInstaller.Installer).OpenDatabase($Msi, 0)
    $wordCount = [int]$database.SummaryInformation(0).Property(15)
    Assert (($wordCount -band 8) -eq 0) 'The MSI summary suppresses Windows Installer elevation'

    $tables = $database.OpenView('SELECT `Name` FROM `_Tables` WHERE `Name` = ''LaunchCondition''')
    $null = $tables.Execute()
    if ($tables.Fetch()) {
        $conditions = $database.OpenView('SELECT `Condition` FROM `LaunchCondition`')
        $null = $conditions.Execute()
        while ($row = $conditions.Fetch()) {
            Assert ($row.StringData(1) -notmatch '\b(AdminUser|Privileged|MsiRunningElevated)\b') `
                'A launch condition checks privileges before Windows Installer can request UAC consent'
        }
    }
}

Add-Type -TypeDefinition @"
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
public static class HonorInstallerProduct {
    [DllImport("msi.dll", ExactSpelling = true, CharSet = CharSet.Unicode)]
    private static extern uint MsiGetProductInfoExW(string product, string sid, uint context,
        string property, StringBuilder result, ref uint length);

    public static uint Version(string product, StringBuilder result, ref uint length) {
        return MsiGetProductInfoExW(product, null, 4, "VersionString", result, ref length);
    }

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool GetTokenInformation(IntPtr token, int type, out int elevated, int length, out int size);
    [DllImport("kernel32.dll")]
    private static extern bool CloseHandle(IntPtr handle);
    [DllImport("user32.dll")]
    public static extern bool ShowWindowAsync(IntPtr window, int command);
    [DllImport("user32.dll")]
    public static extern bool IsIconic(IntPtr window);

    public static bool Elevated(IntPtr process) {
        IntPtr token;
        int elevated, size;
        if (!OpenProcessToken(process, 8, out token)) throw new Win32Exception(Marshal.GetLastWin32Error());
        try {
            if (!GetTokenInformation(token, 20, out elevated, 4, out size))
                throw new Win32Exception(Marshal.GetLastWin32Error());
            return elevated != 0;
        } finally { CloseHandle(token); }
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr LoadLibraryEx(string path, IntPtr reserved, uint flags);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindResource(IntPtr module, IntPtr name, IntPtr type);
    [DllImport("kernel32.dll")]
    private static extern IntPtr LoadResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32.dll")]
    private static extern IntPtr LockResource(IntPtr resource);
    [DllImport("kernel32.dll")]
    private static extern int SizeofResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32.dll")]
    private static extern bool FreeLibrary(IntPtr module);

    public static string Manifest(string path) {
        IntPtr module = LoadLibraryEx(path, IntPtr.Zero, 0x22);
        if (module == IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
        try {
            IntPtr resource = FindResource(module, new IntPtr(1), new IntPtr(24));
            IntPtr data = resource == IntPtr.Zero ? IntPtr.Zero : LockResource(LoadResource(module, resource));
            if (data == IntPtr.Zero) throw new InvalidOperationException("Embedded manifest missing");
            byte[] bytes = new byte[SizeofResource(module, resource)];
            Marshal.Copy(data, bytes, 0, bytes.Length);
            return Encoding.UTF8.GetString(bytes);
        } finally { FreeLibrary(module); }
    }
}
"@

function InstalledVersion([string]$Product) {
    $result = New-Object Text.StringBuilder 128
    [uint32]$characters = $result.Capacity
    $status = [HonorInstallerProduct]::Version($Product, $result, [ref]$characters)
    if ($status -eq 1605) { return '' }
    Assert ($status -eq 0) "Machine Windows Installer query failed for $Product with error $status"
    $result.ToString()
}

function Invoke-Msi([string]$Action, [string]$Target, [string]$Step, [int]$Expected = 0) {
    $log = Join-Path $logPath "$Step.log"
    $args = '{0} "{1}" /qn /norestart /L*v "{2}"' -f $Action, $Target, $log
    $process = Start-Process -FilePath "$env:SystemRoot\System32\msiexec.exe" -ArgumentList $args -WindowStyle Hidden -Wait -PassThru
    if ($process.ExitCode -ne $Expected) {
        Select-String -LiteralPath $log -Pattern 'Return value 3|HONOR Hardware Control:|Error 1[567]' -Context 2,2 |
            Select-Object -Last 12 | ForEach-Object { Write-Host $_.ToString() }
    }
    Assert ($process.ExitCode -eq $Expected) "$Step exit $($process.ExitCode), expected $Expected"
    Write-Host "$Step passed ($Expected)"
}

function Background-Code([string]$Arguments) {
    $launch = [Diagnostics.ProcessStartInfo]::new()
    $launch.FileName = $background
    $launch.Arguments = $Arguments
    $launch.UseShellExecute = $false
    $launch.CreateNoWindow = $true
    $process = [Diagnostics.Process]::Start($launch)
    if (!$process.WaitForExit(10000)) {
        $process.Kill()
        $null = $process.WaitForExit(4000)
        throw "Background command timed out: $Arguments"
    }
    $process.ExitCode
}

function Wait-WindowMinimized([IntPtr]$Window, [bool]$Minimized) {
    $deadline = (Get-Date).AddSeconds(6)
    do {
        if ([HonorInstallerProduct]::IsIconic($Window) -eq $Minimized) { return }
        Start-Sleep -Milliseconds 120
    } while ((Get-Date) -lt $deadline)
    throw "Settings window minimized state did not become $Minimized"
}

function Test-SettingsLaunch {
    $task = Get-OwnSettingsTask
    Assert ($task.Principal.RunLevel -eq 'Highest' -and $task.Principal.LogonType -eq 'Interactive') 'Wrong settings task credentials'
    Assert (!$task.Triggers -and $task.Actions.Count -eq 1) 'The elevated settings task should only run on demand'
    Assert ($task.Actions.Execute -eq $front -and $task.Actions.Arguments -eq '--installed-settings') 'Unexpected elevated action'
    $scheduler = New-Object -ComObject 'Schedule.Service'
    $scheduler.Connect()
    $sddl = $scheduler.GetFolder('\').GetTask($settingsTaskName).GetSecurityDescriptor(7)
    $descriptor = [Security.AccessControl.RawSecurityDescriptor]::new($sddl)
    Assert ($descriptor.Owner.Value -eq 'S-1-5-18') 'The elevated task is not owned by SYSTEM'
    $grant = @($descriptor.DiscretionaryAcl | Where-Object { $_.SecurityIdentifier.Value -eq $sid })
    Assert ($grant.Count -eq 1 -and ($grant[0].AccessMask -band 0x500D0156) -eq 0) 'The elevated task grants the user write access'

    $process = $null
    try {
        Assert ((Background-Code '--open --quiet') -eq 0) 'Could not request the installed settings window'
        $deadline = (Get-Date).AddSeconds(15)
        do {
            $process = Get-Process -Name HonorWin32 -ErrorAction SilentlyContinue |
                Where-Object { $_.MainWindowHandle -ne 0 }
            if ($process) { break }
            Start-Sleep -Milliseconds 200
        } while ((Get-Date) -lt $deadline)
        Assert ($null -ne $process -and @($process).Count -eq 1) 'Installed settings window did not initialize'
        Assert ([HonorInstallerProduct]::Elevated($process.Handle)) 'The scheduled settings window is missing its administrator token'
        $window = $process.MainWindowHandle
        Assert ([HonorInstallerProduct]::ShowWindowAsync($window, 6)) 'Could not minimize the settings window'
        Wait-WindowMinimized $window $true

        foreach ($repeat in 1..4) {
            Assert ((Background-Code '--open --quiet') -eq 0) 'Repeated settings activation failed'
        }
        $duplicate = Start-Process -FilePath $front -WindowStyle Hidden -PassThru
        Assert ($duplicate.WaitForExit(5000) -and $duplicate.ExitCode -eq 0) 'Concurrent direct opening did not return to the existing UI'
        $instances = @(Get-Process -Name HonorWin32)
        Wait-WindowMinimized $window $false
        Assert ($instances.Count -eq 1 -and $instances[0].Id -eq $process.Id -and $instances[0].MainWindowHandle -eq $window) 'Repeated launches created another UI instance'
        Write-Host 'Elevated launch through the installed task and single-instance activation passed'
    } finally {
        if ($process -and !$process.HasExited -and !($process.CloseMainWindow() -and $process.WaitForExit(6000))) {
            $process.Kill()
            $null = $process.WaitForExit(4000)
        }
    }
}

function Wait-Ready([bool]$Running) {
    $deadline = (Get-Date).AddSeconds(18)
    do {
        if (((Background-Code '--status') -eq 0) -eq $Running) { return }
        Start-Sleep -Milliseconds 250
    } while ((Get-Date) -lt $deadline)
    throw "Background ready state did not become $Running"
}

function Get-OwnTask {
    Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue
}

function Get-OwnSettingsTask {
    Get-ScheduledTask -TaskName $settingsTaskName -ErrorAction SilentlyContinue
}

function Get-OwnLedTask {
    Get-ScheduledTask -TaskName $ledTaskName -ErrorAction SilentlyContinue
}

function Assert-Installed([string]$Product, [string]$Version) {
    Assert (Test-Path -LiteralPath $front -PathType Leaf) 'Settings executable missing'
    Assert (Test-Path -LiteralPath $background -PathType Leaf) 'Background executable missing'
    $led = Get-OwnLedTask
    Assert ($led.Principal.RunLevel -eq 'Highest' -and $led.Principal.LogonType -eq 'Interactive') 'Wrong LED task credentials'
    Assert (!$led.Triggers -and $led.Actions.Count -eq 1 -and $led.Actions.Execute -eq $front -and
        $led.Actions.Arguments -eq '--sync-mic-led') 'The elevated LED task must use a fixed on-demand action'
    Assert ($led.Settings.MultipleInstances -eq 'Queue' -and $led.Settings.ExecutionTimeLimit -eq 'PT15S') 'Wrong LED task lifetime'
    Assert ((InstalledVersion $Product) -eq $Version) "Machine product registration does not show version $Version"
    Assert ((Get-Item -LiteralPath $front).VersionInfo.FileVersion -eq $Version) 'Settings file version mismatch'
    Assert ((Get-Item -LiteralPath $background).VersionInfo.FileVersion -eq $Version) 'Background file version mismatch'
    Assert ((Get-ChildItem -LiteralPath $shortcutFolder -Filter '*.lnk').Count -eq 3) 'Start menu shortcuts missing'
    Assert (!(Get-ChildItem -LiteralPath $installRoot -Filter '*.dll' -Recurse)) 'Unexpected bundled DLL'
    Assert ([HonorInstallerProduct]::Manifest($front) -match 'level\s*=\s*["'']asInvoker["'']') 'The settings executable must use the installed task token without asking for elevation'
    Assert ([HonorInstallerProduct]::Manifest($background) -match 'level\s*=\s*["'']asInvoker["'']') 'The tray and hotkey host must use the launch token'
}

$First = (Resolve-Path -LiteralPath $First).Path
$Second = (Resolve-Path -LiteralPath $Second).Path
$BrokenUpgrade = (Resolve-Path -LiteralPath $BrokenUpgrade).Path
foreach ($package in $First, $Second, $BrokenUpgrade) {
    Assert-PackageElevation $package
}
$firstProduct = PackageValue $First 'ProductCode'
$secondProduct = PackageValue $Second 'ProductCode'
$firstVersion = PackageValue $First 'ProductVersion'
$secondVersion = PackageValue $Second 'ProductVersion'
Assert (!(Test-Path -LiteralPath $installRoot) -and !(Get-OwnTask) -and !(Get-OwnSettingsTask) -and !(Get-OwnLedTask) -and !(Test-Path -LiteralPath $prefs)) 'Use a clean Windows profile for this test.'

try {
    Invoke-Msi '/i' $BrokenUpgrade 'install-rollback' 1603
    $failureLog = Get-Content -LiteralPath (Join-Path $logPath 'install-rollback.log') -Raw
    Assert ($failureLog -match 'Intentional installation failure for rollback testing') 'Install did not reach the rollback test action'
    Assert (!(Get-OwnTask) -and !(Get-OwnSettingsTask) -and !(Get-OwnLedTask)) 'Failed install left scheduled tasks'
    Assert (!(Get-Process -Name HonorBackground -ErrorAction SilentlyContinue)) 'Failed install left a running process'
    Assert (!(Test-Path -LiteralPath $front) -and !(Test-Path -LiteralPath $background)) 'Failed install left program files'

    Invoke-Msi '/i' $First 'install'
    Assert-Installed $firstProduct $firstVersion
    Wait-Ready $true
    Test-SettingsLaunch

    if (!(Test-Path -LiteralPath $prefs)) { $null = New-Item -Path $prefs }
    New-ItemProperty -LiteralPath $prefs -Name Language -Value 'ja' -PropertyType String -Force | Out-Null
    $task = Get-OwnTask
    Assert ($task.State -eq 'Running') 'Windows Task Scheduler does not report Running'
    Assert ($task.Triggers.Count -eq 1 -and $task.Triggers[0].CimClass.CimClassName -eq 'MSFT_TaskLogonTrigger') 'Missing logon trigger'
    Assert ($task.Principal.LogonType -eq 'Interactive' -and $task.Principal.RunLevel -eq 'Limited') 'Wrong task credentials'
    Assert (!$task.Settings.DisallowStartIfOnBatteries -and !$task.Settings.StopIfGoingOnBatteries -and !$task.Settings.WakeToRun) 'Incorrect power behavior'
    Assert ($task.Settings.ExecutionTimeLimit -eq 'PT0S' -and $task.Settings.MultipleInstances -eq 'IgnoreNew') 'Incorrect task instance policy'
    Start-ScheduledTask -TaskName $taskName
    Assert ((Background-Code '--run') -eq 0) 'Duplicate launch did not exit normally'
    Wait-Ready $true
    Write-Host 'Login task, standard token and single-instance launch passed'

    $oldHash = (Get-FileHash -LiteralPath $front).Hash
    Invoke-Msi '/i' $BrokenUpgrade 'upgrade-rollback' 1603
    $failureLog = Get-Content -LiteralPath (Join-Path $logPath 'upgrade-rollback.log') -Raw
    Assert ($failureLog -match 'Intentional installation failure for rollback testing') 'Upgrade did not reach the rollback test action'
    Assert-Installed $firstProduct $firstVersion
    Assert ((Get-FileHash -LiteralPath $front).Hash -eq $oldHash) 'Old program was not restored'
    Wait-Ready $true
    Assert ((Get-OwnTask).Settings.Enabled -and (Get-OwnSettingsTask).Settings.Enabled -and (Get-OwnLedTask).Settings.Enabled) 'Rollback left scheduled tasks disabled'

    Invoke-Msi '/i' $Second 'upgrade'
    Assert-Installed $secondProduct $secondVersion
    Assert (!(InstalledVersion $firstProduct)) 'Old package still registered'
    Assert ((Get-ItemProperty -LiteralPath $prefs).Language -eq 'ja') 'Language preference lost'
    Wait-Ready $true

    Assert ((Background-Code '--disable --quiet') -eq 0) 'Could not disable background'
    Wait-Ready $false
    Assert (!(Get-OwnTask)) 'Disable left a logon task'
    Invoke-Msi '/fa' $secondProduct 'repair-disabled'
    Assert (!(Get-OwnTask)) 'Repair re-enabled the disabled background'
    Wait-Ready $false
    Assert ((Background-Code '--enable --quiet') -eq 0) 'Could not re-enable background'
    Wait-Ready $true

    Invoke-Msi '/x' $secondProduct 'uninstall'
    Assert (!(InstalledVersion $secondProduct)) 'Uninstall left a product registration'
    Assert (!(Get-OwnTask) -and !(Get-OwnSettingsTask) -and !(Get-OwnLedTask)) 'Uninstall left scheduled tasks'
    Assert (!(Get-Process -Name HonorBackground -ErrorAction SilentlyContinue)) 'Uninstall left a running process'
    Assert (!(Test-Path -LiteralPath $front) -and !(Test-Path -LiteralPath $background)) 'Uninstall left program files'
    Assert (!(Test-Path -LiteralPath $shortcutFolder)) 'Uninstall left Start menu shortcuts'
    Assert ((Get-ItemProperty -LiteralPath $prefs).Language -eq 'ja') 'Uninstall removed the retained preference'

    Invoke-Msi '/i' $Second 'reinstall'
    Assert-Installed $secondProduct $secondVersion
    Wait-Ready $true
    Invoke-Msi '/x' $secondProduct 'final-uninstall'
    Write-Host 'Lifecycle passed'
} finally {
    if (Test-Path -LiteralPath $background) { $null = Background-Code '--disable --quiet' }
    foreach ($product in @($firstProduct,$secondProduct)) {
        if ($product -and (InstalledVersion $product)) {
            Start-Process -FilePath "$env:SystemRoot\System32\msiexec.exe" -ArgumentList "/x $product /qn /norestart" -WindowStyle Hidden -Wait
        }
    }
    if (Test-Path -LiteralPath $prefs) { Remove-ItemProperty -LiteralPath $prefs -Name Language -ErrorAction SilentlyContinue }
}
