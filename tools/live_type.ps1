# tools/live_type.ps1 <team|all> <text> - brings Deadlock to the front and
# sends a chat line as a player would: Enter opens the team chat, Shift+Enter
# the chat to everyone, then the text, then Enter. Run on the desktop's
# session (tools/live.ps1 type starts it there).
param(
    [Parameter(Mandatory = $true)][ValidateSet('team', 'all')][string]$To,
    [Parameter(Mandatory = $true)][string]$Text
)
$ErrorActionPreference = 'Stop'
Add-Type -Namespace Native -Name Typing -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public System.IntPtr dwExtraInfo; }
[StructLayout(LayoutKind.Explicit, Size = 40)] public struct INPUT { [FieldOffset(0)] public uint type; [FieldOffset(8)] public KEYBDINPUT ki; }
[DllImport("user32.dll", SetLastError = true)] public static extern uint SendInput(uint n, INPUT[] inputs, int size);
[DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint mapType);
[DllImport("user32.dll")] public static extern System.IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(System.IntPtr w);
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(System.IntPtr w, System.IntPtr pid);
[DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
[DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
static uint One(ushort vk, ushort scan, uint flags) {
    INPUT[] i = new INPUT[1];
    i[0].type = 1;   // INPUT_KEYBOARD
    i[0].ki.wVk = vk;
    i[0].ki.wScan = scan;
    i[0].ki.dwFlags = flags;
    return SendInput(1, i, System.Runtime.InteropServices.Marshal.SizeOf(typeof(INPUT)));
}
// A key by its virtual-key code, with its scan code (the game's raw input reads it).
public static void Key(ushort vk, bool up) { One(vk, (ushort)MapVirtualKey(vk, 0), up ? 2u : 0u); }
// A character, as text (KEYEVENTF_UNICODE): what a text box receives.
public static void Char(char c) { One(0, c, 4u); One(0, c, 4u | 2u); }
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
[Native.Typing]::Front($game.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 300
$enter = [uint16]0x0D; $shift = [uint16]0x10
if ($To -eq 'all') { [Native.Typing]::Key($shift, $false) }
[Native.Typing]::Key($enter, $false); Start-Sleep -Milliseconds 60; [Native.Typing]::Key($enter, $true)
if ($To -eq 'all') { [Native.Typing]::Key($shift, $true) }
Start-Sleep -Milliseconds 400   # the chat box opens
foreach ($c in $Text.ToCharArray()) { [Native.Typing]::Char($c); Start-Sleep -Milliseconds 15 }
Start-Sleep -Milliseconds 150
[Native.Typing]::Key($enter, $false); Start-Sleep -Milliseconds 60; [Native.Typing]::Key($enter, $true)
