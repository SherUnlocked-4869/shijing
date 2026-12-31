# 流光界面实机验证辅助：隔离 LOCALAPPDATA / 自动化目录、真实窗口截屏（CopyFromScreen）。
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
if (-not ('ShijingFluidShot' -as [type])) {
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class ShijingFluidShot {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    public struct RECT { public int Left, Top, Right, Bottom; }
}
'@ }

function Capture-FluidWindow {
    param([IntPtr]$Hwnd, [Parameter(Mandatory=$true)][string]$Path)
    [void][ShijingFluidShot]::ShowWindow($Hwnd, 9)
    # 临时置顶，避免其他托盘/通讯类应用抢占前台导致截到别的窗口。
    [void][ShijingFluidShot]::SetWindowPos($Hwnd, [IntPtr](-1), 0, 0, 0, 0, 0x0003)
    [void][ShijingFluidShot]::SetForegroundWindow($Hwnd)
    Start-Sleep -Milliseconds 420
    $r = New-Object ShijingFluidShot+RECT
    [void][ShijingFluidShot]::GetWindowRect($Hwnd, [ref]$r)
    $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size $w, $h))
    $dir = Split-Path -Parent $Path
    if ($dir) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
    $bmp.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
    [void][ShijingFluidShot]::SetWindowPos($Hwnd, [IntPtr](-2), 0, 0, 0, 0, 0x0003)
    Write-Host ("SHOT " + $Path)
}
