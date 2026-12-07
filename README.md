# CampusRoute

Indoor and campus navigation for Columbia's Morningside campus. The current dataset covers Northwest Corner, Pupin, CEPSR, and Mudd. It contains floor drawings, directory entries, and connections collected from posted maps and field notes. The C++ graph library, SQLite storage adapter, and routing engine are implemented; the full multi-floor route interface is still to come.

## Run locally

Quick start with a single-config generator:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Visual Studio is a multi-config generator: build with `--config Debug` and run
`build\Debug\campusroute.exe`; CTest needs `-C Debug`. See the
[Windows PowerShell run guide](#windows-powershell-run-guide) for exact
PowerShell commands that do not assume a particular checkout path.

Build the map data with Python 3.9 or newer.

```sh
python3 scripts/build_map_dataset.py
```

On Windows, use `python` if `python3` is not on `PATH`:

```powershell
python .\scripts\build_map_dataset.py
```

Open `data/processed/morningside-v1/index.html` after the build. The same command writes `campusroute.sqlite` and the SVGs there.

The CLI reads the generated database:

```sh
./build/campusroute --db data/processed/morningside-v1/campusroute.sqlite
./build/campusroute --db data/processed/morningside-v1/campusroute.sqlite --verified-open --floors
```

For a Visual Studio build, replace `./build/campusroute` with
`.\build\Debug\campusroute.exe`.

The current dataset has no measured connection costs, so weighted route queries
return `no_path`; the routing tests use synthetic records with measured costs.
See [Why a route can say no_path](#why-a-route-can-say-no_path) below.

## Windows PowerShell run guide

These commands target Windows PowerShell 5.1 or PowerShell 7 with the Visual
Studio 2022 C++ tools. Run them in one PowerShell session so the variables stay
defined. **No absolute checkout path is assumed**: the commands start from
whatever directory you place the project in and derive every other path from
`$projectRoot`.

If you want to reuse the guide for another machine, only change the directory
passed to `Set-Location`; the rest follows automatically.

### 1. Start in the repository root

```powershell
# Replace this path with your own checkout location if needed:
# Set-Location 'D:\projects\CampusRoute'

$projectRoot = (Get-Location).Path
if (-not (Test-Path (Join-Path $projectRoot 'CMakeLists.txt'))) {
    throw "Run this from the CampusRoute repository root; CMakeLists.txt was not found in $projectRoot."
}

$buildDir = Join-Path $projectRoot 'build'
Write-Output "Project root: $projectRoot"
Write-Output "Build dir:   $buildDir"
```

### 2. Find CMake and add it to this shell

The CMake bundled with Visual Studio may not be on `PATH`. The following block
first accepts an existing `cmake` on `PATH`, then asks Visual Studio where it is
installed, and finally searches the standard Visual Studio directories.

```powershell
$cmakePath = (Get-Command cmake.exe -ErrorAction SilentlyContinue).Source

if (-not $cmakePath) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $installedVs = & $vswhere -latest -products '*' `
            -requires Microsoft.Component.MSBuild -property installationPath |
            Select-Object -First 1
        if ($installedVs) {
            $candidate = Join-Path $installedVs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
            if (Test-Path $candidate) { $cmakePath = $candidate }
        }
    }
}

if (-not $cmakePath) {
    $vsRoots = @(
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio",
        "${env:ProgramFiles}\Microsoft Visual Studio"
    ) | Where-Object { Test-Path $_ }

    if ($vsRoots) {
        $cmakePath = Get-ChildItem -Path $vsRoots -Filter cmake.exe -Recurse -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\CMake\\CMake\\bin\\cmake\.exe$' } |
            Select-Object -First 1 -ExpandProperty FullName
    }
}

if (-not $cmakePath) {
    throw "CMake was not found. Install CMake or the Visual Studio C++ tools, or add cmake.exe to PATH."
}

$cmakeBin = Split-Path -Parent $cmakePath
if (($env:Path -split ';') -notcontains $cmakeBin) {
    $env:Path = "$cmakeBin;$env:Path"
}

Write-Output "CMake: $cmakePath"
cmake --version
```

This change affects only the current PowerShell window. Section 6 makes it
persistent.

### 3. Configure and build

```powershell
cmake -S $projectRoot -B $buildDir -G "Visual Studio 17 2022" -A x64
cmake --build $buildDir --config Debug
```

If your Visual Studio is 2019 rather than 2022, use
`-G "Visual Studio 16 2019"` instead. On a system where Visual Studio is not
installed, omit `-G` and `-A` and let CMake choose its default generator.

The Visual Studio generator is multi-config, so the executable is:

```text
$buildDir\Debug\campusroute.exe
```

Use `--config Release` and `Release\campusroute.exe` if you want an optimized
build.

If `$buildDir` was previously configured with a different generator, remove only
that build output and configure again:

```powershell
Remove-Item -LiteralPath $buildDir -Recurse -Force
cmake -S $projectRoot -B $buildDir -G "Visual Studio 17 2022" -A x64
cmake --build $buildDir --config Debug
```

Confirm the executable and remember its path for the next steps:

```powershell
$exe = Join-Path $buildDir 'Debug\campusroute.exe'
if (-not (Test-Path $exe)) {
    $exe = Join-Path $buildDir 'campusroute.exe'   # single-config generator
}
if (-not (Test-Path $exe)) {
    throw "campusroute.exe was not found under $buildDir. Check the build output above."
}
Write-Output "Executable: $exe"
```

For a Release build, set `$exe` to
`Join-Path $buildDir 'Release\campusroute.exe'` explicitly.

### 4. Build the data and run the CLI

Generate the SQLite database from the annotation dataset. Use whichever Python
launcher exists on your machine: `python`, `py -3`, or a full path.

```powershell
python (Join-Path $projectRoot 'scripts\build_map_dataset.py')
# or: py -3 (Join-Path $projectRoot 'scripts\build_map_dataset.py')
```

Then run the CLI, with all paths derived from `$projectRoot`:

```powershell
$db = Join-Path $projectRoot 'data\processed\morningside-v1\campusroute.sqlite'

