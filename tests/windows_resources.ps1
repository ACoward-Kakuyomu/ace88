param(
    [Parameter(Mandatory)][string]$Executable,
    [Parameter(Mandatory)][string]$Version
)

$ErrorActionPreference = 'Stop'
$pe = [IO.BinaryReader]::new([IO.File]::OpenRead($Executable))
try {
    # The PE optional header stores Subsystem at offset 68 in PE32 and PE32+.
    $pe.BaseStream.Position = 0x3C
    $header = $pe.ReadInt32()
    $pe.BaseStream.Position = $header + 4 + 20 + 68
    if ($pe.ReadUInt16() -ne 2) {
        throw 'ace88.exe must use the Windows GUI subsystem.'
    }
} finally {
    $pe.Dispose()
}

$file = [Diagnostics.FileVersionInfo]::GetVersionInfo($Executable)
$fixedFile = $file.FileMajorPart, $file.FileMinorPart, $file.FileBuildPart, $file.FilePrivatePart -join '.'
$fixedProduct = $file.ProductMajorPart, $file.ProductMinorPart, $file.ProductBuildPart, $file.ProductPrivatePart -join '.'
if ($Version -notmatch '^\d+\.\d+\.\d+$' -or
    $file.FileVersion -ne $Version -or $file.ProductVersion -ne $Version -or
    $fixedFile -ne "$Version.0" -or $fixedProduct -ne "$Version.0" -or
    $file.ProductName -cne 'ace88' -or $file.OriginalFilename -cne 'ace88.exe' -or
    $file.LegalCopyright -cnotmatch '\bACoward$') {
    throw "Missing or incorrect ace88 version information: $file"
}

Add-Type @"
using System.Runtime.InteropServices;

public static class WindowsIconResource {
    [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
    public static extern uint ExtractIconEx(string path, int index, System.IntPtr large,
                                            System.IntPtr small, uint count);
}
"@

if ([WindowsIconResource]::ExtractIconEx($Executable, -1, [IntPtr]::Zero, [IntPtr]::Zero, 0) -ne 1) {
    throw 'Windows Shell did not find the ace88 icon group in the executable.'
}

$invalidOptions = @{
    '--lang fr' = '--lang must be auto, ja or en'
    '--lang' = 'Missing value for option --lang'
    '--invalid-test-option' = '--invalid-test-option'
    '--renderer' = 'Missing value for option --renderer'
    '--renderer invalid' = '--renderer must be direct3d11 or software'
}
foreach ($arg in @('--help') + $invalidOptions.Keys) {
    $info = [Diagnostics.ProcessStartInfo]::new($Executable, $arg)
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $process = [Diagnostics.Process]::Start($info)
    try {
        if (!$process.WaitForExit(5000)) {
            $process.Kill()
            throw "ace88.exe did not exit for $arg"
        }
        $output = $process.StandardOutput.ReadToEnd()
        $diagnostic = $process.StandardError.ReadToEnd()
        if ($arg -eq '--help') {
            if ($process.ExitCode -ne 0 -or $output -notmatch 'Usage: ace88' -or
                $output -notmatch '--renderer direct3d11\|software' -or $diagnostic) {
                throw 'ace88.exe --help must write usage to stdout and exit successfully.'
            }
        } elseif ($process.ExitCode -ne 1 -or !$diagnostic.Contains($invalidOptions[$arg]) -or $output) {
            throw "ace88.exe must report the error for '$arg' on stderr and exit with code 1."
        }
    } finally {
        $process.Dispose()
    }
}

# SDL resolves the ROM directory from the executable, so isolate it from local ROM sets.
$isolated = Join-Path ([IO.Path]::GetTempPath()) ('ace88-cli-' + [guid]::NewGuid().ToString('N'))
$null = [IO.Directory]::CreateDirectory($isolated)
$copy = Join-Path $isolated 'ace88.exe'
$dll = Join-Path $isolated 'SDL3.dll'
try {
    Copy-Item -LiteralPath $Executable -Destination $copy
    Copy-Item -LiteralPath (Join-Path ([IO.Path]::GetDirectoryName($Executable)) 'SDL3.dll') -Destination $dll
    $info = [Diagnostics.ProcessStartInfo]::new($copy, '--lang ja --clock 8')
    $info.UseShellExecute = $false
    $info.RedirectStandardError = $true
    $process = [Diagnostics.Process]::Start($info)
    try {
        if (!$process.WaitForExit(5000)) {
            $process.Kill()
            $process.WaitForExit()
            throw 'Automatic ROM discovery must exit without a modal dialog when stderr is redirected.'
        }
        if ($process.ExitCode -ne 1 -or $process.StandardError.ReadToEnd() -notmatch 'No ROM found') {
            throw 'Missing ROMs must produce a diagnostic on stderr and exit with code 1.'
        }
    } finally {
        $process.Dispose()
    }
} finally {
    [IO.File]::Delete($copy)
    [IO.File]::Delete($dll)
    [IO.Directory]::Delete($isolated)
}
