#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd "$(dirname "$0")" && pwd)"
g++ -O3 -std=c++17 -fopenmp "$script_dir/benchmark.cpp" -o "$script_dir/vectorlab-native"
echo "Built $script_dir/vectorlab-native"
