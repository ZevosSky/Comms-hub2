# For the build machine only: whole updates of the installed program, and everything that goes wrong in between. It installs Comms Hub
# for this user, starts and kills it, and removes it again.
#   update.ps1 <stage folder> <broken_update.dll> <source folder> <makensis.exe>
# The program in the stage folder is a test build that says it is 90.0.1 (COMMSHUB_UPDATE_TEST, see src/update/Module.cmake), and asks
# tests/update/server.py on this PC in the place of GitHub. The other versions are the same program under another number.
#
# Lines begin with "right" or "WRONG", with "time" for what was measured, and with "note" for what is only told. The exit code says how
# many are wrong. No machine can say whether a pin in the taskbar outlives an update, and what SmartScreen tells somebody who has
# fetched the installer with a browser.
param(
    [Parameter(Mandatory)][string]$Stage, [Parameter(Mandatory)][string]$Broken,
    [Parameter(Mandatory)][string]$Source, [Parameter(Mandatory)][string]$Makensis)
$ErrorActionPreference = 'Stop'
if (-not $env:GITHUB_ACTIONS) { throw 'Only for the build machine: it changes the installed Comms Hub and its settings.' }
$first = '90.0.1'
$root = "$env:LOCALAPPDATA\Programs\Comms Hub Native"
$settings = "$env:LOCALAPPDATA\Comms Hub Native"
$setupName = 'Comms-Hub-Native-Setup.exe'
$work = "$env:RUNNER_TEMP\update"
$releases = "$work\releases"
$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\CommsHubNative'
$lookMs = 15000 # Until the first look for an update, see HubApp.h.
$script:wrong = 0
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing, System.Windows.Forms
$env:PATH += ";$env:ProgramFiles\Git\usr\bin" # For openssl, if there is no other.

# ------------------------------------------------------------------------------------------------------------------- what is there

# As a program reads it that does not want to be in the way: the state is replaced as a whole while somebody reads it.
function Read-Shared([string]$path) {
    try {
        $file = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite, Delete')
        try { return [IO.StreamReader]::new($file).ReadToEnd() } finally { $file.Dispose() }
    } catch { return '' }
}
function Get-State { (Read-Shared "$root\state.txt").Trim() -replace "`n", '; ' }
function Test-State([string]$line) { ((Get-State) -split '; ') -contains $line }
function Say([bool]$good, [string]$what) {
    if ($good) { "right $what"; return }
    $script:wrong++
    "WRONG $what"
    "      state: $(Get-State)"
}
function Wait-Until([scriptblock]$what, [int]$seconds) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt $seconds) { if (& $what) { return $true }; Start-Sleep -Milliseconds 100 }
    return $false
}
function Get-Hub { Get-Process comms-hub -ErrorAction SilentlyContinue | Select-Object -First 1 }
# The folder that the running program has come from, or nothing.
function Get-Running {
    try { foreach ($module in (Get-Hub).Modules) { if ($module.FileName -match '\\([0-9._]+)\\comms-hub\.dll$') { return $Matches[1] } } } catch { }
    return ''
}
function Get-Answer {
    $out = "$work\answer.txt"
    $p = Start-Process "$root\comms-hub.exe" '--version' -PassThru -RedirectStandardOutput $out
    $null = $p.Handle
    if (-not $p.WaitForExit(30000)) { $p.Kill($true); return 'no answer' }
    return "$($p.ExitCode) $(Read-Shared $out)".Trim()
}
function Test-Answers([hashtable]$answers) {
    $whole = '0 Comms Hub 90.0.3 TEST UPDATES', '0 Comms Hub 90.0.7 TEST UPDATES'
    Say (-not ($answers.Keys | Where-Object { $_ -notin $whole })) 'each time a whole version answers'
    foreach ($answer in $answers.Keys) { "note $($answers[$answer]) times: $answer" }
}
function Get-Log { Read-Shared "$work\server.txt" }
function Get-Fetched { ([regex]::Matches((Get-Log), 'GET /files/')).Count }
function Find-Named([string]$name) {
    $hub = Get-Hub
    if (-not $hub) { return $null }
    $all = [Windows.Automation.AutomationElement]
    $ofHub = [Windows.Automation.PropertyCondition]::new($all::ProcessIdProperty, $hub.Id)
    $named = [Windows.Automation.PropertyCondition]::new($all::NameProperty, $name)
    foreach ($window in $all::RootElement.FindAll('Children', $ofHub)) {
        $found = $window.FindFirst('Descendants', $named)
        if ($found) { return $found }
    }
    return $null
}
function Get-Names {
    $all = [Windows.Automation.AutomationElement]
    $ofHub = [Windows.Automation.PropertyCondition]::new($all::ProcessIdProperty, (Get-Hub).Id)
    $names = foreach ($window in $all::RootElement.FindAll('Children', $ofHub)) {
        foreach ($one in $window.FindAll('Descendants', [Windows.Automation.Condition]::TrueCondition)) { if ($one.Current.Name) { "'$($one.Current.Name)'" } }
    }
    return ($names | Select-Object -Unique -First 80) -join ' '
}
function Save-Picture([string]$name) {
    $size = [Windows.Forms.Screen]::PrimaryScreen.Bounds
    $picture = [Drawing.Bitmap]::new($size.Width, $size.Height)
    $graphics = [Drawing.Graphics]::FromImage($picture)
    try { $graphics.CopyFromScreen(0, 0, 0, 0, $picture.Size); $picture.Save("$work\pictures\$name.png") } catch { "note no picture $name`: $_" }
    $graphics.Dispose(); $picture.Dispose()
}

