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
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing, System.Windows.Forms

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

$all = [Windows.Automation.AutomationElement]
function Find-Button([int]$process, [string]$name) {
    $of = [Windows.Automation.PropertyCondition]::new($all::ProcessIdProperty, $process)
    $wanted = [Windows.Automation.AndCondition]::new(
        [Windows.Automation.PropertyCondition]::new($all::NameProperty, $name),
        [Windows.Automation.PropertyCondition]::new($all::IsEnabledProperty, $true),
        [Windows.Automation.PropertyCondition]::new($all::ControlTypeProperty, [Windows.Automation.ControlType]::Button))
    foreach ($window in $all::RootElement.FindAll('Children', $of)) {
        $found = $window.FindFirst('Descendants', $wanted)
        if ($found -and -not $found.Current.IsOffscreen) { return $found }
    }
    return $null
}
function Get-Names([int]$process) {
    $of = [Windows.Automation.PropertyCondition]::new($all::ProcessIdProperty, $process)
    $names = foreach ($window in $all::RootElement.FindAll('Children', $of)) {
        foreach ($one in $window.FindAll('Descendants', [Windows.Automation.Condition]::TrueCondition)) { if ($one.Current.Name) { "'$($one.Current.Name)'" } }
    }
    return ($names | Select-Object -Unique -First 40) -join ' '
}
# The button appears when the installer has got there. Posted and not sent: a button may open a box and not come back until it is closed.
Add-Type -Namespace Hub -Name Native -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr window, uint message, IntPtr w, IntPtr l);
'@
function Push([int]$process, [string]$name, [int]$seconds = 60) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt $seconds) {
        $button = $null
        try { $button = Find-Button $process $name } catch { }
        if ($button) {
            $null = [Hub.Native]::PostMessageW([IntPtr]$button.Current.NativeWindowHandle, 0x00F5, 0, 0) # BM_CLICK
            if (Wait-Until { try { -not (Find-Button $process $name) } catch { $true } } 4) { return } # A window that is not in front may not have heard it.
        }
        Start-Sleep -Milliseconds 100
    }
    $script:wrong++
    "WRONG there is no button '$name'. There are: $(Get-Names $process)"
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
    $before = (Get-Visits).Count
    $p = Start-Process $setup -PassThru
    $null = $p.Handle
    Push $p.Id 'Install'
    if ($isRunning) {
        $asks = Wait-Until { try { Find-Button $p.Id 'Retry' } catch { } } 30
        Say $asks 'it says that the program is still running'
        Save-Picture "$picture, still running"
        Stop-Hub
        Push $p.Id 'Retry'
    }
    Push $p.Id 'Next >' 180
    $null = Wait-Until { try { Find-Button $p.Id 'Finish' } catch { } } 30
    Save-Picture "$picture, finished"
    Push $p.Id 'Finish'
    Say ($p.WaitForExit(60000) -and $p.ExitCode -eq 0) "the installer ends with 0 and not $(if ($p.HasExited) { $p.ExitCode })"
    Say (Wait-Until { (Get-Visits).Count -gt $before } 60) 'the program starts by itself and shows its page'
    Start-Sleep 3
    Save-Picture "$picture, the program"
}
function Test-Program([string]$library, [string]$visit) {
    $from = @((Get-Hub).Modules | Where-Object { $_.FileName -like "$root\*" } | ForEach-Object { $_.FileName.Substring($root.Length + 1) })
    Say ($from -contains $library) "it runs from $library, and not only from: $(($from | Select-Object -First 4) -join ' ')"
    $last = (Get-Visits)[-1]
    Say ($last -like "$visit,*") "the page finds it $visit, and says: $last"
    $config = Get-Content "$settings\hub-config.json" -Raw | ConvertFrom-Json
    $page = $config.services | Where-Object id -eq 'main'
    Say ($page.enabled -and $page.name -eq 'Practice' -and -not $config.settings.closeToTray) 'its settings are the same'
}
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
    $null = Wait-Until { (Get-Visits).Count -ge 2 } 60
    Test-Program $library 'signed in'

    '==== the newer one over it, while it runs'
    Install-ByHand $Newer 'newer' -isRunning
    $new = Get-Files
    $folder = ((Read-Shared "$root\state.txt") -split "`n" | Where-Object { $_ -like 'current *' }) -replace 'current ', ''
    "note state: $((Read-Shared "$root\state.txt").Trim() -replace "`n", '; ')"
    Test-Program "$folder\comms-hub.dll" 'signed in'
    $left = @($old | Where-Object { $_ -notin 'comms-hub.exe', 'uninstall.exe' -and $new -contains $_ -and $_ -notlike '2.0.0*' })
    Say (-not $left) "nothing is left of the older one: $($left -join ' ')"
    $loose = @(Get-ChildItem $root | ForEach-Object Name)
    "note beside each other: $($loose -join ' ')"

    '==== started again by the shortcut, as the next day'
    Stop-Hub
    $before = (Get-Visits).Count
    Start-Process $shortcut
    Say (Wait-Until { (Get-Visits).Count -gt $before } 60) 'it starts'
    Test-Program "$folder\comms-hub.dll" 'signed in'

    '==== the same one once more: every build that is tried by hand has the same number'
    Install-ByHand $Newer 'again' -isRunning
    $second = ((Read-Shared "$root\state.txt") -split "`n" | Where-Object { $_ -like 'current *' }) -replace 'current ', ''
    Say ($second -ne $folder) "it has a folder of its own: $second"
    Test-Program "$second\comms-hub.dll" 'signed in'

    '==== back to the older one'
    Install-ByHand $Older 'back' -isRunning
    Test-Program $library 'signed in'

    '==== and the newer one again'
    Install-ByHand $Newer 'newer again' -isRunning
    $third = ((Read-Shared "$root\state.txt") -split "`n" | Where-Object { $_ -like 'current *' }) -replace 'current ', ''
    Test-Program "$third\comms-hub.dll" 'signed in'
    Stop-Hub

    '==== removed'
    Start-Process "$root\uninstall.exe"
    # It goes on from a copy of itself, so that it can delete itself.
    $null = Wait-Until { Get-Process 'Un_*' -ErrorAction SilentlyContinue } 30
    $un = Get-Process 'Un_*' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($un) { Push $un.Id 'Uninstall'; Push $un.Id 'Close' } else { Say $false 'the uninstaller is there' }
    $gone = Wait-Until { -not (Test-Path $root) } 30
    Say $gone "its folder is gone$(if (-not $gone) { ': ' + ((Get-Files | Select-Object -First 12) -join ' ') })"
    Say (-not (Test-Path $shortcut) -and -not (Test-Path $uninstallKey)) 'and the shortcut, and what Windows knows of it'
    Say (Test-Path "$settings\hub-config.json") 'the settings and sign-ins stay'
} finally {
    Stop-Hub
    if (-not $server.HasExited) { $server.Kill($true) }
    Read-Shared "$work\page-errors.txt"
}
"$script:wrong wrong"
$i = 0
foreach ($picture in $script:pictures) {
    $i++
    "BEGIN PICTURE $i (JPEG, base64) $($picture.Name)"
    $picture.Text
    "END PICTURE"
}
exit $script:wrong
