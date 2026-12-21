<#
  tools/build.ps1 -- compile a team's VEXcode project against the mock, and
  record every autonomous routine in it.

  Run it through build.bat:

    build.bat                                     our project (live copy if present, else reference/)
    build.bat -Project "D:\VEX\TeamX-project"      any team's project folder
    build.bat -Project "..." -Profile "x.json"      with an explicit robot profile
    build.bat -Project "..." -Package "D:\TeamX"    a self-contained viewer for another team
    run.bat                                       pick a folder, build it, open the result

  -Package writes the viewer AND that team's results into a folder of their
  own, leaving this repository's out\ untouched. Zip the folder and send it
  back; they open viewer\index.html. Use it for any project that is not ours:
  out\ is published with this repository, and another team's code does not
  belong in it.

  What it does, in order:

    1. Find the template's folder and stage the team's headers, with the
       template's drive.h replaced by the mock's.
    2. Compile every .cpp in the team's src/ folder UNCHANGED, except the
       template's drive.cpp. main.cpp is compiled with its main() renamed, so
       it still defines the chassis without competing with ours.
    3. Read the routine names from autons.o and the device names from
       robot-config.o with `nm` -- the compiler's own symbol table -- and
       generate the two small files the harness needs.
    4. Link, then run every routine in its own fresh process.
       Starting a compiler is slow, so all of this runs in parallel, and an
       object file whose inputs have not changed is reused from build\cache:
       after an edit to autons.cpp, only autons.cpp is compiled again.
    5. Write out/logs.js (the actions), out/source.js (the team's code, for the
       viewer's code panel) and out/profile.js (the robot profile).
#>
param(
  [string]$Project = '',
  [string]$Profile = '',
  [string]$DevKit  = '',
  [string]$Package = '',
  [switch]$Run                  # what run.bat uses: ask for a folder if none was given, then open the result
)

$ErrorActionPreference = 'Stop'
$Root  = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Root 'build'
$Out   = Join-Path $Root 'out'
$Utf8  = New-Object System.Text.UTF8Encoding $false     # UTF-8 without a BOM

function Say($msg)  { Write-Host $msg }
function Fail($msg) { Write-Host ""; Write-Host "BUILD FAILED: $msg" -ForegroundColor Red; exit 1 }

# Run native tools side by side and capture everything each one prints.
# Every job is @{ exe; argv; ... }; each gets .code and .out added.
function RunAll($jobs) {
  $atOnce = [Math]::Max(2, [Math]::Min(8, [Environment]::ProcessorCount - 1))
  $queue = New-Object System.Collections.Queue
  foreach ($j in $jobs) { $queue.Enqueue($j) }
  $live = @()
  while ($queue.Count -or $live.Count) {
    while ($queue.Count -and $live.Count -lt $atOnce) {
      $j = $queue.Dequeue()
      $si = New-Object System.Diagnostics.ProcessStartInfo
      $si.FileName = $j.exe
      $si.Arguments = ($j.argv | ForEach-Object { '"' + ("$_" -replace '"', '\"') + '"' }) -join ' '
      $si.WorkingDirectory = $Root
      $si.UseShellExecute = $false; $si.CreateNoWindow = $true
      $si.RedirectStandardOutput = $true; $si.RedirectStandardError = $true
      $j.proc = [System.Diagnostics.Process]::Start($si)
      # read both streams while it runs: a full pipe would block it
      $j.so = $j.proc.StandardOutput.ReadToEndAsync(); $j.se = $j.proc.StandardError.ReadToEndAsync()
      $live += $j
    }
    $still = @()
    foreach ($j in $live) {
      if ($j.proc.HasExited) {
        $j.proc.WaitForExit()
        $j.code = $j.proc.ExitCode
        $j.out = (($j.so.Result + $j.se.Result) -replace "`r", '').TrimEnd()
      } else { $still += $j }
    }
    $live = $still
    if ($live.Count) { Start-Sleep -Milliseconds 10 }
  }
}
function Run([string]$exe, [string[]]$argv) { $j = @{ exe = $exe; argv = $argv }; RunAll @($j); return $j }

function Hash([string]$text) {
  $sha = [System.Security.Cryptography.SHA1]::Create()
  return ([BitConverter]::ToString($sha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes($text))) -replace '-').ToLower()
}

