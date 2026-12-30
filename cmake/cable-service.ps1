#requires -RunAsAdministrator
[CmdletBinding(DefaultParameterSetName='Install')]
param(
    [Parameter(Mandatory, ParameterSetName='Install')][string]$Executable,
    [Parameter(Mandatory, ParameterSetName='Install')][ValidatePattern('^[0-9A-Fa-f]{64}$')][string]$Sha256,
    [Parameter(Mandatory, ParameterSetName='Remove')][switch]$Remove,
    [string]$Owner
)
$ErrorActionPreference = 'Stop'
if (![Environment]::Is64BitProcess) { throw 'Use 64-bit PowerShell.' }
$sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
if ($Owner -and $Owner -ne $sid) { throw 'Elevation changed the Windows user.' }
$name = 'VstConnectorCables'
$folder = Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'VST Connector Cables'
$binary = Join-Path $folder 'CableService.exe'
$image = "`"$binary`" --cable-engine $sid"
$key = 'HKLM:\SOFTWARE\VstConnectorCables'
function ServiceCommand {
    & "$env:SystemRoot\System32\sc.exe" @args
    if ($LASTEXITCODE) { throw "sc.exe failed ($LASTEXITCODE)" }
}
function RemoveCables {
    if ((Get-Item -LiteralPath $folder).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Unexpected service folder' }
    if ((Get-ItemProperty -LiteralPath $key).OwnerSid -ne $sid) { throw 'Different service owner' }
    $service = Get-CimInstance Win32_Service -Filter "Name='$name'"
    if ($service) {
        if ($service.PathName -ne $image) { throw 'Different service executable' }
        Stop-Service -Name $name
        ServiceCommand delete $name
    }
    Remove-Item -LiteralPath $key -Recurse
    if (Test-Path -LiteralPath $binary) { Remove-Item -LiteralPath $binary }
    [IO.Directory]::Delete($folder)
}
if ($Remove) {
    RemoveCables
    return
}
if ((Get-FileHash -LiteralPath $Executable).Hash -ne $Sha256) { throw 'Unexpected source SHA256' }
if (Get-Service $name -ErrorAction SilentlyContinue) {
    $current = Get-CimInstance Win32_Service -Filter "Name='$name'"
    if ($current.PathName -ne $image -or $current.StartName -ne 'NT AUTHORITY\LocalService' -or
        (Get-ItemProperty -LiteralPath $key).OwnerSid -ne $sid) { throw 'Different service installation' }
    if ((Get-Item -LiteralPath $folder).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Unexpected service folder' }
    $temp = Join-Path $folder ([guid]::NewGuid().ToString('N'))
    $old = "$temp.old"
    $service = Get-Service $name
    $running = $service.Status -eq 'Running'
    $replace = !(Test-Path -LiteralPath $binary) -or (Get-FileHash -LiteralPath $binary).Hash -ne $Sha256
    $swapped = $false
    try {
        if ($replace) {
            [IO.File]::Copy($Executable, $temp)
            $acl = Get-Acl -LiteralPath $temp
            $acl.SetOwner([Security.Principal.SecurityIdentifier]::new('S-1-5-32-544'))
            Set-Acl -LiteralPath $temp -AclObject $acl
            if ((Get-FileHash -LiteralPath $temp).Hash -ne $Sha256) { throw 'Unexpected service SHA256' }
            if ($running) { Stop-Service $name }
            if (Test-Path -LiteralPath $binary) { [IO.File]::Replace($temp,$binary,$old) }
            else { [IO.File]::Move($temp,$binary) }
            $swapped = $true
        }
        Set-Service -Name $name -StartupType Automatic
        $service.Refresh()
        if ($service.Status -ne 'Running') { $service.Start([string[]]@('check')) }
        $service.WaitForStatus('Running', [TimeSpan]::FromSeconds(15))
        if ((Get-FileHash -LiteralPath $binary).Hash -ne $Sha256) { throw 'Service verification failed' }
        $null = New-ItemProperty -LiteralPath $key -Name Build -Value $Sha256 -PropertyType String -Force
    } catch {
        if ($swapped) {
            Stop-Service $name -ErrorAction SilentlyContinue
            if (Test-Path -LiteralPath $old) { [IO.File]::Replace($old,$binary,$temp) }
            else { Remove-Item -LiteralPath $binary }
        }
        if ($running) { Start-Service $name }
        throw
    } finally {
        if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp }
    }
    if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old }
    return
}
if ((Test-Path -LiteralPath $folder) -or (Test-Path -LiteralPath $key)) {
    throw 'Existing cable service, key or folder. Remove the old installation first.'
}
$null = New-Item -ItemType Directory -Path $folder
try {
    $acl = Get-Acl -LiteralPath $folder
    $acl.SetSecurityDescriptorSddlForm('O:BAD:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)(A;OICI;FRFX;;;LS)')
    Set-Acl -LiteralPath $folder -AclObject $acl
    [IO.File]::Copy($Executable, $binary)
    $acl = Get-Acl -LiteralPath $binary
    $acl.SetOwner([Security.Principal.SecurityIdentifier]::new('S-1-5-32-544'))
    Set-Acl -LiteralPath $binary -AclObject $acl
    if ((Get-FileHash -LiteralPath $binary).Hash -ne $Sha256) { throw 'Unexpected service SHA256' }
    $null = New-Item -Path $key
    $null = New-ItemProperty -LiteralPath $key -Name OwnerSid -Value $sid -PropertyType String
    $null = New-ItemProperty -LiteralPath $key -Name Build -Value $Sha256 -PropertyType String
    # Protect the leaf first: locking the parent removes its old inheritable grants.
    $null = New-Item -Path "$key\Data"
    foreach ($item in "$key\Data",$key) {
        # Windows PowerShell 5.1 loses the registry provider with Get-Acl -LiteralPath.
        $acl = Get-Acl -Path $item
        $access = if ($item -eq $key) { 'KR' } else { '0x0002001B' }
        $acl.SetSecurityDescriptorSddlForm("O:BAD:P(A;;KA;;;SY)(A;;KA;;;BA)(A;;KR;;;LS)(A;;$access;;;$sid)")
        Set-Acl -Path $item -AclObject $acl
    }
    $credential = [PSCredential]::new('NT AUTHORITY\LocalService', [securestring]::new())
    $null = New-Service -Name $name -DisplayName 'VST Connector Cables' -BinaryPathName $image `
        -Credential $credential -DependsOn AudioEndpointBuilder -StartupType Manual `
        -Description 'Keeps VST Connector virtual audio devices available independently of the effects host.'
    $service = Get-Service -Name $name
    $service.Start([string[]]@('check'))
    $service.WaitForStatus('Running', [TimeSpan]::FromSeconds(15))
    # sc.exe cannot reliably express the final SC_ACTION_NONE on all Windows versions.
    if (!('VstCableRecovery' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
public static class VstCableRecovery {
    [StructLayout(LayoutKind.Sequential)]
    struct Failure { public uint reset; public IntPtr reboot, command; public uint count; public IntPtr actions; }
    [DllImport("advapi32.dll", SetLastError=true)]
    static extern bool ChangeServiceConfig2W(IntPtr service, int level, ref Failure info);
    public static void Set(IntPtr handle) {
        var actions = GCHandle.Alloc(new int[] {1,2000, 1,5000, 1,30000, 0,0}, GCHandleType.Pinned);
        try {
            var f = new Failure {reset=600, count=4, actions=actions.AddrOfPinnedObject()};
            if (!ChangeServiceConfig2W(handle, 2, ref f)) throw new Win32Exception();
        } finally { actions.Free(); }
    }
}
'@
    }
    $handle = $service.ServiceHandle
    try { [VstCableRecovery]::Set($handle.DangerousGetHandle()) } finally { $handle.Dispose() }
    ServiceCommand failureflag $name 1
    Set-Service -Name $name -StartupType Automatic
    Get-CimInstance Win32_Service -Filter "Name='$name'" | Select-Object Name, StartName, State, StartMode, ProcessId, PathName
} catch {
    Write-Warning $_.Exception.Message
    if ((Test-Path -LiteralPath $key) -and (Test-Path -LiteralPath $binary)) { RemoveCables }
    else {
        if (Test-Path -LiteralPath $binary) { Remove-Item -LiteralPath $binary }
        [IO.Directory]::Delete($folder)
    }
    throw
}
