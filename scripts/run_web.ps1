# Build the data and server, then open the CampusRoute web demo on Windows.
#
# From the repository root:
#   .\scripts\run_web.ps1
#   .\scripts\run_web.ps1 -Port 8090
#   .\scripts\run_web.ps1 -NoBrowser
#
# The server stays in its own console window. Close that window to stop it.

[CmdletBinding()]
param(
    [ValidateRange(1, 65535)]
    [int]$Port = 8080,

    [switch]$NoBrowser
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
Write-Host "CampusRoute web demo: $root"

function Find-CMake {
    $command = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if ($command) {
        return $command.Source
    }

    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $installed = & $vswhere -latest -products '*' -requires Microsoft.Component.MSBuild `
            -property installationPath | Select-Object -First 1
        if ($installed) {
            $candidate = Join-Path $installed 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
            if (Test-Path $candidate) {
                return $candidate
            }
        }
    }

    $vsRoots = @(
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio",
        "${env:ProgramFiles}\Microsoft Visual Studio"
    ) | Where-Object { Test-Path $_ }

    if ($vsRoots) {
        $found = Get-ChildItem -Path $vsRoots -Filter cmake.exe -Recurse -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\CMake\\CMake\\bin\\cmake\.exe$' } |
            Select-Object -First 1
        if ($found) {
            return $found.FullName
        }
    }

    return $null
}

function Invoke-Python {
    param([Parameter(Mandatory)][string]$Script)

    $python = Get-Command python.exe -ErrorAction SilentlyContinue
    if ($python) {
        & $python.Source $Script
    } else {
        $py = Get-Command py.exe -ErrorAction SilentlyContinue
        if (-not $py) {
            throw 'Python 3 was not found on PATH. Install Python 3.9 or newer.'
        }
        & $py.Source -3 $Script
    }

    if ($LASTEXITCODE -ne 0) {
        throw "Python failed ($LASTEXITCODE): $Script"
    }
}

function Test-PortInUse {
    param([Parameter(Mandatory)][int]$Port)

    $client = New-Object System.Net.Sockets.TcpClient
    try {
        $task = $client.ConnectAsync('127.0.0.1', $Port)
        if (-not $task.Wait(100)) {
            return $false
        }
        return -not $task.IsFaulted -and $client.Connected
    } catch {
        return $false
    } finally {
        $client.Dispose()
    }
}

$cmake = Find-CMake
if (-not $cmake) {
    throw 'CMake was not found. Install CMake or the Visual Studio C++ tools.'
}

$buildDir = Join-Path $root 'build'
if (-not (Test-Path (Join-Path $buildDir 'CMakeCache.txt'))) {
    Write-Host 'Configuring CMake...'
    & $cmake -S $root -B $buildDir
    if ($LASTEXITCODE -ne 0) {
        throw 'CMake configure failed.'
    }
}

Write-Host 'Building campusroute_server...'
& $cmake --build $buildDir --config Debug --target campusroute_server
if ($LASTEXITCODE -ne 0) {
    throw 'Building campusroute_server failed.'
}

$server = Join-Path $buildDir 'Debug\campusroute_server.exe'
if (-not (Test-Path $server)) {
    $server = Join-Path $buildDir 'campusroute_server.exe'
}
if (-not (Test-Path $server)) {
    throw "campusroute_server.exe was not found under $buildDir."
}

Write-Host 'Building the SQLite database...'
Invoke-Python (Join-Path $root 'scripts\build_map_dataset.py')

Write-Host 'Building the web map geometry...'
Invoke-Python (Join-Path $root 'scripts\build_web_data.py')

$database = Join-Path $root 'data\processed\morningside-v1\campusroute.sqlite'
$webDir = Join-Path $root 'apps\web'
if (-not (Test-Path $database)) {
    throw "Database was not generated: $database"
}
if (-not (Test-Path (Join-Path $webDir 'index.html'))) {
    throw "Web front end was not found: $webDir"
}

if (Test-PortInUse $Port) {
    throw "Port $Port is already in use. Stop the other server or use -Port <free-port>."
}

$url = "http://127.0.0.1:$Port/"
$serverJob = Start-Job -ScriptBlock {
    param($exe, $database, $webDir, $port)
    & $exe --db $database --web $webDir --port $port
} -ArgumentList $server, $database, $webDir, $Port

$ready = $false
for ($attempt = 0; $attempt -lt 50; $attempt++) {
    if ($serverJob.State -in @('Completed', 'Failed', 'Stopped')) {
        break
    }
    if (Test-PortInUse $Port) {
        $ready = $true
        break
    }
    Start-Sleep -Milliseconds 100
}

if (-not $ready) {
    $details = Receive-Job -Job $serverJob -Keep 2>&1 | Out-String
    if ($serverJob.State -eq 'Running') {
        Stop-Job -Job $serverJob
    }
    Remove-Job -Job $serverJob -Force
    throw "The server did not start on $url.`n$details"
}

Start-Sleep -Milliseconds 200
Receive-Job -Job $serverJob -Keep 2>&1 | ForEach-Object { Write-Host $_ }

Write-Host "CampusRoute is running at $url"
Write-Host 'Press Ctrl+C to stop the server.'

if (-not $NoBrowser) {
    Start-Process $url
}

try {
    Wait-Job -Job $serverJob | Out-Null
    Receive-Job -Job $serverJob
} finally {
    if ($serverJob.State -eq 'Running') {
        Stop-Job -Job $serverJob
    }
    Remove-Job -Job $serverJob -Force
}