# --------------------------------------------------------------------------------------------------------------- what GitHub would do

function New-Files([string]$version, [scriptblock]$change) {
    $folder = "$work\stages\$version"
    Copy-Item $Stage $folder -Recurse
    if ($change) { & $change $folder }
    $latin = [Text.Encoding]::Latin1
    $text = $latin.GetString([IO.File]::ReadAllBytes("$folder\comms-hub.dll"))
    [IO.File]::WriteAllBytes("$folder\comms-hub.dll", $latin.GetBytes($text.Replace("$first`0", "$version`0")))
    $lines = Get-ChildItem $folder -Recurse -File | Where-Object Name -ne 'files.txt' | ForEach-Object {
        "$((Get-FileHash $_.FullName).Hash.ToLower()) $([IO.Path]::GetRelativePath($folder, $_.FullName).Replace('\', '/'))`n"
    }
    [IO.File]::WriteAllText("$folder\files.txt", -join $lines)
    return $folder
}
function New-Release([string]$version, [scriptblock]$change = $null, [string]$proofOf = $version) {
    $folder = New-Files $version $change
    $out = "$releases\$version"
    New-Item $out -ItemType Directory | Out-Null
    & $Makensis /V2 "/DVERSION=$version" "/DSTAGE=$folder" "/DOUT=$out\$setupName" packaging/windows/installer.nsi | Out-Host
    if ($LASTEXITCODE) { throw "makensis: $LASTEXITCODE" }
    $proof = & python tests/update/make_proof.py prove $Source $proofOf "$out\$setupName"
    if ($LASTEXITCODE) { throw "make_proof.py: $LASTEXITCODE" }
    [IO.File]::WriteAllText("$out\proof.json", ($proof -join "`n"))
}
function Publish([string]$version) {
    [IO.File]::WriteAllText("$releases\release.new", "$version`n")
    [IO.File]::Move("$releases\release.new", "$releases\release.txt", $true)
}

# -------------------------------------------------------------------------------------------------------------- what a user would do

function Start-Hub { Start-Process "$root\comms-hub.exe" }
# "Keep running when closed" is off in the settings below, so closing the window is "Quit".
function Stop-Hub {
    $hub = Get-Hub
    if (-not $hub) { return }
    $null = $hub.CloseMainWindow()
    if (-not $hub.WaitForExit(20000)) { "note it had to be killed"; $hub.Kill($true) }
}
function Invoke-Setup([string]$version) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process "$releases\$version\$setupName" '/S' -PassThru
    $null = $p.Handle
    if (-not $p.WaitForExit(300000)) { $p.Kill($true); return @{ Code = -1; Seconds = 300 } }
    return @{ Code = $p.ExitCode; Seconds = [math]::Round($watch.Elapsed.TotalSeconds, 1) }
}
# The installer never writes over a whole version, and stops at the ninth of the same number. Killed this often, it would get there.
function Remove-Copies([string]$version) {
    foreach ($name in @($version) + (2..9 | ForEach-Object { "${version}_$_" })) {
        if (Test-Path "$root\$name") { Remove-Item "$root\$name" -Recurse -Force -ErrorAction SilentlyContinue }
    }
}
# An installer goes on when the program that has started it is killed. Then it is its version that counts, after all.
function Wait-Setup { $null = Wait-Until { -not (Get-Process ([IO.Path]::GetFileNameWithoutExtension($setupName)) -ErrorAction SilentlyContinue) } 60 }
function Wait-Prepared([string]$version) { Wait-Until { Test-State "current $version" } 150 }

