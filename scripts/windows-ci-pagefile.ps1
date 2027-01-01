# Gives a Windows build machine more memory to promise: the Blood compiler takes 14 GB for the app and 23 GB
# for 60 test files, a GitHub runner has 16 GB, and past that the compiler stops with arena_out_of_memory.
# Adds a paging file at once, without a restart. Needs an administrator; only for throwaway machines.
#   scripts/windows-ci-pagefile.ps1 [-Drive D:] [-SizeGB 32] [-KeepFreeGB 30]
param([string]$Drive = 'D:', [int]$SizeGB = 32, [int]$KeepFreeGB = 30)
$ErrorActionPreference = 'Stop'

Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;

public static class KsPageFile {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct UnicodeString {
        public ushort Length;
        public ushort MaximumLength;
        [MarshalAs(UnmanagedType.LPWStr)] public string Buffer;
    }
    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    struct TokenPrivilege { public uint Count; public long Luid; public uint Attributes; }

    [DllImport("ntdll.dll")]
    static extern int NtCreatePagingFile(ref UnicodeString name, ref long minimum, ref long maximum, uint priority);
    [DllImport("ntdll.dll")]
    static extern int RtlNtStatusToDosError(int status);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern uint QueryDosDeviceW(string drive, StringBuilder target, uint size);
    [DllImport("kernel32.dll")]
    static extern IntPtr GetCurrentProcess();
    [DllImport("kernel32.dll")]
    static extern bool CloseHandle(IntPtr handle);
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern bool LookupPrivilegeValueW(string system, string name, out long luid);
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool AdjustTokenPrivileges(IntPtr token, bool disableAll, ref TokenPrivilege state, uint size, IntPtr before, IntPtr needed);

    public static void Add(string drive, long bytes) {
        IntPtr token;
        if (!OpenProcessToken(GetCurrentProcess(), 0x28, out token)) throw new Win32Exception();
        try {
            var p = new TokenPrivilege { Count = 1, Attributes = 2 };
            if (!LookupPrivilegeValueW(null, "SeCreatePagefilePrivilege", out p.Luid)) throw new Win32Exception();
            // It also succeeds when it gave nothing; only the last error tells (ERROR_NOT_ALL_ASSIGNED).
            bool ok = AdjustTokenPrivileges(token, false, ref p, 0, IntPtr.Zero, IntPtr.Zero);
            int error = Marshal.GetLastWin32Error();
            if (!ok || error != 0) throw new Win32Exception(error);
        } finally { CloseHandle(token); }
        var device = new StringBuilder(1024);
        if (QueryDosDeviceW(drive, device, 1024) == 0) throw new Win32Exception();
        string path = device + "\\ks-pagefile.sys";
        var name = new UnicodeString { Length = (ushort)(path.Length * 2), MaximumLength = (ushort)(path.Length * 2 + 2), Buffer = path };
        int status = NtCreatePagingFile(ref name, ref bytes, ref bytes, 0);
        if (status != 0) throw new Win32Exception(RtlNtStatusToDosError(status));
    }
}
'@

function Get-CommitLimitGB { [math]::Round((Get-CimInstance Win32_OperatingSystem).TotalVirtualMemorySize / 1MB, 1) }
$free = [math]::Floor((Get-PSDrive $Drive.TrimEnd(':')).Free / 1GB)
$size = [math]::Min($SizeGB, $free - $KeepFreeGB)
if ($size -lt 8) { throw "Drive $Drive has $free GB free: no room for a paging file beside the $KeepFreeGB GB a build needs" }
$before = Get-CommitLimitGB
[KsPageFile]::Add($Drive, [long]$size * 1GB)
Write-Host "Paging file of $size GB on $Drive; memory to promise: $before GB before, $(Get-CommitLimitGB) GB now"
