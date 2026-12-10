<#
  .SYNOPSIS
  Begins populating the RADE integration verification report for FreeDV.

  .DESCRIPTION
  Runs the Level 1 software loopback with test/TestFreeDVRadeLoss.ps1 (the same
  test Windows CI runs - see .github/workflows/windows-audio-test.yml), unless
  given -Level1Log, then has test/rade_verification_report.py fill in the RADE
  integration verification template
  (https://github.com/drowe67/radae/blob/dr-tx-bpf/doc/verification/template.md)
  from that run's log. The Python script does the same for
  test/rade_verification_report.sh on Linux and macOS; see it for what the
  report holds. The hardware sections (Level 2 - OTAC, Level 3 - OTC) are left
  as blank template fields for the tester to complete by hand.

  The baseline is the one the Level 1 run used. Without a run, it is computed
  with rade_tx_wav / rade_rx_wav from a rade_c build; those tools are not built
  for Windows, so on Windows pass -BaselineLoss (for example the value emitted
  by the rade-loss-baseline CI job) or point -RadeCToolsDir at a build that has
  them.

  rade_verification_report.py and rade_verification_report.md.in must be next
  to this script.

  .EXAMPLE
  PS> .\RadeVerificationReport.ps1 `
        -RadioToComputerDevice "CABLE Output (VB-Audio Virtual Cable)" `
        -ComputerToRadioDevice "Speakers (VB-Audio Virtual Cable)" `
        -ComputerToSpeakerDevice "Line 1 (Virtual Audio Cable)" `
        -MicrophoneToComputerDevice "Line 1 (Virtual Audio Cable)" `
        -BaselineLoss 0.113 -Tester "AB1CDE"
#>

param (
    [Parameter(Mandatory = $true)] [ValidateNotNullOrEmpty()] [string]
    # The sound device to receive RX audio from (also records FreeDV's TX output).
    $RadioToComputerDevice,

    [Parameter(Mandatory = $true)] [ValidateNotNullOrEmpty()] [string]
    # The sound device to emit decoded audio to.
    $ComputerToSpeakerDevice,

    [Parameter(Mandatory = $true)] [ValidateNotNullOrEmpty()] [string]
    # The sound device to receive analog audio from.
    $MicrophoneToComputerDevice,

    [Parameter(Mandatory = $true)] [ValidateNotNullOrEmpty()] [string]
    # The sound device to emit TX audio to (also replays it into FreeDV's RX input).
    $ComputerToRadioDevice,

    [string]
    # Where to write the report (default: .\rade_verification_report.md).
    $OutputFile = ".\rade_verification_report.md",

    [double]
    # Baseline loss figure. When 0 (default) the script tries to compute it with
    # rade_tx_wav.exe / rade_rx_wav.exe. With -Level1Log, the baseline that run
    # printed is reported instead.
    $BaselineLoss = 0,

    [string]
    # Directory containing rade_tx_wav.exe / rade_rx_wav.exe (from a rade_c build).
    $RadeCToolsDir = "",

    [string]
    # Tester name / callsign for the report.
    $Tester = "",

    [switch]
    # Fill software info + baseline only; do not run the Level 1 loopback.
    $SkipLevel1,

    [string]
    # Parse Level 1 from this existing TestFreeDVRadeLoss.ps1 log instead of
    # running the loopback again.
    $Level1Log = "",

    [string]
    # FreeDV source tree, used for the version / git hash. Defaults to the parent
    # of this script's directory.
    $RepoRoot = "",

    [string]
    # Override the "rade_c repo commit hash" field.
    $RadeCCommit = "",

    [string]
    # Override the "radae repo commit hash" field.
    $RadaeCommit = "",

    [string]
    # Path or filename of the Python interpreter used to run loss.py.
    $PythonBinary = "python.exe")

$ErrorActionPreference = "Stop"

# Native tools report failure via exit code, which this script checks
# explicitly. Don't let PowerShell 7.4+ turn a non-zero native exit into a
# terminating error. On Windows PowerShell 5.1 this simply defines an unused
# variable.
$PSNativeCommandUseErrorActionPreference = $false

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$current   = (Get-Location).Path

if (-not [System.IO.Path]::IsPathRooted($OutputFile)) {
    $OutputFile = Join-Path $current $OutputFile
}

# Python's platform module only knows the Windows version number; the report
# has always named the edition and build too.
try {
    $os = Get-CimInstance Win32_OperatingSystem
    $platform = "$($os.Caption) $($os.Version) (build $($os.BuildNumber)) $env:PROCESSOR_ARCHITECTURE"
} catch {
    $platform = "$([System.Environment]::OSVersion.VersionString) $env:PROCESSOR_ARCHITECTURE"
}

$pyArgs = @(
    (Join-Path $scriptDir "rade_verification_report.py"),
    "-C", $current,
    "-o", $OutputFile,
    "--style", "ps1",
    "--python", $PythonBinary,
    "--platform", $platform)
if ($RepoRoot)      { $pyArgs += @("--repo-root", $RepoRoot) }
if ($BaselineLoss -gt 0) {
    $pyArgs += @("--baseline-loss", $BaselineLoss.ToString([cultureinfo]::InvariantCulture))
}
if ($RadeCToolsDir) { $pyArgs += @("--rade-c-tools-dir", $RadeCToolsDir) }
if ($Tester)        { $pyArgs += @("--tester", $Tester) }
if ($RadeCCommit)   { $pyArgs += @("--rade-c-commit", $RadeCCommit) }
if ($RadaeCommit)   { $pyArgs += @("--radae-commit", $RadaeCommit) }

if ($SkipLevel1) {
    $pyArgs += "--skip-level1"
} elseif ($Level1Log) {
    $pyArgs += @("--level1-log", $Level1Log)
} else {
    Write-Host "Running Level 1 software loopback via test/TestFreeDVRadeLoss.ps1 ..."
    $level1LogFile = Join-Path $current "rade_verification_level1.log"
    $lossArgs = @{
        RadioToComputerDevice      = $RadioToComputerDevice
        ComputerToSpeakerDevice    = $ComputerToSpeakerDevice
        MicrophoneToComputerDevice = $MicrophoneToComputerDevice
        ComputerToRadioDevice      = $ComputerToRadioDevice
        PythonBinary               = $PythonBinary
    }
    if ($BaselineLoss -gt 0) { $lossArgs["BaselineLoss"] = $BaselineLoss }
    if ($RadeCToolsDir)      { $lossArgs["RadeCToolsDir"] = $RadeCToolsDir }

    # Tee every stream to the log as it flows, so a terminating "Test failed"
    # thrown by TestFreeDVRadeLoss.ps1 at the end still leaves its output on disk.
    if (Test-Path $level1LogFile) { Remove-Item $level1LogFile }
    try {
        & (Join-Path $scriptDir "TestFreeDVRadeLoss.ps1") @lossArgs *>&1 | Tee-Object -FilePath $level1LogFile | Out-Null
    } catch {
        ($_ | Out-String) | Add-Content -Path $level1LogFile
    }
    $pyArgs += @("--level1-log", $level1LogFile, "--level1-ran-here")
}

& $PythonBinary @pyArgs
exit $LASTEXITCODE
