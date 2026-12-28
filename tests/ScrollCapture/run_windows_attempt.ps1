# Run from a disposable, maximized browser on the primary Windows display.
# Use -MonitorId separately for repeated captures in one installed App process.
[CmdletBinding(DefaultParameterSetName = 'Capture')]
param(
    [Parameter(Mandatory)] [string] $Root,
    [Parameter(Mandatory, ParameterSetName = 'Capture')] [string] $AttemptId,
    [Parameter(Mandatory, ParameterSetName = 'Capture')] [int] $BrowserId,
    [Parameter(Mandatory, ParameterSetName = 'Capture')] [string] $TestBinary,
    [Parameter(ParameterSetName = 'Capture')] [ValidateRange(1, 1000)] [int] $Retry,
    [Parameter(ParameterSetName = 'Capture')] [int] $DelaySeconds = 5,
    [Parameter(Mandatory, ParameterSetName = 'Monitor')] [int] $MonitorId,
    [Parameter(ParameterSetName = 'Monitor')] [ValidateRange(1, 86400)] [int] $Seconds = 600
)
$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path -LiteralPath $Root).Path
$sampleMs = 200

function Write-ScrollMemory([System.Diagnostics.Process] $Target, [string] $Path, [int] $Limit) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $writer = [IO.StreamWriter]::new([IO.File]::Open($Path, 'CreateNew', 'Write', 'Read'))
    try {
        $writer.AutoFlush = $true
        $writer.WriteLine('elapsed_ms,pid,working_bytes,peak_working_bytes,private_bytes')
        while (-not $Target.HasExited -and $timer.Elapsed.TotalSeconds -lt $Limit) {
            $Target.Refresh()
            if ($Target.HasExited) { break }
            $writer.WriteLine(('{0},{1},{2},{3},{4}' -f $timer.ElapsedMilliseconds, $Target.Id,
                $Target.WorkingSet64, $Target.PeakWorkingSet64, $Target.PrivateMemorySize64))
            Start-Sleep -Milliseconds $sampleMs
        }
    } finally {
        $writer.Dispose()
    }
}

if ($PSCmdlet.ParameterSetName -eq 'Monitor') {
    $target = Get-Process -Id $MonitorId
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
    Write-ScrollMemory $target (Join-Path $Root "memory-$MonitorId-$stamp.csv") $Seconds
    return
}

$plan = Import-Csv -LiteralPath (Join-Path $Root 'windows-matrix.csv')
$row = @($plan | Where-Object attempt_id -CEQ $AttemptId)
if ($row.Count -ne 1 -or $AttemptId -cnotmatch '^(100|125|150)-(Chrome|Edge)-\d\d-[123]$') {
    throw 'Unknown or duplicate first attempt'
}
$row = $row[0]
$folder = Join-Path $Root $AttemptId
if ($Retry) {
    if (-not (Test-Path -LiteralPath (Join-Path $folder 'log'))) { throw 'Missing first attempt' }
    $folder = Join-Path $folder "retry-$Retry"
}
if (Test-Path -LiteralPath $folder) { throw 'Evidence already exists' }
$binary = Get-Item -LiteralPath $TestBinary
if ($binary.Name -ne 'App_MainApplicationTrayMenu.exe') { throw 'Expected the App tray test' }
if (-not (Test-Path -LiteralPath "$env:QT_PATH\bin\Qt6Core.dll")) { throw 'Set QT_PATH first' }

Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class ScrollDesktop {
    [DllImport("wtsapi32.dll")]
    static extern bool WTSQuerySessionInformationW(IntPtr server, int session, int info,
                                                   out IntPtr buffer, out int bytes);
    [DllImport("wtsapi32.dll")] static extern void WTSFreeMemory(IntPtr buffer);
    // WTSINFOEX_LEVEL1 contains LARGE_INTEGER fields, so the union is 8-byte aligned.
    [StructLayout(LayoutKind.Sequential)]
    struct SessionHeader { public int level, padding, session, state, flags; }
    public static bool IsUnlocked() {
        const int CurrentSession = -1, SessionInfoEx = 25, Active = 0, Unlocked = 1;
        IntPtr buffer;
        int bytes;
        if (!WTSQuerySessionInformationW(IntPtr.Zero, CurrentSession, SessionInfoEx, out buffer, out bytes))
            return false;
        try {
            if (bytes < Marshal.SizeOf(typeof(SessionHeader))) return false;
            var info = (SessionHeader)Marshal.PtrToStructure(buffer, typeof(SessionHeader));
            return info.level == 1 && info.session == System.Diagnostics.Process.GetCurrentProcess().SessionId
                && info.state == Active && info.flags == Unlocked;
        } finally { WTSFreeMemory(buffer); }
    }
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr window);
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr window);
    [DllImport("user32.dll")] public static extern IntPtr MonitorFromWindow(IntPtr window, uint flags);
    [DllImport("user32.dll")] public static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    public struct Rect { public int left, top, right, bottom; }
    public struct MonitorInfo { public int size; public Rect monitor, work; public uint flags; }
    public static Rect PrimaryWorkArea(IntPtr window) {
        var info = new MonitorInfo { size = Marshal.SizeOf(typeof(MonitorInfo)) };
        const uint Primary = 1;
        if (!GetMonitorInfo(MonitorFromWindow(window, 0), ref info) || (info.flags & Primary) == 0
                || info.work.left != 0 || info.work.top != 0)
            throw new InvalidOperationException("Expected a primary work area at (0,0)");
        return info.work;
    }
}
'@
Write-Host "Focus the disposable $($row.browser) window on $($row.url) within $DelaySeconds seconds."
Start-Sleep -Seconds $DelaySeconds
$browser = Get-Process -Id $BrowserId
$window = $browser.MainWindowHandle
$expected = if ($row.browser -eq 'Chrome') { 'chrome' } else { 'msedge' }
function Assert-ScrollWindow {
    if (-not [ScrollDesktop]::IsUnlocked()) { throw 'Interactive desktop unavailable' }
    if ($browser.HasExited -or $browser.ProcessName -ne $expected -or $window -eq [IntPtr]::Zero -or
        [ScrollDesktop]::GetForegroundWindow() -ne $window -or -not [ScrollDesktop]::IsZoomed($window) -or
        [ScrollDesktop]::GetDpiForWindow($window) * 100 -ne 96 * [int]$row.scale_percent) {
        throw 'Expected the planned foreground browser, maximized and at the planned DPI'
    }
}
function Save-ScrollWindow([string] $Name) {
    Assert-ScrollWindow
    $context = [ScrollDesktop]::SetThreadDpiAwarenessContext([IntPtr](-4))
    if ($context -eq [IntPtr]::Zero) { throw 'Cannot measure physical pixels' }
    try {
        # A maximized Chromium window can extend outside its visible work area.
        $bounds = [ScrollDesktop]::PrimaryWorkArea($window)
        $image = [Drawing.Bitmap]::new($bounds.right, $bounds.bottom)
        try {
            $graphics = [Drawing.Graphics]::FromImage($image)
            try { $graphics.CopyFromScreen(0, 0, 0, 0, $image.Size) } finally { $graphics.Dispose() }
            Assert-ScrollWindow
            $image.Save((Join-Path $folder $Name), [Drawing.Imaging.ImageFormat]::Png)
        } finally { $image.Dispose() }
    } finally { [void][ScrollDesktop]::SetThreadDpiAwarenessContext($context) }
}

