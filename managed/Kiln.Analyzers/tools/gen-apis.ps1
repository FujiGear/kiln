# SPDX-License-Identifier: MIT
# Windows-native equivalent of gen-apis.sh. Builds every managed service, then regenerates the Roslyn API tables.
# Run on win1 through tools/win1-native with KILN_NATIVE_TEST_SUITE=apis (check) or apis-generate (write).
param([switch]$Check)
$ErrorActionPreference = 'Stop'
# Match tools/win1 dotnet: win1 installs Python as `python`, not the Windows Store's `python3` alias.
if (-not $env:KilnPython) { $env:KilnPython = 'python' }
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$out = if ($env:KILN_OUT) { Join-Path $env:KILN_OUT 'analyzers' } else { Join-Path $repo '.out/analyzers' }
$stage = Join-Path $out 'apiscan-stage'
$xmlStage = Join-Path $out 'xml-stage'
foreach ($dir in @($stage, $xmlStage)) {
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    New-Item -ItemType Directory -Force $dir | Out-Null
}
# Include the other gated root assemblies too so the returned XML can feed api_index.py without another build.
$projects = @('Kiln.Api', 'Kiln.Testing', 'Kiln.Game', 'Kiln.TestKit') | ForEach-Object {
    Join-Path $repo "managed/$_/$_.csproj"
}
$projects += @(Get-ChildItem (Join-Path $repo 'managed/services/*/*.csproj') | Sort-Object FullName | ForEach-Object { $_.FullName })
foreach ($project in $projects) {
    # Kiln.Game's legacy GameTypes namespace deliberately conflicts with Kiln.Api's GameTypes class unless aliased.
    # ApiScan scans only Api/Testing/services and references every stage DLL, so keep these extra DLLs out of its stage.
    $buildStage = if ([IO.Path]::GetFileNameWithoutExtension($project) -in @('Kiln.Game', 'Kiln.TestKit')) { $xmlStage } else { $stage }
    $log = & dotnet build $project -c Release -o $buildStage --artifacts-path (Join-Path $out 'dotnet') -v q -nologo -m:16 -nodeReuse:false --disable-build-servers -p:UseSharedCompilation=false 2>&1
    if ($LASTEXITCODE -ne 0) { $log | Select-Object -Last 40 | Write-Output; throw "gen-apis: $project failed to build" }
}
Copy-Item (Join-Path $xmlStage '*.xml') $stage
Write-Output "gen-apis: built $($projects.Count) managed projects"
$dotnetRoot = Split-Path (Get-Command dotnet).Source
$pack = Get-ChildItem (Join-Path $dotnetRoot 'packs/Microsoft.NETCore.App.Ref') -Directory |
    Where-Object { $_.Name -like '10.*' } | Sort-Object { [version]$_.Name } | Select-Object -Last 1
if (-not $pack) { throw 'gen-apis: no Microsoft.NETCore.App.Ref 10.x reference pack found' }
$refs = Join-Path $pack.FullName 'ref/net10.0'
$committed = Join-Path $repo 'managed/Kiln.Analyzers/src/Kiln.Analyzers/KilnApis.g.cs'
$target = if ($Check) { Join-Path $out 'KilnApis.check.cs' } else { $committed }
try {
    & dotnet run --project (Join-Path $PSScriptRoot 'ApiScan/ApiScan.csproj') -c Release --disable-build-servers -p:UseSharedCompilation=false --artifacts-path (Join-Path $out 'dotnet') -- --repo $repo --stage $stage --refs $refs --out $target
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $target)) { throw 'gen-apis: ApiScan failed' }
    if ($Check) {
        if ((Get-FileHash $committed -Algorithm SHA256).Hash -ne (Get-FileHash $target -Algorithm SHA256).Hash) {
            & git --no-pager diff --no-index -- $committed $target | Select-Object -First 60 | Write-Output
            throw 'gen-apis: KilnApis.g.cs is STALE; regenerate and commit it'
        }
        Write-Output 'gen-apis: KilnApis.g.cs is current'
    }
} finally {
    if ($Check -and (Test-Path $target)) { Remove-Item $target }
}
