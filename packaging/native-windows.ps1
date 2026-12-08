param(
    [Parameter(Mandatory)][string] $Payload,
    [Parameter(Mandatory)][string] $OutputDirectory,
    [string] $Compiler
)

$ErrorActionPreference = 'Stop'
$bundle = (Resolve-Path -LiteralPath $Payload).Path
$exe = Get-Item -LiteralPath (Join-Path $bundle 'Openit.exe')
$version = $exe.VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+$' -or ([version]$version).Major -lt 3) {
    throw "Expected an OPENiT native release executable with a 3.x or later product version."
}
foreach ($required in 'platforms\qwindows.dll','Qt6Core.dll','Qt6Widgets.dll','licenses\fonts') {
    Get-Item -LiteralPath (Join-Path $bundle $required) | Out-Null
}
if (!$Compiler) {
    $candidate = Get-Command makensis.exe -ErrorAction SilentlyContinue
    $Compiler = if ($candidate) { $candidate.Source } else { Join-Path $env:LOCALAPPDATA 'tauri\NSIS\makensis.exe' }
}
$compilerPath = (Get-Item -LiteralPath $Compiler).FullName
$output = [IO.Directory]::CreateDirectory($OutputDirectory).FullName
$outFile = Join-Path $output "OPENiT-$version-windows-x64-setup.exe"
$scratch = [IO.Directory]::CreateDirectory((Join-Path ([IO.Path]::GetTempPath()) ("openit-installer-" + [guid]::NewGuid().ToString('N')))).FullName
$manifest = Join-Path $scratch 'payload.nsh'
try {
    $entries = @(Get-ChildItem -Recurse -Force -LiteralPath $bundle | Sort-Object FullName)
    if ($entries | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }) {
        throw "The release payload must contain ordinary files and directories."
    }
    # The uninstall inventory is generated from precisely the files included in this installer.
    $commands = [Collections.Generic.List[string]]::new()
    $commands.Add('!macro RemoveRuntime root')
    foreach ($entry in $entries | Where-Object { !$_.PSIsContainer }) {
        $relative = $entry.FullName.Substring($bundle.Length + 1).Replace('$','$$')
        $commands.Add('Delete "${root}\' + $relative + '"')
    }
    foreach ($entry in $entries | Where-Object PSIsContainer | Sort-Object { $_.FullName.Length } -Descending) {
        $relative = $entry.FullName.Substring($bundle.Length + 1).Replace('$','$$')
        $commands.Add('RMDir "${root}\' + $relative + '"')
    }
    $commands.Add('Delete "${root}\uninstall.exe"')
    $commands.Add('Delete "${root}\openit-install.ini"')
    $commands.Add('RMDir "${root}"')
    $commands.Add('!macroend')
    $commands.Add('!macro RecordOwnedFiles root')
    foreach ($entry in $entries | Where-Object { !$_.PSIsContainer }) {
        $relative = $entry.FullName.Substring($bundle.Length + 1).Replace('$','$$')
        $commands.Add('WriteINIStr "${root}\openit-install.ini" "Owned" "' + $relative + '" "1"')
    }
    $commands.Add('!macroend')
    [IO.File]::WriteAllLines($manifest, $commands, [Text.UTF8Encoding]::new($true))
    $sizeKB = [math]::Ceiling((($entries | Where-Object { !$_.PSIsContainer } | Measure-Object Length -Sum).Sum) / 1KB)
    & $compilerPath /V3 "/DAPP_VERSION=$version" "/DPAYLOAD_DIR=$bundle" "/DINVENTORY=$manifest" "/DOUTPUT_FILE=$outFile" "/DINSTALLED_KB=$sizeKB" (Join-Path $PSScriptRoot 'native-windows.nsi')
    if ($LASTEXITCODE) { throw "NSIS exited with code $LASTEXITCODE." }
    Get-Item -LiteralPath $outFile
} finally {
    if (Test-Path -LiteralPath $manifest) { Remove-Item -LiteralPath $manifest }
    [IO.Directory]::Delete($scratch)
}
