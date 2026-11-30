param(
    [Parameter(Mandatory)]
    [string] $Bootstrapper,

    [Parameter(Mandatory)]
    [string] $VersionProps,

    [string] $PreviousBootstrapper,

    [string] $PreviousVersion
)

$ErrorActionPreference = 'Stop'
if (-not $env:RUNNER_TEMP) { throw 'Run this test on a disposable Windows CI runner.' }
$setup = (Resolve-Path -LiteralPath $Bootstrapper).Path
$properties = [xml](Get-Content -LiteralPath $VersionProps -Raw)
$version = [string]$properties.Project.PropertyGroup.FabulorSemVer
$expectedTitle = "Fabulor Setup $version"
$installFolder = Join-Path $env:ProgramFiles 'Fabulor'
$launcher = Join-Path $installFolder 'fabulor.exe'
$protocolClasses = 'irc', 'ircs', 'Fabulor.Url.Irc', 'Fabulor.Url.IrcSecure'
$expectedCommand = '"{0}" --url="%1"' -f $launcher
$sdkFolder = Join-Path $installFolder 'Runtime\Python*\openai-sdk'
$logFolder = Join-Path $env:RUNNER_TEMP 'fabulor-setup-install-mode-logs'
$uninstallRegistry = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'

function Get-FabulorSetupEntries {
    Get-ChildItem -LiteralPath $uninstallRegistry |
        ForEach-Object { Get-ItemProperty -LiteralPath $_.PSPath } |
        Where-Object { $_.DisplayName -eq 'Fabulor Setup' }
}

function Assert-CleanRunner {
    if ((Test-Path -LiteralPath $installFolder) -or @(Get-FabulorSetupEntries).Count) {
        throw 'The install-mode test requires a disposable runner without Fabulor installed.'
    }
}

function Assert-FabulorHandlers {
    foreach ($class in $protocolClasses) {
        $command = Get-Item -LiteralPath "HKLM:\SOFTWARE\Classes\$class\shell\open\command"
        if ($command.GetValue('') -ne $expectedCommand) {
            throw "Unexpected $class shell handler."
        }
    }
}

function Invoke-FabulorSetup([string] $Name, [string] $Arguments, [string] $Executable = $setup) {
    $log = Join-Path $logFolder "$Name.log"
    $startArguments = "$Arguments /norestart /log " + '"' + $log + '"'
    $process = Start-Process -FilePath $Executable -ArgumentList $startArguments -PassThru
    $windowTitles = [Collections.Generic.HashSet[string]]::new()
    $deadline = [DateTime]::UtcNow.AddMinutes(4)
    do {
        $windows = Get-Process -Name 'Fabulor.BA' -ErrorAction SilentlyContinue |
            Where-Object { $_.MainWindowHandle -ne 0 }
        foreach ($window in $windows) {
            [void]$windowTitles.Add($window.MainWindowTitle)
        }
        if ([DateTime]::UtcNow -gt $deadline) {
            throw "Setup did not exit within four minutes for $Name. See $log."
        }
        Start-Sleep -Milliseconds 125
        $process.Refresh()
    } until ($process.HasExited)

    Write-Host "$Name returned $($process.ExitCode). Setup window titles: $($windowTitles -join ', ')"
    [pscustomobject]@{
        ExitCode = $process.ExitCode
        WindowTitles = $windowTitles
        Log = Get-Content -LiteralPath $log -Raw
    }
}

Assert-CleanRunner
New-Item -Path $logFolder -ItemType Directory -Force | Out-Null

