# SPDX-FileCopyrightText: 2026 Hector Moradi
# SPDX-License-Identifier: GPL-3.0-or-later
#
# End-to-end acceptance test for the xc compiler driver.
# Compiles each sample with xc, runs the produced executable, and asserts the
# exact process exit code. Run inside a VS x64 environment (run_all.ps1 sets it).
#
# Usage: powershell -ExecutionPolicy Bypass -File tests\xc_e2e.ps1 [-Xc <path>] [-Work <dir>]

param(
    [string]$Xc   = (Join-Path (Split-Path -Parent $PSScriptRoot) "build_out\xc.exe"),
    [string]$Work = (Join-Path $env:TEMP ("xc_e2e_" + [guid]::NewGuid().ToString("N")))
)

$ErrorActionPreference = "Stop"
if (-not (Test-Path $Xc)) { throw "xc not found: $Xc (build the 'xc' target first)" }
if (-not (Get-Command link.exe -ErrorAction SilentlyContinue)) {
    throw "link.exe not on PATH. Run from a Visual Studio x64 Developer PowerShell."
}
New-Item -ItemType Directory -Force -Path $Work | Out-Null

$results = New-Object System.Collections.Generic.List[object]

function Add-Result($name, $ok, $detail) {
    $results.Add([pscustomobject]@{ Name = $name; Ok = $ok; Detail = $detail }) | Out-Null
    $tag = if ($ok) { "PASS" } else { "FAIL" }
    Write-Host ("[{0}] {1} - {2}" -f $tag, $name, $detail)
}

function Write-Src($file, $text) { Set-Content -Path (Join-Path $Work $file) -Value $text -Encoding ascii }

# Run a native process without PowerShell swallowing the exit code.
function Invoke-Native($exe, $arguments, $cwd) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $exe
    $psi.Arguments = $arguments
    $psi.WorkingDirectory = $cwd
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $p = [System.Diagnostics.Process]::Start($psi)
    $out = $p.StandardOutput.ReadToEnd()
    $err = $p.StandardError.ReadToEnd()
    $p.WaitForExit()
    return [pscustomobject]@{ Exit = $p.ExitCode; Out = $out; Err = $err }
}

