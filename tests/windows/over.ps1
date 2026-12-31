# For the build machine only: one build is installed over an older one as a user does it, with the mouse and with the program still
# running, and the sign-in, the settings and what lies on the disk are looked at. It removes everything again.
#   over.ps1 <older Comms-Hub-Native-Setup.exe> <newer one>
#
# update.ps1 only knows installers without a window. The ones of early builds put the program itself where its starter is now, so the
# way from there is another one. Lines begin with "right" or "WRONG", and with "note" for what is only told. The exit code says how
# many are wrong. At the end come small pictures as text, in the form of tests/windows/Report.h.
param([Parameter(Mandatory)][string]$Older, [Parameter(Mandatory)][string]$Newer)
$ErrorActionPreference = 'Stop'
if (-not $env:GITHUB_ACTIONS) { throw 'Only for the build machine: it changes the installed Comms Hub and its settings.' }
$root = "$env:LOCALAPPDATA\Programs\Comms Hub Native"
$settings = "$env:LOCALAPPDATA\Comms Hub Native"
$shortcut = "$([Environment]::GetFolderPath('Programs'))\Comms Hub Native.lnk"
$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\CommsHubNative'
$work = "$env:RUNNER_TEMP\over"
$port = 8124
$script:wrong = 0
$script:pictures = @()
Add-Type -AssemblyName System.Drawing, System.Windows.Forms

function Say([bool]$good, [string]$what) {
    if ($good) { "right $what"; return }
    $script:wrong++
    "WRONG $what"
}
function Wait-Until([scriptblock]$what, [int]$seconds) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt $seconds) { if (& $what) { return $true }; Start-Sleep -Milliseconds 100 }
    return $false
}
function Read-Shared([string]$path) {
    try {
        $file = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite, Delete')
        try { return [IO.StreamReader]::new($file).ReadToEnd() } finally { $file.Dispose() }
    } catch { return '' }
}
function Save-Picture([string]$name) {
    $size = [Windows.Forms.Screen]::PrimaryScreen.Bounds
    $whole = [Drawing.Bitmap]::new($size.Width, $size.Height)
    $graphics = [Drawing.Graphics]::FromImage($whole)
    try {
        $graphics.CopyFromScreen(0, 0, 0, 0, $whole.Size)
        $bytes = [IO.MemoryStream]::new()
        $whole.Save($bytes, [Drawing.Imaging.ImageFormat]::Jpeg)
        $script:pictures += @{ Name = $name; Text = [Convert]::ToBase64String($bytes.ToArray(), 'InsertLineBreaks') }
    } catch { "note no picture $name`: $_" }
    $graphics.Dispose(); $whole.Dispose()
}

# ------------------------------------------------------------------------------------------------------------------------- windows

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class Hand
{
    delegate bool Each(IntPtr window, IntPtr data);
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] struct Point { public int X, Y; }
    [DllImport("user32.dll")] static extern bool EnumWindows(Each each, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr window, Each each, IntPtr data);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr window, StringBuilder text, int size);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr window, StringBuilder text, int size);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] static extern bool IsWindowEnabled(IntPtr window);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr window, uint which);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint flags, uint x, uint y, uint data, UIntPtr extra);

    static string Text(IntPtr window) { var text = new StringBuilder(400); GetWindowTextW(window, text, 400); return text.ToString().Replace("&", ""); }
    static string Kind(IntPtr window) { var text = new StringBuilder(100); GetClassNameW(window, text, 100); return text.ToString(); }

    public static List<IntPtr> Children(int process)
    {
        var found = new List<IntPtr>();
        EnumWindows((window, _) =>
        {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner == process && IsWindowVisible(window)) { EnumChildWindows(window, (child, __) => { found.Add(child); return true; }, IntPtr.Zero); }
            return true;
        }, IntPtr.Zero);
        return found;
    }
    /** That one can press now. */
    public static IntPtr Button(int process, string name)
    {
        return Children(process).Find(window => Kind(window) == "Button" && Text(window) == name && IsWindowVisible(window) && IsWindowEnabled(window));
    }
    public static string Texts(int process)
    {
        var texts = new List<string>();
        foreach (IntPtr window in Children(process)) { if (IsWindowVisible(window) && Text(window) != "") { texts.Add("'" + Text(window) + "'" + (IsWindowEnabled(window) ? "" : " (grey)")); } }
        return string.Join(" ", texts);
    }
    /** With the mouse, and only if the button is what lies there. */
    public static bool Press(IntPtr button)
    {
        IntPtr top = GetAncestor(button, 2);
        SetWindowPos(top, new IntPtr(-1), 0, 0, 0, 0, 0x13); // In front of the console, without the focus.
        Rect rect;
        GetWindowRect(button, out rect);
        var middle = new Point { X = (rect.Left + rect.Right) / 2, Y = (rect.Top + rect.Bottom) / 2 };
        SetCursorPos(middle.X, middle.Y);
        System.Threading.Thread.Sleep(100);
        if (WindowFromPoint(middle) != button) { return false; }
        mouse_event(2, 0, 0, 0, UIntPtr.Zero);
        System.Threading.Thread.Sleep(60);
        mouse_event(4, 0, 0, 0, UIntPtr.Zero);
        return true;
    }
}
'@
function Test-Button([int]$process, [string]$name) { [Hand]::Button($process, $name) -ne [IntPtr]::Zero }
# The button appears when the installer has got there.
function Push([int]$process, [string]$name, [int]$seconds = 60) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt $seconds) {
        $button = [Hand]::Button($process, $name)
        if ($button -ne [IntPtr]::Zero -and [Hand]::Press($button)) {
            if (Wait-Until { [Hand]::Button($process, $name) -ne $button } 4) { return }
            "note '$name' is pressed once more"
        }
        Start-Sleep -Milliseconds 100
    }
    Save-Picture "no $name"
    throw "There is no button '$name', or it does nothing. There are: $([Hand]::Texts($process))"
}

