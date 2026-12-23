#
# Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
#
# SPDX-License-Identifier: GPL-2.0-or-later
#

param(
    [string] $Channel,
    [int] $MupenProcessId
)

& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'

    $channels = @('stable-windows-x64', 'nightly-windows-x64', 'stable-windows-x86', 'nightly-windows-x86')
    if (-not $Channel) {
        Write-Host 'Select a Mupen64 channel'
        for ($i = 0; $i -lt $channels.Count; $i++) {
            Write-Host ("  {0}. {1}" -f ($i + 1), $channels[$i])
        }
        do {
            $choice = Read-Host 'Enter 1-4 or Q to quit'
            if ($choice -eq 'q') { return }
        } until ($choice -match '^[1-4]$')
        $Channel = $channels[[int]$choice - 1]
    } elseif ($Channel -notin $channels) {
        throw "Unknown Mupen64 channel '$Channel'. Choose from $($channels -join ', ')."
    }

    $location = Get-Location
    if ($location.Provider.Name -ne 'FileSystem') {
        throw 'Run this installer from a filesystem directory.'
    }
    $destination = $location.ProviderPath
    $Channel = $Channel.ToLowerInvariant()
    Write-Host "Mupen64 will install $Channel into the current directory and overwrite matching files in '$destination'."

    $tempPath = Join-Path ([IO.Path]::GetTempPath()) "mupen64-$([guid]::NewGuid())"
    $ownsLock = $false
    $lock = [Threading.Mutex]::new($true, 'Mupen64Installer', [ref]$ownsLock)
    if (-not $ownsLock) {
        $lock.Dispose()
        throw 'Another Mupen64 installer is already running.'
    }
    try {
        $null = [IO.Directory]::CreateDirectory($tempPath)
        $zip = Join-Path $tempPath 'repack.zip'
        $url = "https://github.com/mupen64/repack/archive/refs/heads/$Channel.zip"
        Write-Host "Downloading $Channel..."
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $zip -TimeoutSec 300

        Expand-Archive -LiteralPath $zip -DestinationPath $tempPath
        $repack = Join-Path $tempPath "repack-$Channel"
        if (-not (Test-Path -LiteralPath (Join-Path $repack 'mupen64.exe') -PathType Leaf)) {
            throw 'The downloaded repack is missing mupen64.exe.'
        }

        $processes = @(Get-Process -Name 'mupen64' -ErrorAction SilentlyContinue)
        if ($MupenProcessId -gt 0) {
            $processes += Get-Process -Id $MupenProcessId -ErrorAction SilentlyContinue
        }
        $running = @($processes | Where-Object {
            $_.Path -and [IO.Path]::GetDirectoryName($_.Path) -eq $destination
        } | Sort-Object -Property Id -Unique)
        if ($running.Count -gt 0) {
            $null = Read-Host 'Running Mupen64 instances in this directory will be forcibly closed. Save your work, then press Enter to continue'
            foreach ($process in $running) {
                if ($process.HasExited) { continue }
                Stop-Process -InputObject $process -Force
                if (-not $process.WaitForExit(10000)) {
                    throw "Mupen64 process $($process.Id) did not exit."
                }
            }
        }

        Get-ChildItem -LiteralPath $repack -Force | ForEach-Object {
            Copy-Item -LiteralPath $_.FullName -Destination $destination -Recurse -Force
        }
        Write-Host "Installed Mupen64 ($Channel) in '$destination'."
    } finally {
        Remove-Item -LiteralPath $tempPath -Recurse -Force -ErrorAction SilentlyContinue
        $lock.ReleaseMutex()
        $lock.Dispose()
    }
}