function Test-Compile-Run($name, $files, $expectedExit, $expectedError = $null) {
    $exeName = "$name.exe"
    $args = (($files | ForEach-Object { "`"$_`"" }) -join " ") + " -o `"$exeName`""
    $c = Invoke-Native $Xc $args $Work
    if ($c.Exit -ne 0) { Add-Result $name $false ("xc exit {0}: {1}" -f $c.Exit, ($c.Err + $c.Out).Trim()); return }
    $r = Invoke-Native (Join-Path $Work $exeName) "" $Work
    if ($null -ne $expectedError -and $r.Err.TrimEnd() -cne $expectedError) {
        Add-Result $name $false ("unexpected stderr: " + $r.Err)
        return
    }
    Add-Result $name ($r.Exit -eq $expectedExit) ("program exit {0}, expected {1}" -f $r.Exit, $expectedExit)
}

function Test-Compile-Fails($name, $file, $expectedCode) {
    $c = Invoke-Native $Xc "`"$file`" -o `"$name.exe`"" $Work
    $text = $c.Err + $c.Out
    $ok = ($c.Exit -eq 1) -and ($text -like "*$expectedCode*") -and (-not (Test-Path (Join-Path $Work "$name.exe")))
    Add-Result $name $ok ("xc exit {0}, diagnostic {1} {2}" -f $c.Exit, $expectedCode, $(if ($text -like "*$expectedCode*") {"seen"} else {"MISSING"}))
}

# 1. Single module, function call, if/else.
Write-Src "single.src" @"
module Single;
private function Add(int left, int right) returns int { return left + right; }
public function Main() returns int {
    int total = Add(19, 23);
    if (total == 42) { return 42; } else { return 1; }
}
"@
Test-Compile-Run "single" @("single.src") 42

# 2. Loop plus floating-point.
Write-Src "loop.src" @"
module Loop;
private function Sum(int count) returns int {
    int i = 0; int total = 0;
    while (i < count) { total = total + i; i = i + 1; }
    return total;
}
public function Main() returns int {
    int base = Sum(9);
    double half = 2.5 + 3.5;
    if (half > 5.0) { return base + 6; } else { return 1; }
}
"@
Test-Compile-Run "loop" @("loop.src") 42

# 3. Two modules with import.
Write-Src "Math.src" @"
module Math;
public function Add(int left, int right) returns int { return left + right; }
public function Triple(int value) returns int { return value + value + value; }
"@
Write-Src "App.src" @"
module App;
import Math;
public function Main() returns int {
    int sum = Math.Add(10, 4);
    int tripled = Math.Triple(sum);
    if (tripled == 42) { return 42; } else { return 1; }
}
"@
Test-Compile-Run "multi" @("Math.src", "App.src") 42

# 3b. Approved syntax: return types inferred from `return` (no `returns` clause).
Write-Src "inferred.src" @"
module Inferred;
function Add(int a, int b) {
    return a + b;
}
function Main() {
    int total = Add(19, 23);
    if (total == 42) { return 42; } else { return 1; }
}
"@
Test-Compile-Run "inferred-return-type" @("inferred.src") 42

Write-Src "InfMath.src" @"
module InfMath;
public function Add(int a, int b) {
    return a + b;
}
public function Half(double x) {
    return x / 2.0;
}
"@
Write-Src "InfApp.src" @"
module InfApp;
import InfMath;
function Main() {
    int sum = InfMath.Add(40, 2);
    double h = InfMath.Half(10.0);
    if (h == 5.0) { return sum; } else { return 1; }
}
"@
Test-Compile-Run "inferred-multi-module" @("InfMath.src", "InfApp.src") 42

# 3b2. A program file may omit `module`; the file name becomes its module name.
Write-Src "Greeter.src" @"
public function Answer() {
    return 42;
}
"@
Write-Src "nomod.src" @"
import Greeter;
function Main() {
    return Greeter.Answer();
}
"@
Test-Compile-Run "no-module-declaration" @("Greeter.src", "nomod.src") 42

Write-Src "AutoVar.src" "function Main() { n = 40; N = n + 2; return n; }"
Test-Compile-Run "auto-local" @("AutoVar.src") 42
$linkPath = (Get-Command link.exe).Source
$linked = Invoke-Native $Xc "AutoVar.src --linker `"$linkPath`" -o `"with spaces.exe`"" $Work
if ($linked.Exit -eq 0) {
    $program = Invoke-Native (Join-Path $Work "with spaces.exe") "" $Work
    Add-Result "linker-and-output-paths" ($program.Exit -eq 42) ("program exit {0}, expected 42" -f $program.Exit)
} else {
    Add-Result "linker-and-output-paths" $false ($linked.Err + $linked.Out)
}
Write-Src "AutoImport.src" "import Greeter; function Main() { n = Greeter.Answer(); return n; }"
Test-Compile-Run "auto-import" @("AutoImport.src", "Greeter.src") 42
Write-Src "AutoFloat.src" "function Main() { n = 1.5; n = n + 0.5; if (n == 2.0) { return 42; } return 0; }"
Test-Compile-Run "auto-float" @("AutoFloat.src") 42
Write-Src "AutoBad.src" "function Main() { n = 1; n = true; return n; }"
Test-Compile-Fails "auto-type-mismatch" "AutoBad.src" "XSEM0014"
Write-Src "RangeSum.src" "function Main() { int total = 0; for i in 1..6 { total = total + i; } return total; }"
Test-Compile-Run "range-sum" @("RangeSum.src") 15
Write-Src "RangeFlow.src" @"
function Main() {
    total = 0;
    i = 7;
    stop = 6;
    for i in 1..stop {
        stop = 1;
        if (i == 2) { continue; }
        if (i == 5) { break; }
        total = total + i;
    }
    return total + i;
}
"@
Test-Compile-Run "range-flow" @("RangeFlow.src") 15
Write-Src "RangeNest.src" @"
function Main() {
    s = 0;
    for i in 2..2 { return 1; }
    for i in 3..1 { return 2; }
    for i in 1..4 {
        for j in 0..i { s = s + i; }
    }
    return s;
}
"@
Test-Compile-Run "range-nested" @("RangeNest.src") 14
Write-Src "RangeFloat.src" "function Main() { for i in 1.0..3.0 { return 1; } return 0; }"
Test-Compile-Fails "range-float-unsupported" "RangeFloat.src" "XN48C002E"

Write-Src "bad-name.src" "function Main() { return 1; }"
$c = Invoke-Native $Xc "`"bad-name.src`" -o `"bad-name.exe`"" $Work
Add-Result "no-module-invalid-filename" (($c.Exit -eq 1) -and (($c.Err + $c.Out) -match "XC0006")) ("xc exit {0}, XC0006 expected" -f $c.Exit)
Write-Src "FoR.src" "function Main() { return 1; }"
Test-Compile-Fails "reserved-module-name" "FoR.src" "XC0006"
Write-Src "FoR.src" "module ExplicitName; function Main() { return 7; }"
Test-Compile-Run "explicit-module-override" @("FoR.src") 7
Write-Src "RangeSigned.src" "function Main() { total = 0; for number in -2..3 { total = total + number * number; } return total; }"
Test-Compile-Run "range-signed" @("RangeSigned.src") 10

# 3c. Floating-point division with non-constant operands.
Write-Src "fdiv.src" @"
module FDiv;
function Main() returns int {
    double x = 10.0;
    double y = 4.0;
    double q = x / y;
    double r = 20.0 / x;
    if (q == 2.5) { if (r == 2.0) { return 42; } else { return 2; } } else { return 1; }
}
"@
Test-Compile-Run "float-division" @("fdiv.src") 42

# 4. Exit code is whatever Main returns (guards against a hard-coded 42).
Write-Src "seven.src" "module Seven; public function Main() returns int { return 7; }"
Test-Compile-Run "seven" @("seven.src") 7

# 5. Negative cases: spec-mandated compile errors.
Write-Src "divzero.src" "module DivZero; public function Main() returns int { return 7 / 0; }"
Test-Compile-Fails "divzero" "divzero.src" "XSEM0047"

Write-Src "badthrow.src" "function Main() returns int { throw 1; }"
Test-Compile-Fails "badthrow" "badthrow.src" "XSEM0060"
Write-Src "handler.src" 'function Main() returns int { try { throw InvalidArgument("bad"); } catch (Exception err) { return 1; } }'
Test-Compile-Run "handler" @("handler.src") 1
Write-Src "typed.src" 'function Main() returns int { try { throw InvalidArgument("bad"); } catch (FileException err) { return 9; } catch (InvalidArgument err) { return 42; } catch { return 8; } }'
Test-Compile-Run "typed" @("typed.src") 42
Write-Src "rethrow.src" 'function Main() returns int { try { try { throw InvalidArgument(); } catch { throw; } } catch (InvalidArgument err) { return 43; } }'
Test-Compile-Run "rethrow" @("rethrow.src") 43
Write-Src "crossframe.src" 'function Fail() returns int { throw FileException(); } function Main() returns int { try { return Fail(); } catch (FileException err) { return 44; } }'
Test-Compile-Run "crossframe" @("crossframe.src") 44
Write-Src "normaltry.src" 'function Main() returns int { try { return 45; } catch { return 9; } }'
Test-Compile-Run "normaltry" @("normaltry.src") 45
Write-Src "miss.src" 'function Main() returns int { try { throw FileException("missing file"); } catch (InvalidArgument err) { return 9; } }'
Test-Compile-Run "miss" @("miss.src") 70 "Unhandled X exception: x.fileexception: missing file"
Write-Src "propagate.src" 'function Fail() returns int { throw FileException(); } function Forward() returns int { try { return Fail(); } catch (InvalidArgument err) { return 8; } } function Main() returns int { try { return Forward(); } catch (FileException err) { return 46; } }'
Test-Compile-Run "propagate" @("propagate.src") 46
Write-Src "replace.src" 'function Main() returns int { try { try { throw InvalidArgument(); } catch { throw FileException(); } } catch (FileException err) { return 47; } }'
Test-Compile-Run "replace" @("replace.src") 47
Write-Src "unsupportedhandler.src" 'function Main() returns int { try { return 1 + 2; } catch { return 8; } }'
Test-Compile-Fails "unsupportedhandler" "unsupportedhandler.src" "XN48C002F"
Write-Src "ownedint.src" 'function Main() returns int { try { Unique[int] first = Unique[int].Create(17); Unique[int] second = first.Take(); second.Reset(); throw InvalidArgument(); } catch { return 53; } }'
Test-Compile-Run "ownedint" @("ownedint.src") 53
Write-Src "ownednormal.src" 'function Plain() returns int { return 27 + 27; } function Main() returns int { Unique[int] first = Unique[int].Create(); return Plain(); }'
Test-Compile-Run "ownednormal" @("ownednormal.src") 54
Write-Src "ownedbad.src" 'function Main() returns int { Unique[int] owner = Unique[int].Create("bad"); return 0; }'
Test-Compile-Fails "ownedbad" "ownedbad.src" "XSEM0033"
Write-Src "ownedescape.src" 'function Fail() returns int { Unique[int] value = Unique[int].Create(22); throw FileException(); } function Main() returns int { try { return Fail(); } catch (FileException err) { return 55; } }'
Test-Compile-Run "ownedescape" @("ownedescape.src") 55

Write-Src "narrow.src" "module Narrow; public function Main() returns int { int64 v = 5; return v; }"
Test-Compile-Fails "narrow" "narrow.src" "XSEM0012"

# 6. Missing entry point must be rejected, not silently linked.
Write-Src "noentry.src" "module NoEntry; public function Helper() returns int { return 1; }"
$c = Invoke-Native $Xc "`"noentry.src`" -o `"noentry.exe`"" $Work
Add-Result "noentry" (($c.Exit -ne 0) -and (-not (Test-Path (Join-Path $Work "noentry.exe")))) ("xc exit {0}, no exe produced" -f $c.Exit)

# 6b. Malformed inputs must produce a clean diagnostic (exit 1), never a crash or a half-built exe.
Set-Content -Path (Join-Path $Work "empty.src") -Value "" -Encoding ascii
Write-Src "truncated.src" "module"
Write-Src "unclosed.src" "module M; public function Main() returns int { return 1"
Write-Src "dup.src" "module Dup; public function Main() returns int { return 1; } public function Main() returns int { return 2; }"
Write-Src "missingmod.src" "module R; import Missing; public function Main() returns int { return Missing.F(); }"
foreach ($bad in @("empty", "truncated", "unclosed", "dup", "missingmod")) {
    $c = Invoke-Native $Xc "`"$bad.src`" -o `"$bad.exe`"" $Work
    $clean = ($c.Exit -eq 1) -and (($c.Err + $c.Out) -match "error X") -and (-not (Test-Path (Join-Path $Work "$bad.exe")))
    Add-Result "malformed-$bad" $clean ("xc exit {0}, diagnostic emitted, no exe" -f $c.Exit)
}

# 6c. UTF-8 BOM and non-ASCII text (Persian/Cyrillic) must be accepted.
[System.IO.File]::WriteAllText((Join-Path $Work "bom.src"),
    "module Bom; public function Main() returns int { return 3; }`n",
    (New-Object System.Text.UTF8Encoding($true)))
Test-Compile-Run "utf8-bom" @("bom.src") 3
$persian = -join ([char[]](0x0633, 0x0644, 0x0627, 0x0645))
if ($persian.Length -ne 4) { throw "test setup error: Persian sample string was not built (length $($persian.Length))" }
[System.IO.File]::WriteAllText((Join-Path $Work "unicode.src"),
    "module Unicode; // $persian`npublic function Main() returns int { return 5; }`n",
    (New-Object System.Text.UTF8Encoding($false)))
Test-Compile-Run "unicode-comment" @("unicode.src") 5

# 6d. Scale: 300 functions in one module.
$big = New-Object System.Text.StringBuilder
[void]$big.AppendLine("module Big;")
for ($i = 0; $i -lt 300; $i++) {
    [void]$big.AppendLine(("private function F{0}(int v) returns int {{ return v + {1}; }}" -f $i, ($i % 7)))
}
$calls = (0..59 | ForEach-Object { "int r$_ = F$_($_)" }) -join "; "
[void]$big.AppendLine("public function Main() returns int { $calls; return r0 + r1 + 39; }")
Set-Content -Path (Join-Path $Work "big.src") -Value $big.ToString() -Encoding ascii
Test-Compile-Run "scale-300-functions" @("big.src") 41

# 7. Missing input file.
$c = Invoke-Native $Xc "`"does_not_exist.src`"" $Work
Add-Result "missing-input" ($c.Exit -eq 3) ("xc exit {0}, expected 3" -f $c.Exit)

# 8. Usage error.
$c = Invoke-Native $Xc "--no-such-option" $Work
Add-Result "bad-option" ($c.Exit -eq 2) ("xc exit {0}, expected 2" -f $c.Exit)

$failed = @($results | Where-Object { -not $_.Ok }).Count
Write-Host ""
Write-Host ("xc e2e: {0} passed, {1} failed, {2} total" -f ($results.Count - $failed), $failed, $results.Count)
Write-Host "work dir: $Work"
if ($failed -ne 0) { exit 1 }
exit 0
