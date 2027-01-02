# For the build machine only: says which WebView2 runtime is there, and installs Microsoft's if there is none.
# The program itself never installs anything; without the runtime it says so.
#
# With -Newest it also brings an older one up to date, and says which version there was before and which there is now. A user's PC does that by
# itself, within days. On GitHub's machines nobody does: whoever makes them has switched Edge's updater off, and they can be a whole version
# behind, with the faults of a new Edge in none of our logs. If it does not work, that is a warning, and the older one is used.
param([switch]$Newest)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
function Get-Runtime {
    foreach ($root in 'HKLM:\SOFTWARE\WOW6432Node', 'HKLM:\SOFTWARE', 'HKCU:\SOFTWARE') {
        $key = "$root\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}"
        $version = (Get-ItemProperty $key -Name pv -ErrorAction SilentlyContinue).pv
        if ($version -and $version -ne '0.0.0.0') { return $version }
    }
}
# Returns the exit code.
function Install-Runtime($Link, $File, $Seconds) {
    $setup = Join-Path ([IO.Path]::GetTempPath()) $File
    # The second limit is for a download that stands still: it may not cost the whole step.
    Invoke-WebRequest "https://go.microsoft.com/fwlink/p/?LinkId=$Link" -OutFile $setup -TimeoutSec $Seconds -OperationTimeoutSeconds 30
    $signature = Get-AuthenticodeSignature $setup
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') { throw "Not signed by Microsoft: $($signature.Status)" }
    $run = Start-Process $setup '/silent /install' -PassThru
    $null = $run.Handle # Without this the exit code stays empty.
    if (-not $run.WaitForExit($Seconds * 1000)) {
        $run.Kill($true)
        throw 'The installation of the WebView2 runtime does not end'
    }
    return $run.ExitCode
}
$found = Get-Runtime
if (-not $found) {
    $code = Install-Runtime 2124703 'MicrosoftEdgeWebview2Setup.exe' 300
    $found = Get-Runtime
    if (-not $found) { throw "No WebView2 runtime after its installation (code $code)" }
} elseif ($Newest) {
    "WebView2 runtime before: $found"
    # Both installers work through Edge's updater, and GitHub's machines have it under another name, so that it never runs.
    $updater = "${env:ProgramFiles(x86)}\Microsoft\EdgeUpdate\MicrosoftEdgeUpdate.exe"
    $hidden = "${env:ProgramFiles(x86)}\Microsoft\EdgeUpdate\Disabled_MicrosoftEdgeUpdate.exe"
    if ((Test-Path $hidden) -and -not (Test-Path $updater)) { Copy-Item $hidden $updater -ErrorAction Continue }
    # Microsoft's documentation says of neither installer what it does where an older runtime is. The large one, with all of the runtime in it, is
    # what winget updates with, so it comes first. The small one asks Microsoft's server what to fetch. For winget these two codes are no failures
    # either.
    $good = 0, -2147219416, -2147219187
    $isDone = $false
    $clock = [Diagnostics.Stopwatch]::StartNew() # Together they have about two minutes.
    foreach ($one in @(2124701, 'MicrosoftEdgeWebView2RuntimeInstallerX64.exe'), @(2124703, 'MicrosoftEdgeWebview2Setup.exe')) {
        try {
            $code = Install-Runtime $one[0] $one[1] ([Math]::Max(30, 130 - [int]$clock.Elapsed.TotalSeconds))
            if ($code -in $good) { $isDone = $true }
            $said = "code $code"
        } catch { $said = "$_" }
        "$($one[1]): $said, after $([int]$clock.Elapsed.TotalSeconds) s"
        if ((Get-Runtime) -ne $found) { break } # Only that. One that is content may have left the older one as it was.
    }
    $before = $found
    $found = Get-Runtime
    if (-not $found) { throw 'No WebView2 runtime any more' }
    if ($found -eq $before) {
        if ($isDone) { 'The installers are content, and the version is the same: there is nothing newer, or they left the older one' }
        else { "::warning title=WebView2 runtime::It could not be updated, so this run has $found, which may be older than what users have" }
    }
    # The updater is not to fetch anything in the middle of a test, so it gets that other name again.
    try {
        Get-Process 'MicrosoftEdgeUpdate*' | Stop-Process -Force -ErrorAction SilentlyContinue
        if (Test-Path $updater) { Move-Item $updater $hidden -Force }
    } catch { "Edge's updater stays on: $_" }
}
"WebView2 runtime $found"