Assert-ScrollWindow
$record = [ordered]@{ revision = $row.revision; attempt_id = (Split-Path $folder -Leaf)
    browser_name = $row.browser; browser = $browser.Path; version = $browser.MainModule.FileVersionInfo.FileVersion
    scale = $row.scale_percent; url = $row.url; binary = $binary.FullName
    sha256 = (Get-FileHash -LiteralPath $binary.FullName).Hash; started = (Get-Date).ToUniversalTime()
    status = 'preflight' }
New-Item -ItemType Directory -Path $folder | Out-Null
try {
    Save-ScrollWindow 'start.png'
    $info = [Diagnostics.ProcessStartInfo]::new()
    $info.FileName = $binary.FullName
    $info.WorkingDirectory = $binary.DirectoryName
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.Arguments = 'scrollCaptureLive -o "' + (Join-Path $folder 'log') + ',txt"'
    $info.EnvironmentVariables['PATH'] = "$env:QT_PATH\bin;$env:PATH"
    foreach ($key in @($info.EnvironmentVariables.Keys)) {
        if ($key -like 'SNAPTRAY_SCROLL_TEST_*') { $info.EnvironmentVariables.Remove($key) }
    }
    $info.EnvironmentVariables['SNAPTRAY_SCROLL_TEST_PID'] = "$BrowserId"
    $info.EnvironmentVariables['SNAPTRAY_SCROLL_TEST_STOP'] = 'public'
    $info.EnvironmentVariables['SNAPTRAY_SCROLL_TEST_EVIDENCE'] = $folder
    Assert-ScrollWindow
    $test = [Diagnostics.Process]::Start($info)
    $record.status = 'running'
    Write-ScrollMemory $test (Join-Path $folder 'memory.csv') 300
    if (-not $test.HasExited) {
        $record.status = 'timeout'
        $test.Kill()
        $test.WaitForExit()
        throw 'Live test timed out'
    }
    $record.exit_code = $test.ExitCode
    $record.status = 'failed'
    if ($test.ExitCode -ne 0) { throw "Qt test failed with exit code $($test.ExitCode)" }
    Save-ScrollWindow 'end.png'
    $record.status = 'needs_review'
} catch {
    $record.failure = $_.Exception.Message
    throw
} finally {
    $record | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $folder 'run.json') -Encoding utf8
    if ($record.status -eq 'preflight') {
        $stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
        Rename-Item -LiteralPath $folder -NewName "preflight-$($record.attempt_id)-$stamp"
    }
}
