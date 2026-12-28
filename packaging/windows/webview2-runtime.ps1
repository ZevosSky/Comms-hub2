# For the build machine only: says which WebView2 runtime is there, and installs Microsoft's if there is none.
# The program itself never installs anything; without the runtime it says so.
$ErrorActionPreference = 'Stop'
function Get-Runtime {
    foreach ($root in 'HKLM:\SOFTWARE\WOW6432Node', 'HKLM:\SOFTWARE', 'HKCU:\SOFTWARE') {
        $key = "$root\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}"
        $version = (Get-ItemProperty $key -Name pv -ErrorAction SilentlyContinue).pv
        if ($version -and $version -ne '0.0.0.0') { return $version }
    }
}
$found = Get-Runtime
if (-not $found) {
    $setup = Join-Path ([IO.Path]::GetTempPath()) 'MicrosoftEdgeWebview2Setup.exe'
    Invoke-WebRequest 'https://go.microsoft.com/fwlink/p/?LinkId=2124703' -OutFile $setup
    $signature = Get-AuthenticodeSignature $setup
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') { throw "Not signed by Microsoft: $($signature.Status)" }
    $run = Start-Process $setup '/silent /install' -PassThru
    $null = $run.Handle # Without this the exit code stays empty.
    if (-not $run.WaitForExit(300000)) { throw 'The installation of the WebView2 runtime does not end' }
    $found = Get-Runtime
    if (-not $found) { throw "No WebView2 runtime after its installation (code $($run.ExitCode))" }
}
"WebView2 runtime $found"
