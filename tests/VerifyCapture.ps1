param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',
    [switch]$Warp
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root "x64\$Configuration\VertexShader.exe"
if (!(Test-Path -LiteralPath $exe)) {
    throw "Build $Configuration|x64 before running this check."
}

$adapter = if ($Warp) { 'warp' } else { 'default' }
$folder = Join-Path $root "obj\captures\$Configuration\$adapter"
New-Item -ItemType Directory -Force -Path $folder | Out-Null
$log = Join-Path $folder 'capture.log'
$options = if ($Warp) { '--warp --capture' } else { '--capture' }
$process = Start-Process -FilePath $exe -ArgumentList $options -WorkingDirectory $folder -WindowStyle Hidden -RedirectStandardError $log -PassThru -Wait
if ($process.ExitCode -ne 0 -or (Get-Item -LiteralPath $log).Length -ne 0) {
    throw "Capture failed ($($process.ExitCode)). $(Get-Content -LiteralPath $log -Raw)"
}

function Assert-CapturePixel($bitmap, $x, $y, $r, $g, $b) {
    $color = $bitmap.GetPixel($x, $y)
    # Allow for rounding differences between adapters.
    if ([Math]::Abs($color.R - $r) -gt 3 -or
        [Math]::Abs($color.G - $g) -gt 3 -or
        [Math]::Abs($color.B - $b) -gt 3) {
        throw "Unexpected color at ($x, $y). Expected ($r, $g, $b), got $color."
    }
}

foreach ($mode in 'color', 'combined', 'uv') {
    $image = [System.Drawing.Bitmap]::new((Join-Path $folder "$mode.bmp"))
    try {
        if ($image.Width -ne 960 -or $image.Height -ne 640) { throw "Unexpected $mode size." }
        Assert-CapturePixel $image 0 0 11 17 32
        switch ($mode) {
            'color' {
                # Front, right and top faces.
                Assert-CapturePixel $image 325 275 37 200 232
                Assert-CapturePixel $image 564 304 192 114 246
                Assert-CapturePixel $image 445 192 255 150 138
            }
            'combined' {
                # Dark and light tiles on the front face.
                Assert-CapturePixel $image 325 275 27 145 168
                Assert-CapturePixel $image 458 275 57 194 249
            }
            'uv' {
                # On the front face, U increases to the right and V downwards.
                Assert-CapturePixel $image 325 275 68 56 0
                Assert-CapturePixel $image 458 275 208 21 0
                Assert-CapturePixel $image 325 400 52 181 0
            }
        }
    } finally {
        $image.Dispose()
    }
    Write-Output "PASS  $Configuration  $adapter  $mode"
}