function ReadUtf8($path)        { [System.IO.File]::ReadAllText($path, [System.Text.Encoding]::UTF8) }
function WriteUtf8($path, $txt) { [System.IO.File]::WriteAllText($path, $txt, $Utf8) }

# ---------------------------------------------------------------- toolchain --
# Look where people actually unpack w64devkit, and remember where it was found.
$Remember = Join-Path $Root '.devkit'
function FindDevKit {
  $places = @()
  if ($DevKit)            { $places += $DevKit }
  if ($env:VEXSIM_DEVKIT) { $places += $env:VEXSIM_DEVKIT }
  if (Test-Path $Remember) { $places += (ReadUtf8 $Remember).Trim() }
  foreach ($base in $Root, (Split-Path -Parent $Root), 'C:\', 'D:\', $env:USERPROFILE,
                    (Join-Path $env:USERPROFILE 'Downloads'), (Join-Path $env:USERPROFILE 'Desktop')) {
    if ($base) { $places += (Join-Path $base 'w64devkit') }
  }
  foreach ($p in $places) {
    # the folder itself, its bin, or the extra level some unzip tools add
    foreach ($sub in '', 'bin', 'w64devkit\bin') {
      $d = if ($sub) { Join-Path $p $sub } else { $p }
      if (Test-Path (Join-Path $d 'g++.exe')) { return $d }
    }
    if ($DevKit -and $p -eq $DevKit) { Fail "g++.exe was not found under $DevKit" }
  }
  $onPath = Get-Command 'g++.exe' -ErrorAction SilentlyContinue
  if ($onPath) { return (Split-Path -Parent $onPath.Source) }
  return $null
}
$DevKit = FindDevKit
if (-not $DevKit) {
  Fail ("no C++ compiler found. This needs w64devkit, a free one that installs nothing:`n" +
        "  1. download the latest w64devkit-x64 .exe from https://github.com/skeeto/w64devkit/releases`n" +
        "  2. run it and extract into $Root`n" +
        "  3. run this again`n" +
        "If you already have it somewhere else, pass its folder once with -DevKit and it will be remembered.")
}
WriteUtf8 $Remember $DevKit
$env:PATH = "$DevKit;$env:PATH"
$Gpp = Join-Path $DevKit 'g++.exe'
$Nm  = Join-Path $DevKit 'nm.exe'

# ------------------------------------------------------------- the project --
$Ours = '117V-test-2026-07-27T06-53-04'
$Snap = Join-Path $Root "reference\$Ours"
$sync = $false
if ($Run -and -not $Project) {
  Add-Type -AssemblyName System.Windows.Forms
  $pick = New-Object System.Windows.Forms.FolderBrowserDialog
  $pick.Description = 'Choose your VEXcode Pro V5 project folder (the one containing src and include)'
  $pick.ShowNewFolderButton = $false
  if ($pick.ShowDialog() -ne 'OK') { Say 'No folder chosen.'; exit 0 }
  $Project = $pick.SelectedPath
}
if (-not $Project) {
  # Our live VEXcode project, wherever on the Desktop it currently lives.
  $Live = @("Desktop\$Ours", "Desktop\vex\$Ours", "Desktop\vex\2025-2026\$Ours") |
    ForEach-Object { Join-Path $env:USERPROFILE $_ } |
    Where-Object { Test-Path (Join-Path $_ 'src\autons.cpp') } | Select-Object -First 1
  if ($Live) { $Project = $Live; $sync = $true }
  else { $Project = $Snap }
}
if (-not (Test-Path $Project)) { Fail "project folder not found: $Project" }
$Project = (Resolve-Path $Project).Path
if (-not (Test-Path (Join-Path $Project 'src\autons.cpp'))) {
  Fail "$Project has no src\autons.cpp.`nChoose a VEXcode Pro V5 project folder (the one containing src\ and include\) built on JAR-Template."
}
$ProjName = Split-Path $Project -Leaf
if ($Run -and -not $Package) { $Package = Join-Path $Root "results\$ProjName" }

# The template's folder: the one whose headers include both drive.h and PID.h.
# It is JAR-Template in a fresh download and auto-Template in our club's copy.
$teamInc = Join-Path $Project 'include'
$TplDir = Get-ChildItem $teamInc -Filter 'PID.h' -Recurse -File -ErrorAction SilentlyContinue |
  Where-Object { Test-Path (Join-Path $_.DirectoryName 'drive.h') } | Select-Object -First 1 -ExpandProperty DirectoryName
