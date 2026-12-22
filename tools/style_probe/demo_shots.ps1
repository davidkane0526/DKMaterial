# Temporary: screenshots of the Win32 demo with the glass style off and on (dark, light).
param([string]$Exe, [string]$Out)
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class W {
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
}
"@
[W]::SetProcessDPIAware() | Out-Null
New-Item -ItemType Directory -Force $Out | Out-Null
# A busy backdrop: black, white and coloured blocks behind the demo window.
Add-Type -AssemblyName System.Windows.Forms
$bg = New-Object System.Windows.Forms.Form
$bg.FormBorderStyle = 'None'; $bg.StartPosition = 'Manual'; $bg.Location = New-Object System.Drawing.Point(0,0)
$bg.Size = New-Object System.Drawing.Size(1100, 800); $bg.TopMost = $true
$bg.Add_Paint({ param($s, $e)
  $g = $e.Graphics
  $cols = @('Black','White','Crimson','ForestGreen','RoyalBlue','Gold','Black','White')
  for ($i = 0; $i -lt 8; $i++) {
    $b = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromName($cols[$i]))
    $g.FillRectangle($b, ($i % 4) * 275, [math]::Floor($i / 4) * 400, 275, 400)
  }
  $f = New-Object System.Drawing.Font('Segoe UI', 18)
  for ($y = 20; $y -lt 800; $y += 34) { $g.DrawString('The quick brown fox jumps over the lazy dog 0123456789', $f, [System.Drawing.Brushes]::Gray, 10, $y) }
})
$bg.Show(); [System.Windows.Forms.Application]::DoEvents()
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 100 -and $h -eq [IntPtr]::Zero; $i++) {
  Start-Sleep -Milliseconds 200
  $h = [W]::FindWindow('DKMaterialWin32DemoWindow', [NullString]::Value)
  if ($h -eq [IntPtr]::Zero) { $p.Refresh(); $h = $p.MainWindowHandle }
}
Write-Host "demo window: $h"
if ($h -eq [IntPtr]::Zero) { throw 'demo window not found' }
[W]::SetWindowPos($h, [IntPtr](-1), 60, 40, 0, 0, 0x0001) | Out-Null
[W]::SetForegroundWindow($h) | Out-Null
function Shot($name) {
  Start-Sleep -Milliseconds 1500
  [System.Windows.Forms.Application]::DoEvents()
  $r = New-Object W+RECT; [W]::GetWindowRect($h, [ref]$r) | Out-Null
  $bmp = New-Object System.Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)
  $bmp.Save((Join-Path $Out "$name.png"))
  $g.Dispose(); $bmp.Dispose()
}
function Key($vk) { [W]::PostMessage($h, 0x0100, [IntPtr]$vk, [IntPtr]0) | Out-Null }
Shot 'demo_dark_off'
Key 0x47; Shot 'demo_dark_on'
Key 0x44; Shot 'demo_light_on'
Key 0x47; Shot 'demo_light_off'
Key 0x38; Key 0x47; Shot 'demo_light_on_m8'
# Material alone (UI hidden), mode 3, over the busy backdrop.
Key 0x33; Key 0x48; Key 0x47; Shot 'bare_light_off'
Key 0x47; Shot 'bare_light_on'
Key 0x44; Shot 'bare_dark_on'
Key 0x47; Shot 'bare_dark_off'
Key 0x47; Key 0x43; Shot 'bare_dark_card'
Key 0x44; Shot 'bare_light_card'
Key 0x48; Shot 'demo_light_card_ui'
# Glass thickness (bevel: rim light + edge refraction), card off, UI hidden then shown.
Key 0x43; Key 0x54; Shot 'demo_light_thick_ui'
Key 0x48; Shot 'bare_light_thick'
Key 0x44; Shot 'bare_dark_thick'
Key 0x48; Shot 'demo_dark_thick_ui'
Stop-Process -Id $p.Id -Force
$bg.Close()