# ------------------------------------------------------------------------------------------------------------- what a user would do

function Get-Hub { Get-Process comms-hub -ErrorAction SilentlyContinue | Select-Object -First 1 }
# "Keep running when closed" is off in the settings below, so closing the window is "Quit".
function Stop-Hub {
    $hub = Get-Hub
    if (-not $hub) { return }
    $null = $hub.CloseMainWindow()
    if (-not $hub.WaitForExit(20000)) { "note it had to be killed"; $hub.Kill($true) }
}
function Get-Visits { @((Read-Shared "$work\page.txt") -split "`n" | Where-Object { $_.Trim() } | ForEach-Object Trim) }

# From the first page to "Finish", which starts the program. With $isRunning a running program is in the way first.
function Install-ByHand([string]$setup, [string]$picture, [switch]$isRunning) {
    $before = @(Get-Visits).Count
    $p = Start-Process $setup -PassThru
    $null = $p.Handle
    Push $p.Id 'Install'
    if ($isRunning) {
        $asks = Wait-Until { Test-Button $p.Id 'Retry' } 30
        Say $asks 'it says that the program is still running'
        Save-Picture "$picture, still running"
        Stop-Hub
        Push $p.Id 'Retry'
    }
    $null = Wait-Until { Test-Button $p.Id 'Finish' } 180
    Save-Picture "$picture, finished"
    Push $p.Id 'Finish'
    Say ($p.WaitForExit(60000) -and $p.ExitCode -eq 0) "the installer ends with 0 and not $(if ($p.HasExited) { $p.ExitCode })"
    Say (Wait-Until { @(Get-Visits).Count -gt $before } 60) 'the program starts by itself and shows its page'
    Start-Sleep 3
    Save-Picture "$picture, the program"
}
function Test-Program([string]$library, [string]$visit) {
    $from = @((Get-Hub).Modules | Where-Object { $_.FileName -like "$root\*" } | ForEach-Object { $_.FileName.Substring($root.Length + 1) })
    Say ($from -contains $library) "it runs from $library, and not only from: $(($from | Select-Object -First 4) -join ' ')"
    $last = @(Get-Visits)[-1]
    Say ($last -like "$visit,*") "the page finds it $visit, and says: $last"
    $config = Get-Content "$settings\hub-config.json" -Raw | ConvertFrom-Json
    $page = $config.services | Where-Object id -eq 'main'
    # What is as usual is not written down.
    Say ($page.enabled -ne $false -and $page.name -eq 'Practice' -and -not $config.settings.closeToTray) 'its settings are the same'
}
# The folder with the program itself. The starter beside it reads this file.
function Get-Current { ((Read-Shared "$root\state.txt") -split "`n" | Where-Object { $_ -like 'current *' }) -replace 'current ', '' }
function Get-Files { @(Get-ChildItem $root -Recurse -File | ForEach-Object { $_.FullName.Substring($root.Length + 1) }) }

New-Item $work, $settings -ItemType Directory -Force | Out-Null
$services = @('gmail', 'calendar', 'tasks', 'discord', 'messenger', 'slack', 'teams' | ForEach-Object { @{ id = $_; enabled = $false } })
$services += @{ id = 'main'; name = 'Practice'; url = "http://127.0.0.1:$port/page"; icon = 'builtin:globe'; enabled = $true }
$config = @{ version = 1; services = $services; settings = @{ activeServiceId = 'main'; closeToTray = $false } }
[IO.File]::WriteAllText("$settings\hub-config.json", ($config | ConvertTo-Json -Depth 5))