if (-not $TplDir) {
  Fail "$ProjName does not look like a JAR-Template project: no folder in include\ holds both drive.h and PID.h.`nOther libraries (LemLib, EZ-Template, plain VEXcode) are not supported."
}
$Tpl = $TplDir.Substring($teamInc.Length).TrimStart('\')       # '' if the headers sit directly in include\
if (-not (Test-Path (Join-Path $teamInc 'vex.h'))) { Fail "$ProjName has no include\vex.h" }

# Keep the repository's snapshot of OUR project in step with the live one, so
# every commit records exactly how the routines changed.
if ($sync) {
  foreach ($d in 'src', 'include') {
    Copy-Item -Path (Join-Path $Live "$d\*") -Destination (Join-Path $Snap $d) -Recurse -Force
  }
}

# ------------------------------------------------------------- the profile --
$isOurs = $sync -or $Project.StartsWith($Snap)
$usingDefault = $false
if (-not $Profile) {
  $own = Join-Path $Project 'vexsim-profile.json'
  if     (Test-Path $own) { $Profile = $own }
  elseif ($isOurs)        { $Profile = Join-Path $Root 'profiles\117V.json' }
  else                    { $Profile = Join-Path $Root 'profiles\default.json'; $usingDefault = $true }
}
if (-not (Test-Path $Profile)) { Fail "robot profile not found: $Profile" }
$profileText = ReadUtf8 (Resolve-Path $Profile).Path
try { $profileObj = $profileText | ConvertFrom-Json }
catch { Fail "the robot profile is not valid JSON: $Profile`n$($_.Exception.Message)" }

$TeamName = if ($usingDefault) { $ProjName } else { "$($profileObj.team)" }

Say ""
Say "  project  $Project"
if ($usingDefault) {
  Say "  profile  none, so assuming a 15 x 15 in robot. To describe yours, copy"
  Say "           profiles\TEMPLATE.json into the project as vexsim-profile.json"
} else {
  Say "  profile  $Profile  (team $TeamName)"
}
Say ""

# -------------------------------------------------------- 1. stage headers --
$Inc   = Join-Path $Build 'include'
$Cache = Join-Path $Build 'cache'
foreach ($d in $Inc, (Join-Path $Build 'obj')) { if (Test-Path $d) { Remove-Item $d -Recurse -Force } }
New-Item -ItemType Directory -Force -Path $Inc, $Cache | Out-Null

Copy-Item -Path "$teamInc\*" -Destination $Inc -Recurse -Force
# The mock's drive.h goes over the template's, in the template's own folder.
Copy-Item (Join-Path $Root 'mock\auto-Template\drive.h') (Join-Path (Join-Path $Inc $Tpl) 'drive.h') -Force
# The team's vex.h steps aside so that "vex.h" means the mock's, which then
# includes theirs under its new name -- keeping anything they added to it.
Move-Item (Join-Path $Inc 'vex.h') (Join-Path $Inc 'team_vex.h') -Force

# ---------------------------------------------------------------- 2. compile --
# A cached file is named after a hash of everything that went into it: the
# compiler, every header the source could see, and the source itself.
$headerText = $DevKit
foreach ($h in @(Get-ChildItem $Inc -Recurse -File) + @(Get-ChildItem (Join-Path $Root 'mock'), (Join-Path $Root 'harness') -Filter *.h -Recurse -File)) {
  $headerText += "`n" + $h.Name + "`n" + (ReadUtf8 $h.FullName)
}
$headerKey = (Hash $headerText).Substring(0, 16)

# "vex.h" pulls in the C++ standard library, which takes longer to read than any
# team's code. Precompiled once per set of headers; g++ picks the .gch up by
# itself because its folder comes first on the include path.
$Pch   = Join-Path $Cache "pch-$headerKey"
$flags = @('-std=c++20', '-O0', '-w', '-I', $Pch, '-I', (Join-Path $Root 'mock'), '-I', $Inc, '-I', (Join-Path $Root 'harness'))

function Explain($src, $text) {
  Write-Host $text
  $why = "could not compile $src"
  if ($text -match "'class Drive' has no member named '(\w+)'") {
    $why += "`nThis project's Drive class has been customised: it has a '$($Matches[1])' that JAR-Template does not.`nAdd it to mock\auto-Template\drive.h (and mock\drive.cpp if it is a function)."
  } elseif ($text -match "error: '\w+' .*(was not declared|does not name a type)|error: '(class|struct) vex::\w+' has no member named '\w+'") {
    $why += "`nEither the project itself does not compile, or it uses part of the VEX SDK that mock\vex.h`ndoes not cover yet. If it builds in VEXcode, please report it with the message above:`nhttps://github.com/Rogercy-whoop/vex-auton-visualizer/issues"
  }
  Fail $why
}

# Compile a list of @{ src; extra } in parallel, skipping what is cached.
# Each gets .obj, the path of its object file.
function CompileAll($units) {
  $todo = @()
  foreach ($u in $units) {
    $key = (Hash ($headerKey + "`n" + $u.src + "`n" + ($u.extra -join ' ') + "`n" + (ReadUtf8 $u.src))).Substring(0, 24)
    $u.obj = Join-Path $Cache "$([IO.Path]::GetFileNameWithoutExtension($u.src))-$key.o"
    if (Test-Path $u.obj) { (Get-Item $u.obj).LastWriteTime = Get-Date }      # still in use
    else { $todo += @{ exe = $Gpp; argv = $flags + @($u.extra) + @('-c', $u.src, '-o', "$($u.obj).tmp"); unit = $u } }
  }
  if (-not $todo) { return }
  if (-not (Test-Path (Join-Path $Pch 'vex.h.gch'))) {
    New-Item -ItemType Directory -Force -Path $Pch | Out-Null
    # The .gch only works as a file's FIRST include; for any later one g++ wants
    # an ordinary vex.h beside it, so that is a one-line file pointing at the mock.
    $stub = Join-Path $Pch 'vex.h'
    WriteUtf8 $stub ("#pragma once`n#include `"" + ((Join-Path $Root 'mock\vex.h') -replace '\\', '/') + "`"`n")
    $r = Run $Gpp ($flags + @('-x', 'c++-header', $stub, '-o', (Join-Path $Pch 'vex.h.gch')))
    if ($r.code -ne 0) { Remove-Item $Pch -Recurse -Force; Explain 'the headers in include\' $r.out }
  }
  RunAll $todo
  foreach ($j in $todo) {
    if ($j.code -ne 0) { Explain $j.unit.src $j.out }
    Move-Item "$($j.unit.obj).tmp" $j.unit.obj -Force
  }
}

Say "  [1/3] compiling"
$srcRoot = Join-Path $Project 'src'
$teamObjs = @{}
$tplSrc  = (Join-Path $srcRoot $Tpl).TrimEnd('\')
if (-not (Test-Path (Join-Path $tplSrc 'drive.cpp'))) { Fail "the template's drive.cpp was not found in $tplSrc" }
$sources = Get-ChildItem $srcRoot -Filter *.cpp -Recurse -File |
  Where-Object { -not ($_.Name -eq 'drive.cpp' -and $_.DirectoryName -eq $tplSrc) }
$units = @()
foreach ($f in $sources) {
  # main.cpp is compiled so that it still defines the chassis; its main() is
  # renamed out of the way of the harness's.
  $units += @{ src = $f.FullName; rel = $f.FullName.Substring($srcRoot.Length + 1)
               extra = $(if ($f.Name -eq 'main.cpp') { @('-Dmain=vexsim_team_main') } else { @() }) }
}
$mine = foreach ($m in 'mock\drive.cpp', 'mock\devices.cpp', 'mock\recorder.cpp', 'harness\main_sim.cpp') {
  @{ src = (Join-Path $Root $m); extra = @() }
}
CompileAll ($units + $mine)
foreach ($u in $units) { $teamObjs[$u.rel] = $u.obj; Say "        $($u.rel)" }

# --------------------------------------------------- 3. discover and generate --
Say "  [2/3] reading symbol tables"
$autonsObj = $teamObjs['autons.cpp']
$configObj = $teamObjs['robot-config.cpp']
if (-not $autonsObj) { Fail "src\autons.cpp was not compiled" }

# Routines: global functions DEFINED in autons.o that take no arguments.
# -n keeps them in the order they appear in the file; -C demangles `_Z3zuov`
# back to `zuo()`.
$syms = @{ exe = $Nm; argv = @('-n', '-C', '-g', '--defined-only', $autonsObj) }
$csyms = @{ exe = $Nm; argv = @('-g', '--defined-only', $configObj); out = '' }
$utilObj = $teamObjs[$(if ($Tpl) { "$Tpl\util.cpp" } else { 'util.cpp' })]
$usyms = @{ exe = $Nm; argv = @('-C', '-g', '--defined-only', $utilObj); out = '' }
RunAll (@($syms) + $(if ($configObj) { $csyms }) + $(if ($utilObj) { $usyms }))
if ($syms.code -ne 0) { Fail "nm could not read autons.o" }
$routines = @(); $hasDefaults = $false
foreach ($line in $syms.out -split "`n") {
  if ($line -match '^\S+\s+T\s+([A-Za-z_]\w*)\(\)\s*$') {
    if ($Matches[1] -eq 'default_constants') { $hasDefaults = $true } else { $routines += $Matches[1] }
  }
}
if ($routines.Count -eq 0) { Fail "no routines found in autons.cpp (looking for functions like  void name() { ... })" }

# Devices: global objects in robot-config.o. Constructed at start-up, so they
# live in the .bss section -- type B in nm's listing.
$devices = @()
if ($configObj) {
  foreach ($line in $csyms.out -split "`n") {
    if ($line -match '^\S+\s+B\s+([A-Za-z]\w*)\s*$') { $devices += $Matches[1] }
  }
}

# Which generation of the template? v1.2 added clamp_min_voltage() to util.cpp.
$tplVer = if ($usyms.out -match 'clamp_min_voltage\(') { '1.2' } else { '1.0' }

$gen = @('// Generated by tools/build.ps1 from the symbol table of autons.o -- do not edit.',
         '#include "registry.h"', '', "extern const char* const VEXSIM_TEMPLATE = `"$tplVer`";", '')
foreach ($r in $routines) { $gen += "void $r();" }
$gen += ''
$gen += 'extern const Routine VEXSIM_ROUTINES[] = {'
foreach ($r in $routines) { $gen += "  { `"$r`", $r }," }
$gen += '};'
$gen += "extern const int VEXSIM_N_ROUTINES = $($routines.Count);"
$gen += ''
if ($hasDefaults) {
  $gen += 'void default_constants();'
  $gen += 'void vexsim_default_constants() { default_constants(); }'
} else {
  $gen += 'void vexsim_default_constants() {}   // autons.cpp defines no default_constants()'
}
WriteUtf8 (Join-Path $Build 'gen_routines.cpp') (($gen -join "`n") + "`n")

$gen = @('// Generated by tools/build.ps1 from the symbol table of robot-config.o -- do not edit.',
         '#include "vex.h"', '#include "registry.h"', '', 'void vexsim_name_devices() {')
foreach ($d in $devices) { $gen += "  vexsim_name($d, `"$d`");" }
$gen += '}'
WriteUtf8 (Join-Path $Build 'gen_devices.cpp') (($gen -join "`n") + "`n")

Say "        template  $(if ($tplVer -eq '1.2') { 'v1.2 or later' } else { 'v1.0 or v1.1' })"
Say "        routines  $($routines -join ', ')"
Say "        devices   $($devices -join ', ')"

$genUnits = @(@{ src = (Join-Path $Build 'gen_devices.cpp'); extra = @() }, @{ src = (Join-Path $Build 'gen_routines.cpp'); extra = @() })
CompileAll $genUnits

$objs = @($units + $mine + $genUnits | ForEach-Object { $_.obj })
$exe  = Join-Path $Cache "vexsim-$((Hash ($objs -join '|')).Substring(0, 16)).exe"
if (-not (Test-Path $exe)) {
  $r = Run $Gpp (@('-s', '-o', "$exe.tmp") + $objs)
  if ($r.code -ne 0) { Write-Host $r.out; Fail "link failed" }
  Move-Item "$exe.tmp" $exe -Force
}
Copy-Item $exe (Join-Path $Build 'vexsim.exe') -Force
# keep the cache from growing for ever
Get-ChildItem $Cache | Sort-Object LastWriteTime -Descending | Select-Object -Skip 150 | Remove-Item -Recurse -Force
Get-ChildItem $Cache -Filter 'pch-*' | Sort-Object LastWriteTime -Descending | Select-Object -Skip 3 | Remove-Item -Recurse -Force

# ------------------------------------------------------------------ 4. run --
if ($Package) {
  # A self-contained copy: the viewer, with this team's results beside it.
  $Out = Join-Path $Package 'out'
  New-Item -ItemType Directory -Force -Path (Join-Path $Package 'viewer') | Out-Null
  Copy-Item -Path (Join-Path $Root 'viewer\*') -Destination (Join-Path $Package 'viewer') -Recurse -Force
}
Say "  [3/3] running each routine in a fresh process"
New-Item -ItemType Directory -Force -Path $Out | Out-Null
Get-ChildItem $Out -Filter *.json -File | Remove-Item -Force
$parts = @(); $shown = @(); $setup = @()
$runs = @($routines | ForEach-Object { @{ exe = $exe; argv = @($_, (Join-Path $Out "$_.json")); name = $_ } })
RunAll $runs
foreach ($r in $runs) {
  $name = $r.name
  $json = Join-Path $Out "$name.json"
  if ($r.out) { Write-Host $r.out }
  if ($r.code -eq 4) { $setup += $name; continue }      # sets gains only, or just prints
  if ($r.code -eq 5) { continue }                       # loops forever; it said so
  if ($r.code -ne 0 -or -not (Test-Path $json)) { Fail "routine $name did not run (exit code $($r.code))" }
  $parts += "  `"$name`": " + (ReadUtf8 $json).TrimEnd()
  $shown += $name
}
if ($setup) { Say "  not shown, because they never drive the robot: $($setup -join ', ')" }
if (-not $shown) { Fail "none of the functions in autons.cpp moved the robot" }
$routines = $shown
if ($parts[0] -match '"cartridge_rpm":0[,}]') {
  Write-Host "  NOTE: no drive motors are listed in Drive chassis(...) in main.cpp, so this" -ForegroundColor Yellow
  Write-Host "  assumes 600 rpm (blue) cartridges." -ForegroundColor Yellow
}

# ----------------------------------------------------------- 5. the viewer --
# Written as JavaScript rather than JSON: a page opened from disk may not
# fetch() a local file, but it may load a <script>.
$built = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
$info = [ordered]@{ project = $ProjName; team = $TeamName; built = $built; routines = @($routines); default_robot = $usingDefault }
$logs  = "// Generated by tools/build.ps1 -- do not edit.`n"
$logs += "window.VEXSIM_BUILD = " + ($info | ConvertTo-Json -Compress) + ";`n"
$logs += "window.VEXSIM_LOGS = {`n" + ($parts -join ",`n") + "`n};`n"
WriteUtf8 (Join-Path $Out 'logs.js') $logs

# The team's own source, for the viewer's code panel. Only their files: the
# template's are not theirs to show.
$src = [ordered]@{}
foreach ($f in $sources) {
  if ($Tpl -and $f.DirectoryName -eq $tplSrc) { continue }
  $src[$f.Name] = ReadUtf8 $f.FullName
}
WriteUtf8 (Join-Path $Out 'source.js') ("// Generated by tools/build.ps1 -- do not edit.`nwindow.VEXSIM_SOURCE = " + ($src | ConvertTo-Json -Compress) + ";`n")

if ($usingDefault) {
  # nobody typed a team number, so call it by the project's name
  $profileObj.team = $ProjName
  $profileText = $profileObj | ConvertTo-Json -Depth 5
}
WriteUtf8 (Join-Path $Out 'profile.js') ("// Generated by tools/build.ps1 from $(Split-Path $Profile -Leaf) -- do not edit.`nwindow.VEXSIM_PROFILE = " + $profileText.Trim() + ";`n")

Say ""
if ($Run) {
  $page = Join-Path $Package 'viewer\index.html'
  Say "  opening $page"
  Start-Process $page
} elseif ($Package) {
  Say "  packaged for team $($TeamName): $Package"
  Say "  zip that folder and send it; they open viewer\index.html"
} else {
  Say "  wrote out\logs.js, out\source.js, out\profile.js   ($($routines.Count) routines, $built)"
  Say "  open viewer\index.html, or press F5 if it is already open"
  if (-not $isOurs) {
    Write-Host ""
    Write-Host "  NOTE: out\ now holds $ProjName's code, and out\ is published with this" -ForegroundColor Yellow
    Write-Host "  repository. Run build.bat with no arguments before you commit, or use" -ForegroundColor Yellow
    Write-Host "  -Package to keep another team's results out of the repository entirely." -ForegroundColor Yellow
  }
}
Say ""
