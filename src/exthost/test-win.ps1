# Match the broker: no inherited environment, three pipes and a short deadline.
$ErrorActionPreference = 'Stop'
function Test-Worker([string]$source, [string]$expected, [string]$binary = 'worker-bin.exe') {
    $p = [Diagnostics.Process]::new()
    $p.StartInfo.FileName = (Resolve-Path $binary).Path
    $p.StartInfo.UseShellExecute = $false
    $p.StartInfo.Environment.Clear()
    $p.StartInfo.RedirectStandardInput = $true
    $p.StartInfo.RedirectStandardOutput = $true
    $p.StartInfo.RedirectStandardError = $true
    try {
        [void]$p.Start()
        $err = $p.StandardError.ReadToEndAsync()
        $out = $p.StandardOutput.ReadToEndAsync()
        # Withhold the request to exercise the relay's watchdog, not the VM budget.
        if ($source) {
            try {
                $p.StandardInput.Write("js`0`0`0`0`0$source")
                $p.StandardInput.Close()
            } catch [IO.IOException] {
                # Startup failed before input; report the actual sandbox error below.
                Write-Host $_.Exception.Message
            }
        }
        if (!$p.WaitForExit(15000)) { $p.Kill(); throw 'worker did not exit' }
        if (![Threading.Tasks.Task]::WaitAll(@($err, $out), 5000)) { throw 'worker left pipes open' }
        Write-Host $err.Result
        if ($err.Result -notmatch 'PASS: AppContainer' -or $p.ExitCode -ne 1 -or
            $out.Result -cne '+' -or $err.Result -notmatch $expected) {
            throw "Expected handshake and $expected; exit $($p.ExitCode)"
        }
    } finally { $p.Dispose() }
}
Copy-Item worker-bin.exe crash-worker.exe
Copy-Item worker-bin.exe.canary crash-worker.exe.canary
try {
    Test-Worker '' 'worker exit \(42\)' 'crash-worker.exe'
} finally {
    Remove-Item crash-worker.exe, crash-worker.exe.canary
}
Test-Worker '' 'worker wait \(258\)'
Test-Worker 'while (true) {}' 'StepExceeded|TimeoutExceeded'
Test-Worker 'let s = "a"; for(let i=0; i<40; i++) s += s; return s;' 'MemoryLimitExceeded'