& $exe --db $db
& $exe --db $db --verified-open --floors
```

Query a route once connections have measured `distance_m` or `travel_time_s`:

```powershell
& $exe --db $db --from CEPSR:1F --to outdoors:cepsr-gate --mode fastest
```

`--mode` accepts `fastest`, `step-free`, and `weather-protected`.

### 5. Run the tests

```powershell
ctest --test-dir $buildDir -C Debug --output-on-failure
```

If `ctest` is still not found, call it by the full path derived in Section 2:

```powershell
& (Join-Path $cmakeBin 'ctest.exe') --test-dir $buildDir -C Debug --output-on-failure
```

CTest runs three test executables. You can also run them directly, without
CTest, from the same directory as `$exe`:

```powershell
$binDir = Split-Path -Parent $exe
& (Join-Path $binDir 'campusroute_graph_tests.exe')
& (Join-Path $binDir 'campusroute_storage_tests.exe')
& (Join-Path $binDir 'campusroute_routing_tests.exe')
```

Expected results are 14 graph tests, 12 storage tests, and 16 routing tests,
all with zero failures.

### 6. Optional: make CMake and CTest available in future shells

This adds the discovered CMake directory to your user-level `PATH`. It does not
change the system `PATH`.

```powershell
$userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
if (-not $userPath) { $userPath = '' }
if (($userPath -split ';') -notcontains $cmakeBin) {
    [Environment]::SetEnvironmentVariable('Path', "$cmakeBin;$userPath", 'User')
}
```

Close and reopen PowerShell, then check:

```powershell
cmake --version
ctest --version
```

### 7. Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `cmake` is not recognized | CMake is not on `PATH` | Section 2, or call `& (Join-Path $cmakeBin 'cmake.exe')` |
| `ctest` is not recognized | CTest is not on `PATH` | Section 5 full path, or run the three test executables |
| `./build/campusroute` is not recognized | PowerShell path syntax, missing `.exe`, and Visual Studio's `Debug` subdirectory | Use `& $exe` after Section 3 |
| `CMake Error: generator ... does not match` | `$buildDir` was configured with another generator | Remove the build output and reconfigure (Section 3) |
| `no_path` from a route query | The database has no measured edge costs, or the verified-open graph has no edges | See the next section |

In PowerShell, use a Windows path such as `.\build\Debug\campusroute.exe` or the
`$exe` variable, not `./build/campusroute`. The forward-slash form is a Unix
path, and the Visual Studio generator puts the executable in the `Debug`
subdirectory with a `.exe` extension.

### Why a route can say no_path

The graph topology has paths. For example, the annotation dataset contains:

```text
CEPSR:1F --cepsr-1f-to-2f--> CEPSR:2F --cepsr-2f-to-campus-exit--> outdoors:cepsr-gate
Pupin:11F --pupin-11f-to-cepsr-9f--> CEPSR:9F --cepsr-9f-to-mudd-10f--> Mudd:10F
NW:1F --nw-1f-to-pupin-2f--> Pupin:2F
```

Weighted routing needs a cost for every edge. The current dataset has 13
connections, and all 13 have `distance_m = null` and `travel_time_s = null`; all
13 also have `availability = "unknown"`.

- `fastest` and `weather-protected` allow unknown availability by default, but
  an edge with neither time nor distance has no cost and is skipped.
- `verified-open` reads the `verified_open_connections` view, which requires
  `availability = "open"` and `verification_status = "verified"`. That view is
  empty in the current data, so that graph has no edges at all.
- `step-free` requires `step_free = true` and an open connection; the current
  data has no such verified step-free edge.

The routing tests use synthetic records with measured costs, which is why they
pass while the real database reports `no_path`.

To make real routes work, add `distance_m` or `travel_time_s` values to the
connection records in `data/annotations/morningside-v1/dataset.json`, then
rebuild the database:

```powershell
python (Join-Path $projectRoot 'scripts\build_map_dataset.py')
```

## Where to work

| File | Use |
|---|---|
| [Dataset](data/annotations/morningside-v1/dataset.json) | Edit floor drawings, destinations, and connection records here. |
| [Graph library](src/graph/README.md) | Read this before routing against the in-memory graph. |
| [Storage adapter](src/storage/README.md) | Read this before changing SQLite access or graph import. |
| [Routing](src/routing/README.md) | Read this before changing costs, Dijkstra, A*, or route reconstruction. |
| [SQLite schema](db/schema.sql) | Table and field definitions for the application. |
| [Build script](scripts/build_map_dataset.py) | Rebuild the database, SVGs, and floor map index. |
| [Data guide](docs/data.md) | Read this before working on the UI, routing, or field data. |

See the [project proposal](docs/proposal/CampusRoute_proposal.pdf) for the original scope.
