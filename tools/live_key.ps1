# tools/live_key.ps1 <key> <ms> - brings Deadlock to the front and holds a key
# down for <ms>, as a keyboard would: SendInput with the key's virtual-key code
# and its scan code, so the game's raw input and GetAsyncKeyState (binds) both
# see it. Run on the desktop's session (tools/live.ps1 stonetest ... key
# starts it there). <key>: one character, "3".
param([Parameter(Mandatory = $true)][string]$Key, [int]$Ms = 2500)
$ErrorActionPreference = 'Stop'
Add-Type -Namespace Native -Name Keys -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public System.IntPtr dwExtraInfo; }
[StructLayout(LayoutKind.Explicit, Size = 40)] public struct INPUT { [FieldOffset(0)] public uint type; [FieldOffset(8)] public KEYBDINPUT ki; }
[DllImport("user32.dll", SetLastError = true)] public static extern uint SendInput(uint n, INPUT[] inputs, int size);
[DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint mapType);
[DllImport("user32.dll")] public static extern short VkKeyScan(char ch);
[DllImport("user32.dll")] public static extern System.IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr w);
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(System.IntPtr w, System.IntPtr pid);
[DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
[DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
public static uint Send(ushort vk, bool up) {
    INPUT[] i = new INPUT[1];
    i[0].type = 1;   // INPUT_KEYBOARD
    i[0].ki.wVk = vk;
    i[0].ki.wScan = (ushort)MapVirtualKey(vk, 0);
    i[0].ki.dwFlags = up ? 2u : 0u;   // KEYEVENTF_KEYUP
    return SendInput(1, i, System.Runtime.InteropServices.Marshal.SizeOf(typeof(INPUT)));
}
public static bool Front(System.IntPtr w) {
    System.IntPtr fg = GetForegroundWindow();
    if (fg == w) return true;
    uint mine = GetCurrentThreadId(), theirs = GetWindowThreadProcessId(fg, System.IntPtr.Zero);
    AttachThreadInput(mine, theirs, true);
    bool ok = SetForegroundWindow(w);
    AttachThreadInput(mine, theirs, false);
    return ok;
}
'@
$game = Get-Process deadlock -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $game) { throw 'no Deadlock window' }
[Native.Keys]::Front($game.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 300
$vk = [uint16]([Native.Keys]::VkKeyScan([char]$Key[0]) -band 0xff)
[Native.Keys]::Send($vk, $false) | Out-Null
Start-Sleep -Milliseconds $Ms
[Native.Keys]::Send($vk, $true) | Out-Null