New-Item "$work\stages", "$work\pictures", $settings -ItemType Directory -Force | Out-Null
Copy-Item $Source $releases -Recurse
$services = @('gmail', 'calendar', 'tasks', 'discord', 'messenger', 'slack', 'teams' | ForEach-Object { @{ id = $_; enabled = $false } })
$port = ((Get-Content "$Source\source.txt")[1] -split ':')[-1]
$services += @{ id = 'main'; name = 'Page'; url = "http://127.0.0.1:$port/page"; icon = 'builtin:globe'; enabled = $true }
$config = @{ version = 1; services = $services; settings = @{ activeServiceId = 'main'; closeToTray = $false } }
[IO.File]::WriteAllText("$settings\hub-config.json", ($config | ConvertTo-Json -Depth 5))

# The machine comes with its virus scanner switched off. On the PCs of users it is on.
try {
    Set-MpPreference -DisableRealtimeMonitoring $false
    Remove-MpPreference -ExclusionPath 'C:\', 'D:\'
    Start-Sleep 5
    "note virus scanner on: $((Get-MpComputerStatus).RealTimeProtectionEnabled)"
} catch { "note virus scanner: not known, $_" }

$server = Start-Process python '-u', 'tests/update/server.py', "`"$releases`"" -PassThru `
    -RedirectStandardOutput "$work\server.txt" -RedirectStandardError "$work\server-errors.txt"
