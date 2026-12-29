# For the build machine only: says where the program has crashed. From `keep` on Windows writes a dump of every crash, `show` prints
# their stacks, and `again` runs the program in the debugger if it has crashed without a dump. The names inside Edge's and Microsoft's
# own libraries come from Microsoft's public symbols.
param([Parameter(Mandatory)][ValidateSet('keep', 'show', 'again')][string]$Do, [string]$Program = 'build/comms-hub.exe', [string]$Arguments = '--self-test')
$folder = Join-Path $env:RUNNER_TEMP 'crashes'
if ($Do -eq 'keep') {
    New-Item $folder -ItemType Directory -Force | Out-Null
    $key = "HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\$(Split-Path $Program -Leaf)"
    New-Item $key -Force | Out-Null
    Set-ItemProperty $key DumpFolder $folder -Type ExpandString
    Set-ItemProperty $key DumpType 1 -Type DWord # Small: stacks and modules, and nothing of the pages.
    Set-ItemProperty $key DumpCount 5 -Type DWord
    exit 0
}
$cdb = @(Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\cdb.exe" -ErrorAction SilentlyContinue)[0]
if (-not $cdb) { 'There is no debugger here to read a crash.'; exit 0 }
$symbols = "$pwd\build;srv*$folder\symbols*https://msdl.microsoft.com/download/symbols"
$stacks = '!sym noisy; .reload /f EmbeddedBrowserWebView.dll; !sym quiet; .lines -e; .ecxr; kn 70; .echo ---- all threads; ~*kn 25; q'
$noise = '^(NatVis|Loading unloaded|ModLoad|\.+$|\*\*\*|\s*$)'
# Edge's library is quicker than Windows: it catches a crash of the whole program and keeps the dump with the pages' profiles.
$dumps = @(Get-ChildItem $folder, $env:TEMP -Recurse -Filter *.dmp -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 3)
"$($dumps.Count) dumps"
foreach ($dump in $dumps) {
    "==== $($dump.FullName)"
    & $cdb -z $dump.FullName -y $symbols -c $stacks 2>&1 | Where-Object { $_ -notmatch $noise } | Select-Object -First 400
}
if ($Do -eq 'again' -and -not $dumps) {
    '==== once more, in the debugger'
    $env:_NO_DEBUG_HEAP = 1
    & $cdb -y $symbols -c "g; $stacks" $Program (-split $Arguments) 2>&1 | Where-Object { $_ -notmatch $noise } | Select-Object -First 500
}
exit 0
