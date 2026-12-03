# SPDX-License-Identifier: MIT
# Opt-in compile check: tools/win1 dotnet <worktree> --dirty native/services/repl/tests/win1-build.proj
# Uses only the Windows runner's provisioned toolchain. Does not run a game, built test executable, or DLL.
$ErrorActionPreference = 'Stop'
$Source = (Resolve-Path "$PSScriptRoot\..\..\..\..").Path
$Lane = Split-Path $Source -Leaf
$Output = "C:\kiln-runner\jobs\$Lane\repl-native-$([guid]::NewGuid().ToString('N'))"
try {
    $Llvm = Get-Item 'C:\kiln-runner\sdk\llvm-*' | Where-Object { Test-Path "$($_.FullName)\bin\clang-cl.exe" } | Sort-Object Name | Select-Object -Last 1
    $Xwin = Get-Item 'C:\kiln-runner\sdk\xwin-*' | Where-Object { Test-Path "$($_.FullName)\crt\include" } | Sort-Object Name | Select-Object -Last 1
    if (-not $Llvm -or -not $Xwin) { throw 'runner-provisioned LLVM or xwin SDK is missing' }
    $Cm = (Get-Item "$env:ProgramFiles\Microsoft Visual Studio\*\*\Common7\IDE\CommonExtensions\Microsoft\CMake" |
        Sort-Object FullName | Select-Object -Last 1).FullName
    if (-not $Cm) { throw 'runner-provisioned Visual Studio CMake is missing' }
    $env:Path = "$($Llvm.FullName)\bin;$Cm\CMake\bin;$Cm\Ninja;C:\Program Files\Git\bin;" + $env:Path
    foreach ($Name in 'INCLUDE','LIB','LIBPATH','VCToolsInstallDir','VCINSTALLDIR','WindowsSdkDir','CFLAGS','CXXFLAGS','LDFLAGS') {
        Remove-Item "Env:\$Name" -ErrorAction SilentlyContinue
    }
    $env:XWIN_ROOT = $Xwin.FullName
    $env:KILN_OUT = $Output
    New-Item -ItemType Directory -Force $Output | Out-Null
    # Windows PowerShell 5 represents native stderr as ErrorRecords; keep it in the log and judge the exit code.
    $ErrorActionPreference = 'Continue'
    cmake -S "$Source\native" -B "$Output\cmake" -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$Source\native\cmake\clang-cl-xwin.cmake" -DCMAKE_BUILD_TYPE=Release -Wno-author -Wno-deprecated *> "$Output\configure.log"
    if ($LASTEXITCODE -ne 0) { Get-Content "$Output\configure.log" | ForEach-Object { "error configure: $_" }; exit 1 }
    cmake --build "$Output\cmake" --target kiln-repl repl-host-test repl-gate-test repl-watch-test repl-client-test repl-rxtrack-test repl-track-test -j 16 *> "$Output\build.log"
    if ($LASTEXITCODE -ne 0) { Get-Content "$Output\build.log" | ForEach-Object { "error build: $_" }; exit 1 }
    $Hash = (Get-FileHash "$Output\cmake\bin\services\kiln-repl.dll" -Algorithm SHA256).Hash.ToLowerInvariant()
    Write-Output "Passed! kiln-repl DLL and six affected Windows test targets compiled; DLL sha256=$Hash; no executable or DLL run"
} catch {
    Write-Output "error win1 REPL compile: $_"
    exit 1
} finally {
    if (Test-Path $Output) { Remove-Item -Recurse -Force $Output }
}