# The machine comes with its virus scanner switched off. On the PCs of users it is on.
try {
    Set-MpPreference -DisableRealtimeMonitoring $false
    Remove-MpPreference -ExclusionPath 'C:\', 'D:\'
    Start-Sleep 5
    "note virus scanner on: $((Get-MpComputerStatus).RealTimeProtectionEnabled)"
} catch { "note virus scanner: not known, $_" }

$server = Start-Process python '-u', 'tests/windows/signin_page.py', $port -PassThru `
    -RedirectStandardOutput "$work\page.txt" -RedirectStandardError "$work\page-errors.txt"
try {
    '==== the older one, on a PC that has none'
    Install-ByHand $Older 'older'
    $old = Get-Files
    "note it has put $($old.Count) files: $(($old | Select-Object -First 12) -join ' ')"
    $library = if ($old -contains 'Qt6Core.dll') { 'Qt6Core.dll' } else { '2.0.0\comms-hub.dll' }
    Test-Program $library 'not signed in'
    Stop-Hub
    Start-Process $shortcut
    $null = Wait-Until { @(Get-Visits).Count -ge 2 } 60
    Test-Program $library 'signed in'

    '==== the newer one over it, while it runs'
    Install-ByHand $Newer 'newer' -isRunning
    $new = Get-Files
    $folder = Get-Current
    "note state: $((Read-Shared "$root\state.txt").Trim() -replace "`n", '; ')"
    Test-Program "$folder\comms-hub.dll" 'signed in'
    $left = @($old | Where-Object { $_ -notin 'comms-hub.exe', 'uninstall.exe', 'state.txt', 'state.lock' -and $new -contains $_ -and $_ -notlike '2.0.0*' })
    Say (-not $left) "nothing is left of the older one: $($left -join ' ')"
    $loose = @(Get-ChildItem $root | ForEach-Object Name)
    "note beside each other: $($loose -join ' ')"

    '==== started again by the shortcut, as the next day'
    Stop-Hub
    $before = @(Get-Visits).Count
    Start-Process $shortcut
    Say (Wait-Until { @(Get-Visits).Count -gt $before } 60) 'it starts'
    Test-Program "$folder\comms-hub.dll" 'signed in'

    '==== the same one once more: every build that is tried by hand has the same number'
    Install-ByHand $Newer 'again' -isRunning
    $second = Get-Current
    Say ($second -ne $folder) "it has a folder of its own: $second"
    Test-Program "$second\comms-hub.dll" 'signed in'

    '==== back to the older one'
    Install-ByHand $Older 'back' -isRunning
    # An early build knows nothing of folders and puts its files where it always did.
    $back = if ($library -eq 'Qt6Core.dll') { $library } else { "$(Get-Current)\comms-hub.dll" }
    Say ($back -notlike "$second\*") "it has not kept the newer one: $back"
    Test-Program $back 'signed in'

    '==== and the newer one again'
    Install-ByHand $Newer 'newer again' -isRunning
    $third = Get-Current
    Test-Program "$third\comms-hub.dll" 'signed in'
    Stop-Hub

    '==== removed'
    Start-Process "$root\uninstall.exe"
    # It goes on from a copy of itself, so that it can delete itself.
    function Find-Uninstaller { Get-Process | Where-Object { $_.Path -like "$env:TEMP\*" -and $_.MainWindowTitle -like '*Comms Hub*' } | Select-Object -First 1 }
    $null = Wait-Until { Find-Uninstaller } 30
    $un = Find-Uninstaller
    if (-not $un) { throw "The uninstaller is not there. There are: $((Get-Process | Where-Object MainWindowTitle | ForEach-Object { "$($_.Path) '$($_.MainWindowTitle)'" }) -join ', ')" }
    Push $un.Id 'Uninstall'
    $null = Wait-Until { Test-Button $un.Id 'Close' } 60
    Save-Picture 'removed'
    Push $un.Id 'Close'
    $gone = Wait-Until { -not (Test-Path $root) } 30
    Say $gone "its folder is gone$(if (-not $gone) { ': ' + ((Get-Files | Select-Object -First 12) -join ' ') })"
    Say (-not (Test-Path $shortcut) -and -not (Test-Path $uninstallKey)) 'and the shortcut, and what Windows knows of it'
    Say (Test-Path "$settings\hub-config.json") 'the settings and sign-ins stay'
} catch {
    $script:wrong++
    "WRONG it ends here: $_ $($_.InvocationInfo.PositionMessage)"
} finally {
    Stop-Hub
    if (-not $server.HasExited) { $server.Kill($true) }
}
Read-Shared "$work\page-errors.txt"
"$script:wrong wrong"
$i = 0
foreach ($picture in $script:pictures) {
    $i++
    "BEGIN PICTURE $i (JPEG, base64) $($picture.Name)"
    $picture.Text
    "END PICTURE"
}
exit $script:wrong
