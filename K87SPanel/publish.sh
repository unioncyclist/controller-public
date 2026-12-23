#!/usr/bin/env bash
# Publish a self-contained win-x64 folder (no .NET runtime needed on the target).
set -euo pipefail
export DOTNET_ROOT="${DOTNET_ROOT:-$LOCALAPPDATA/Microsoft/dotnet}"
export PATH="$DOTNET_ROOT:$PATH"
export DOTNET_CLI_TELEMETRY_OPTOUT=1
cd "$(dirname "$0")"
dotnet publish src/K87SPanel/K87SPanel.csproj -c Release -r win-x64 --self-contained true \
  -p:PublishSingleFile=false -o dist
echo "published to $(pwd)/dist"