foreach ($mode in @('quiet', 'passive')) {
    $result = Invoke-FabulorSetup -Name "install-$mode" -Arguments "/install /$mode"
    $display = if ($mode -eq 'quiet') { 'None' } else { 'Passive' }
    if ($result.ExitCode -ne 0 -or
        $result.Log -notmatch "display=$display, nonInteractive=True," -or
        $result.Log -notmatch 'Apply complete, result: 0x0,') {
        throw "The /$mode installer did not complete successfully."
    }

    $entries = @(Get-FabulorSetupEntries)
    if ($entries.Count -ne 1 -or $entries[0].DisplayVersion -ne $version -or
        -not (Test-Path -LiteralPath $launcher)) {
        throw "The /$mode installer did not create the expected installation."
    }
    if ($mode -eq 'quiet' -and $result.WindowTitles.Count) {
        throw 'Quiet mode showed a Setup window.'
    }
    if ($mode -eq 'passive' -and -not $result.WindowTitles.Contains($expectedTitle)) {
        throw "Passive mode did not show a window titled '$expectedTitle'."
    }

    $entry = $entries[0]
    foreach ($source in @('standalone', 'cached')) {
        $repairExecutable = if ($source -eq 'cached') { $entry.BundleCachePath } else { $setup }
        # Removing a key file makes Repair prove it performed work on this disposable runner.
        Remove-Item -LiteralPath $launcher
        $repair = Invoke-FabulorSetup -Name "repair-$mode-$source" -Arguments "/repair /$mode" -Executable $repairExecutable
        if ($repair.ExitCode -ne 0 -or ($mode -eq 'quiet' -and $repair.WindowTitles.Count) -or
            $repair.Log -notmatch "action=Repair, display=$display, nonInteractive=True," -or
            $repair.Log -notmatch 'Applying execute package: FabulorMsi, action: Repair,' -or
            $repair.Log -notmatch 'Apply complete, result: 0x0,' -or
            $repair.Log -match 'Handing off Repair|Applying execute package: .*action: Uninstall,') {
            throw "The $source /$mode Repair did not complete in the original Setup process."
        }

        $repairedEntries = @(Get-FabulorSetupEntries)
        if ($repairedEntries.Count -ne 1 -or $repairedEntries[0].PSChildName -ne $entry.PSChildName -or
            -not (Test-Path -LiteralPath $launcher) -or (Test-Path -Path $sdkFolder)) {
            throw "The $source /$mode Repair did not preserve the installation and its default feature selection."
        }

        Assert-FabulorHandlers
    }

    if ($mode -eq 'quiet') {
        # The disposable runner has just verified that both keys belong to Fabulor.
        $ircCommand = 'HKLM:\SOFTWARE\Classes\irc\shell\open\command'
        $ircsCommand = 'HKLM:\SOFTWARE\Classes\ircs\shell\open\command'
        $otherHandler = '"C:\OtherIrcClient\client.exe" "%1"'
        $otherDelegate = '{DB7C1A31-E91E-4EDB-98F9-F94C096B4F26}'
        Set-Item -LiteralPath $ircCommand -Value $otherHandler
        New-ItemProperty -LiteralPath $ircsCommand -Name DelegateExecute -PropertyType String -Value $otherDelegate | Out-Null

        $repair = Invoke-FabulorSetup -Name 'repair-after-shell-handler-change' -Arguments '/repair /quiet'
        if ($repair.ExitCode -ne 0 -or $repair.WindowTitles.Count -or
            $repair.Log -notmatch 'Applying execute package: FabulorMsi, action: Repair,' -or
            (Get-Item -LiteralPath $ircCommand).GetValue('') -ne $otherHandler -or
            (Get-Item -LiteralPath $ircsCommand).GetValue('DelegateExecute') -ne $otherDelegate) {
            throw 'Repair did not preserve the replacement IRC handlers.'
        }
    }

    $removal = Invoke-FabulorSetup -Name "uninstall-after-$mode" -Arguments '/uninstall /quiet'
    if ($removal.ExitCode -ne 0 -or $removal.WindowTitles.Count -or
        $removal.Log -notmatch 'Apply complete, result: 0x0,' -or
        $removal.Log -match 'Launched registered bundle uninstall') {
        throw "Quiet uninstall failed or displayed a window after /$mode install."
    }
    if ($mode -eq 'quiet') {
        if ((Get-Item -LiteralPath $ircCommand).GetValue('') -ne $otherHandler -or
            (Get-Item -LiteralPath $ircsCommand).GetValue('') -ne $expectedCommand -or
            (Get-Item -LiteralPath $ircsCommand).GetValue('DelegateExecute') -ne $otherDelegate) {
            throw 'Uninstall did not preserve the replacement IRC handlers.'
        }
        Clear-Item -LiteralPath $ircCommand
        Remove-ItemProperty -LiteralPath $ircsCommand -Name DelegateExecute
        Clear-Item -LiteralPath $ircsCommand
    }
    Assert-CleanRunner
}

$invalidArguments = '/install /quiet FABULOR_PORTABLE=1 InstallFolder="{0}"' -f $installFolder
$invalid = Invoke-FabulorSetup -Name 'reject-protected-portable-location' -Arguments $invalidArguments
if ($invalid.ExitCode -eq 0 -or $invalid.WindowTitles.Count -or
    $invalid.Log -notmatch 'Portable mode cannot use a protected Windows folder') {
    throw 'Quiet Setup did not reject a protected portable location without showing a window.'
}
Assert-CleanRunner

if ($PreviousBootstrapper -or $PreviousVersion) {
    if (-not $PreviousBootstrapper -or -not $PreviousVersion -or $PreviousVersion -eq $version) {
        throw 'Supply both a previous installer and its distinct version for the upgrade test.'
    }
    $baseline = (Resolve-Path -LiteralPath $PreviousBootstrapper).Path
    $old = Invoke-FabulorSetup -Name "baseline-$PreviousVersion" -Arguments '/install /quiet' -Executable $baseline
    $before = @(Get-FabulorSetupEntries)
    if ($old.ExitCode -ne 0 -or $old.WindowTitles.Count -or $before.Count -ne 1 -or $before[0].DisplayVersion -ne $PreviousVersion) {
        throw 'The previous release did not install quietly with one Setup entry.'
    }

    $upgrade = Invoke-FabulorSetup -Name "upgrade-$PreviousVersion-to-$version" -Arguments '/install /quiet'
    $after = @(Get-FabulorSetupEntries)
    if ($upgrade.ExitCode -ne 0 -or $upgrade.WindowTitles.Count -or
        $upgrade.Log -notmatch 'Apply complete, result: 0x0,' -or
        $after.Count -ne 1 -or $after[0].DisplayVersion -ne $version -or
        (Test-Path -LiteralPath $before[0].PSPath) -or -not (Test-Path -LiteralPath $launcher)) {
        throw 'The upgrade did not finish quietly with exactly one current Setup entry.'
    }
    Assert-FabulorHandlers
    Write-Host "Upgrade from $PreviousVersion to $version passed with one Setup entry and both IRC registrations."

    $removal = Invoke-FabulorSetup -Name 'uninstall-after-upgrade' -Arguments '/uninstall /quiet'
    if ($removal.ExitCode -ne 0 -or $removal.WindowTitles.Count -or
        $removal.Log -notmatch 'Apply complete, result: 0x0,') {
        throw 'Quiet uninstall failed after the upgrade.'
    }
    Assert-CleanRunner
}
