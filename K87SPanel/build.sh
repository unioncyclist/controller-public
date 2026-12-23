#!/usr/bin/env bash
# Build the panel app. The .NET 8 SDK is installed per-user here (no admin).
set -euo pipefail
export DOTNET_ROOT="${DOTNET_ROOT:-$LOCALAPPDATA/Microsoft/dotnet}"
export PATH="$DOTNET_ROOT:$PATH"
export DOTNET_CLI_TELEMETRY_OPTOUT=1
cd "$(dirname "$0")"
dotnet build K87SPanel.sln -c "${1:-Debug}" --nologo
