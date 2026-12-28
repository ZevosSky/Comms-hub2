# For the build machine only: says where the program has crashed. From `keep` on Windows writes a dump of every crash, and `show`
# prints their stacks. The names inside Edge's and Microsoft's own libraries come from Microsoft's public symbols.
param([Parameter(Mandatory)][ValidateSet('keep', 'show')][string]$Do, [string]$Program = 'comms-hub.exe')
$folder = Join-Path $env:RUNNER_TEMP 'crashes'
if ($Do -eq 'keep') {
    New-Item $folder -ItemType Directory -Force | Out-Null
    $key = "HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\$Program"
    New-Item $key -Force | Out-Null
    Set-ItemProperty $key DumpFolder $folder -Type ExpandString
    Set-ItemProperty $key DumpType 1 -Type DWord # Small: stacks and modules, and nothing of the pages.
    Set-ItemProperty $key DumpCount 5 -Type DWord
    exit 0
}
$dumps = @(Get-ChildItem $folder -Filter *.dmp -ErrorAction SilentlyContinue | Select-Object -First 2)
if (-not $dumps) { 'No crash was kept.'; exit 0 }
$cdb = @(Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\cdb.exe" -ErrorAction SilentlyContinue)[0]
if (-not $cdb) { "$($dumps.Count) crashes, but there is no debugger to read them."; exit 0 }
$symbols = "$pwd\build;srv*$folder\symbols*https://msdl.microsoft.com/download/symbols"
foreach ($dump in $dumps) {
    "==== $($dump.Name)"
    & $cdb -z $dump.FullName -y $symbols -c '.lines -e; .ecxr; kn 70; .echo ---- all threads; ~*kn 25; q' 2>&1 |
        Where-Object { $_ -notmatch '^(NatVis|Loading unloaded|\.+$|\*\*\*)' } | Select-Object -First 400
}
