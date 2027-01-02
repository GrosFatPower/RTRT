# Build the Windows x64 Sunlit Colonnade playtest and verify the extracted ZIP.
param(
    [string]$OutputDir = "Dist",
    [switch]$SkipBuild,
    [switch]$SkipTests,
    [switch]$NoVerify
)

$ErrorActionPreference = "Stop"
Set-Location (Join-Path $PSScriptRoot "..")
$destination = (New-Item -ItemType Directory -Force -Path $OutputDir).FullName
$name = "HumorlessHal-SunlitColonnade-win64"

if (!$SkipBuild) {
    & cmake -S . -B Build -DBUILD_TESTING=ON
    if ($LASTEXITCODE) { throw "CMake configuration failed." }
    $targets = @("HalPlaytest")
    if (!$SkipTests) { $targets += "HalUnitTests" }
    & cmake --build Build --config Release --target $targets
    if ($LASTEXITCODE) { throw "Build failed. HalPlaytest requires MSVC x64, Slang and RTRT_SHIPPING=OFF." }
}

if (!$SkipTests) {
    & ctest --test-dir Build -C Release -R "^UnitHumorlessHal$" --no-tests=error --output-on-failure
    if ($LASTEXITCODE) { throw "Humorless Hal unit tests failed." }
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$temp = Join-Path (Resolve-Path Build).Path ("Hal-" + [guid]::NewGuid().ToString("N").Substring(0, 12))
$stage = Join-Path $temp $name
$archive = Join-Path $temp "$name.zip"
try {
    & cmake --install Build --config Release --component HalPlaytest --prefix $stage | Out-Null
    if ($LASTEXITCODE) { throw "Playtest installation failed." }
    foreach ($file in @("HumorlessHal.exe", "msvcp140.dll", "vcruntime140.dll", "slang.dll",
        "Shaders/Slang/Deferred/Lighting.slang", "Config/GameplayConfig.json",
        "Assets/Environments/Colonnade/Colonnade_Floor.glb", "Assets/CREDITS_LICENSES.json")) {
        if (!(Test-Path -LiteralPath (Join-Path $stage $file))) { throw "Missing playtest file $file" }
    }
    if (Test-Path (Join-Path $stage "Assets/Greybox")) { throw "Unexpected greybox maps." }

    Write-Host "Creating $name.zip..."
    [IO.Compression.ZipFile]::CreateFromDirectory($stage, $archive, [IO.Compression.CompressionLevel]::Fastest, $true)
    if (!$NoVerify) {
        Write-Host "Testing the extracted game with 30 hidden frames..."
        $verify = Join-Path $temp "Extracted game"
        [IO.Compression.ZipFile]::ExtractToDirectory($archive, $verify)
        $exe = Join-Path $verify "$name/HumorlessHal.exe"
        $start = New-Object System.Diagnostics.ProcessStartInfo
        $start.FileName = $exe
        $start.WorkingDirectory = $verify
        $start.Arguments = "--smoke-frames 30"
        $start.UseShellExecute = $false
        $start.EnvironmentVariables["PATH"] = "$env:SystemRoot\System32;$env:SystemRoot"
        $process = [Diagnostics.Process]::Start($start)
        try {
            if (!$process.WaitForExit(180000)) {
                $process.Kill()
                $process.WaitForExit()
                throw "Playtest launch timed out."
            }
            if ($process.ExitCode -ne 0) { throw "Playtest failed with exit code $($process.ExitCode)." }
        } finally {
            $process.Dispose()
        }
    }

    $output = Join-Path $destination "$name.zip"
    Move-Item -LiteralPath $archive -Destination $output -Force
    Write-Host "Ready to share $output ($([math]::Round((Get-Item $output).Length / 1MB)) MiB)"
} finally {
    if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
}