try {
    New-Release $first
    New-Release '90.0.2'
    New-Release '90.0.3'
    New-Release '90.0.4' { param($folder) Copy-Item $Broken "$folder\comms-hub.dll" -Force }
    New-Release '90.0.5' { param($folder) Remove-Item "$folder\Qt6Svg.dll" }
    New-Release '90.0.6' $null '90.0.9'
    New-Release '90.0.7'

    '==== the first installation'
    $setup = Invoke-Setup $first
    "time installing: $($setup.Seconds) s"
    Say ($setup.Code -eq 0 -and (Test-State "current $first")) "the installer ends with 0 and not $($setup.Code)"
    Say ((Get-Answer) -eq "0 Comms Hub $first TEST UPDATES") "the program answers: $(Get-Answer)"
    Say ((Get-ItemProperty $uninstallKey).DisplayVersion -eq $first) 'Windows knows the version'
    Say (Test-Path "$([Environment]::GetFolderPath('Programs'))\Comms Hub Native.lnk") 'there is a shortcut'

    '==== by itself, and "Restart now"'
    Publish '90.0.2'
    Start-Hub
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $held = $null
    $null = Wait-Until {
        $p = Get-Process ([IO.Path]::GetFileNameWithoutExtension($setupName)) -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($p -and $p.Path -and $null -eq $script:held) {
            $script:held = ''
            try { [IO.File]::Open($p.Path, 'Open', 'Write', 'ReadWrite, Delete').Dispose(); $script:held += 'written ' } catch { }
            try { Rename-Item $p.Path 'other.exe'; $script:held += 'renamed ' } catch { }
            try { Rename-Item (Split-Path $p.Path) 'other'; $script:held += 'its folder renamed ' } catch { }
        }
        Test-State 'current 90.0.2'
    } 150
    "time from the first look to a version that is ready: $([math]::Round($watch.Elapsed.TotalSeconds - $lookMs / 1000, 1)) s"
    Say (Test-State 'current 90.0.2') 'the new version is there'
    if ($null -eq $script:held) { 'note the installer was too quick to see whether others can change it' }
    else { Say ($script:held -eq '') "while it installs, nobody can change the installer. Done: '$($script:held)'" }
    Say ((Get-Running) -eq $first) 'the old one runs on'
    $before = (Get-Hub).Id
    $button = $null
    $null = Wait-Until { $script:button = Find-Named 'Restart now'; $script:button } 20
    Save-Picture 'ready'
    if ($script:button) {
        $watch.Restart()
        $script:button.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
    } else { Say $false 'there is a button "Restart now"'; Stop-Hub; Start-Hub }
    Say (Wait-Until { (Get-Running) -eq '90.0.2' -and (Get-Hub).Id -ne $before } 40) 'the new version runs'
    Say (Wait-Until { $hub = Get-Hub; $hub -and $hub.MainWindowHandle -ne 0 } 20) 'with its window, as before'
    "time from the click to the window: $([math]::Round($watch.Elapsed.TotalSeconds, 1)) s"
    Say ((Get-Hub).Path -eq "$root\comms-hub.exe") 'and from the same file as ever: the one that Windows remembers'
    $isSaid = [bool](Wait-Until { Find-Named 'Comms Hub is now 90.0.2.' } 15)
    Say $isSaid 'it says which one it is'
    if (-not $isSaid) { "note what the window has: $(Get-Names)" }
    Save-Picture 'now'
    Say (Wait-Until { -not ((Get-State) -match 'tries') } 60) 'after half a minute it counts as one that works'

    '==== without a click'
    Stop-Hub
    Publish '90.0.3'
    Start-Hub
    Say (Wait-Prepared '90.0.3') 'the new version is there'
    Stop-Hub
    Start-Hub
    Say (Wait-Until { (Get-Running) -eq '90.0.3' } 30) 'the next start is the new version'
    Say (Wait-Until { -not ((Get-State) -match 'tries') } 60) 'and it counts as one that works'
    Stop-Hub

    '==== one that ends at every start'
    Publish '90.0.4'
    Start-Hub
    Say (Wait-Prepared '90.0.4') 'it is there, because it does answer'
    Stop-Hub
    # Nobody can replace the state now, as with a full disk. A try that is not counted could go wrong for ever.
    $inUse = [IO.File]::Open("$root\state.txt", 'Open', 'Read', 'Read')
    try {
        Start-Hub
        Say (Wait-Until { (Get-Running) -eq '90.0.3' } 30) 'a start that cannot be counted is the old version'
        Stop-Hub
    } finally { $inUse.Dispose() }
    Say (Test-State 'tries 0') 'and does not count'
    foreach ($attempt in 1, 2) {
        $p = Start-Process "$root\comms-hub.exe" -PassThru
        $null = $p.Handle
        Say ($p.WaitForExit(20000) -and $p.ExitCode -eq 3 -and (Test-State "tries $attempt")) "start $attempt ends by itself, and that is counted"
    }
    Start-Hub
    Say (Wait-Until { (Get-Running) -eq '90.0.3' } 30) 'the third start is the old version'
    Say ((Test-State 'failed 90.0.4') -and (Test-State 'current 90.0.3')) 'the new one is marked'
    Save-Picture 'went-back'
    $fetched = Get-Fetched
    Start-Sleep 25
    Say ((Get-Fetched) -eq $fetched) 'and is not fetched again'

    '==== one that Windows cannot load'
    Stop-Hub
    Publish '90.0.5'
    Start-Hub
    Say (Wait-Until { Test-State 'failed 90.0.5' } 150) 'the installer has tried it and marked it'
    Say ((Test-State 'current 90.0.3') -and (Get-Running) -eq '90.0.3') 'the old one runs on'
    Stop-Hub

    '==== a real proof that belongs to another version'
    $fetched = Get-Fetched
    Publish '90.0.6'
    Start-Hub
    Say (Wait-Until { (Get-Fetched) -gt $fetched } 40) 'the proof is fetched'
    Start-Sleep 10
    Say ((Get-Fetched) -eq $fetched + 1 -and -not (Test-Path "$root\90.0.6")) 'and nothing else'
    Stop-Hub

    '==== killed in the last step, at 40 moments'
    $good = Read-Shared "$root\state.txt"
    $folder = "$root\90.0.7"
    Copy-Item "$work\stages\90.0.7" $folder -Recurse
    $watch.Restart()
    Start-Process "$folder\comms-hub.exe" '--take' -Wait
    $whole = $watch.Elapsed.TotalMilliseconds
    "time for looking at every file and asking the new version: $([math]::Round($whole)) ms"
    Say (Test-State 'current 90.0.7') 'left alone, it makes the version count'
    $answers = @{}
    foreach ($step in 0..39) {
        [IO.File]::WriteAllText("$root\state.txt", $good)
        $p = Start-Process "$folder\comms-hub.exe" '--take' -PassThru
        Start-Sleep -Milliseconds ($whole * $step / 36)
        if (-not $p.HasExited) { $p.Kill() }
        $p.WaitForExit()
        $answer = Get-Answer
        $answers[$answer] = 1 + $answers[$answer]
    }
    Test-Answers $answers

    '==== the installer killed 40 times'
    [IO.File]::WriteAllText("$root\state.txt", $good)
    $answers = @{}
    foreach ($step in 1..40) {
        if ($step % 4 -eq 1) { Remove-Copies '90.0.7' }     # The others find what the one before has left.
        $p = Start-Process "$releases\90.0.7\$setupName" '/S' -PassThru
        Start-Sleep -Milliseconds (Get-Random -Maximum ([int](1100 * $setup.Seconds)))
        if (-not $p.HasExited) { $p.Kill($true) }
        $p.WaitForExit()
        $answer = Get-Answer
        $answers[$answer] = 1 + $answers[$answer]
        if (Test-State 'current 90.0.7') { [IO.File]::WriteAllText("$root\state.txt", $good) }
    }
    Test-Answers $answers

    '==== the program killed 8 times while it updates itself'
    [IO.File]::WriteAllText("$root\state.txt", $good)
    Publish '90.0.7'
    $answers = @{}
    foreach ($step in 1..8) {
        if ($step % 4 -eq 1) {                              # Nobody takes a version away that counts.
            Wait-Setup
            [IO.File]::WriteAllText("$root\state.txt", $good)
            Remove-Copies '90.0.7'
        }
        Start-Hub
        Start-Sleep -Milliseconds ($lookMs + (Get-Random -Maximum ([int](1500 * $setup.Seconds))))
        Get-Process comms-hub -ErrorAction SilentlyContinue | Stop-Process -Force
        $answer = Get-Answer
        $answers[$answer] = 1 + $answers[$answer]
        if (Test-State 'current 90.0.7') { [IO.File]::WriteAllText("$root\state.txt", $good) }
    }
    Test-Answers $answers
    Wait-Setup
    [IO.File]::WriteAllText("$root\state.txt", $good)
    Remove-Copies '90.0.7'
    $setup = Invoke-Setup '90.0.7'
    Say ($setup.Code -eq 0 -and (Get-Answer) -eq '0 Comms Hub 90.0.7 TEST UPDATES') "after all that the installer still works, code $($setup.Code)"

    '==== an older one, by itself'
    $setup = Invoke-Setup '90.0.2'
    Say ($setup.Code -eq 13 -and (Test-State 'current 90.0.7')) "is refused, code $($setup.Code)"

    '==== removed'
    "note folders: $((Get-ChildItem $root -Directory).Name -join ' ')"
    [IO.File]::WriteAllText("$root\90.0.7\mine.txt", 'of the user')
    Start-Process "$root\uninstall.exe" '/S' -Wait
    Say (Wait-Until { -not (Test-Path $uninstallKey) } 60) 'Windows does not know it any more'
    $left = @(Get-ChildItem $root -Recurse -File -ErrorAction SilentlyContinue | ForEach-Object { [IO.Path]::GetRelativePath($root, $_.FullName) })
    Say ("$left" -eq '90.0.7\mine.txt') "only the user's own file is left: $($left -join ' ')"
    Say (Test-Path "$settings\hub-config.json") 'the settings stay'
} catch {
    Say $false "the test itself: $_ $($_.ScriptStackTrace)"
} finally {
    Get-Process comms-hub -ErrorAction SilentlyContinue | Stop-Process -Force
    $server.Kill()
    if ($script:wrong) { '==== the server has said'; Get-Log }
}
"$($script:wrong) wrong"
exit $script:wrong
