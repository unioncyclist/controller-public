#!/usr/bin/env bash
# Run the xUnit v3 tests.
#
# Why not `dotnet test`: the vstest testhost opens its parent process and a named
# pipe, which this Windows sandbox denies (Access denied / UnauthorizedAccessException).
# The xUnit v3 test project is an MTP executable, so running it directly is the same
# test run without the sandboxed IPC. On a normal machine `dotnet test` also works.
set -euo pipefail
export DOTNET_ROOT="${DOTNET_ROOT:-$LOCALAPPDATA/Microsoft/dotnet}"
export PATH="$DOTNET_ROOT:$PATH"
export DOTNET_CLI_TELEMETRY_OPTOUT=1
export TESTINGPLATFORM_TELEMETRY_OPTOUT=1
cd "$(dirname "$0")"
dotnet build tests/K87SPanel.Core.Tests/K87SPanel.Core.Tests.csproj -c Debug --nologo
exec ./tests/K87SPanel.Core.Tests/bin/Debug/net8.0-windows/K87SPanel.Core.Tests.exe "$@"
