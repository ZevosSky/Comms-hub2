# For the build machine only: says where the program has crashed. From `keep` on Windows writes a dump of every crash, `show` prints
# their stacks, and `again` runs the program in the debugger if it has crashed without a dump. The names inside Edge's and Microsoft's
# own libraries come from Microsoft's public symbols. `edge` is for the dumps of Edge's main process that tests/lab/closing_lab.cpp has kept.
param([Parameter(Mandatory)][ValidateSet('keep', 'show', 'again', 'edge')][string]$Do, [string]$Program = 'build/comms-hub.exe', [string]$Arguments = '--self-test')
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
if ($Do -eq 'edge') {
    $dumps = @(Get-ChildItem $folder -Filter 'edge-*.dmp' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime)
    "$($dumps.Count) dumps of Edge"
    if (-not $dumps) { exit 0 }
    # With Edge's own files there is a stack at once, without names. They are in a file so large that the time may be up before it is there.
    $files = @(Get-ChildItem "${env:ProgramFiles(x86)}\Microsoft\EdgeWebView\Application" -Directory -Filter '*.*.*.*' | ForEach-Object FullName) -join ';'
    foreach ($dump in $dumps | Select-Object -Last 4) {
        "==== $($dump.Name), without names"
        & $cdb -z $dump.FullName -y $folder -i $files -c '.ecxr; kn 30; q' 2>&1 | Where-Object { $_ -notmatch $noise } | Select-Object -First 80
    }
    "==== $($dumps[-1].Name), with names"
    & $cdb -z $dumps[-1].FullName -y $symbols -i $files -c '!sym noisy; .reload /f msedge.dll; !sym quiet; .ecxr; kn 40; q' 2>&1 | Where-Object { $_ -notmatch $noise } | Select-Object -First 200
    exit 0
}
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
