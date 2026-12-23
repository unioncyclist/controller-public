# Serial capture (115200 8N1). Pass -Port COMx explicitly; COM numbers vary per machine.
#
# Usage (close sscom or any program holding the COM port first):
#   powershell -NoProfile -ExecutionPolicy Bypass -File .\serial_capture.ps1 -Port <COMx> -Seconds 60
#   powershell -NoProfile -ExecutionPolicy Bypass -File .\serial_capture.ps1 -Out ..\..\..\logs\tm1680-cascade.log
#
# Each line gets a timestamp; with -Out the captured lines are also saved to a file.

param(
    [string]$Port = "",
    [int]$Baud = 115200,
    [int]$Seconds = 60,
    [string]$Out = ""
)

if ([string]::IsNullOrWhiteSpace($Port)) {
    Write-Error "Please specify the serial port with -Port (find COMx in Device Manager)."
    exit 2
}

$sp = New-Object System.IO.Ports.SerialPort
$sp.PortName = $Port
$sp.BaudRate = $Baud
$sp.Parity = [System.IO.Ports.Parity]::None
$sp.DataBits = 8
$sp.StopBits = [System.IO.Ports.StopBits]::One
$sp.NewLine = "`r`n"
$sp.ReadTimeout = 500

try {
    $sp.Open()
} catch {
    Write-Error "Cannot open $Port (busy? sscom still open?): $($_.Exception.Message)"
    exit 1
}

Write-Output "== capture $Port @ $Baud for $Seconds s =="
$deadline = (Get-Date).AddSeconds($Seconds)
$lines = New-Object System.Collections.Generic.List[string]

try {
    while ((Get-Date) -lt $deadline) {
        try {
            $line = $sp.ReadLine()
            $entry = "[{0:HH:mm:ss.fff}] {1}" -f (Get-Date), $line
            $lines.Add($entry)
            Write-Output $entry
        } catch [System.TimeoutException] {
            # timeout: keep waiting
        }
    }
} finally {
    $sp.Close()
}

if ($Out -ne "") {
    $dir = Split-Path -Parent $Out
    if (($dir -ne "") -and (-not (Test-Path $dir))) {
        New-Item -ItemType Directory -Path $dir | Out-Null
    }
    $lines | Set-Content -Path $Out -Encoding UTF8
    Write-Output "== saved $($lines.Count) lines to $Out =="
}

Write-Output "== capture done =="
