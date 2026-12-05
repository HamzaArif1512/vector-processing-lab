$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'benchmark.cpp'
$output = Join-Path $PSScriptRoot 'vectorlab-native.exe'

& g++ -O3 -std=c++17 -fopenmp $source -o $output
if ($LASTEXITCODE -ne 0) {
  throw "Native build failed with exit code $LASTEXITCODE."
}
Write-Output "Built $output"
