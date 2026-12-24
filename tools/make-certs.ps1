# Creates the extender's identity: a private certificate authority, a revocation
# list and the device certificate with its key. Needs openssl (Git for Windows has it).
#
#   powershell -ExecutionPolicy Bypass -File tools\make-certs.ps1 [-Folder path] [-Name text] [-Bits 2048]
#
# The default folder is tools\certs, which git ignores. It holds private keys: never commit it.
param(
    [string]$Folder,
    [string]$Name = 'PiMCX Media Center Extender',
    [int]$Bits = 2048
)
$ErrorActionPreference = 'Stop'
if (-not $Folder) { $Folder = Join-Path $PSScriptRoot 'certs' }
$Folder = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Folder)

$openssl = Get-Command openssl.exe -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source
if (-not $openssl) {
    $openssl = "$env:ProgramFiles\Git\mingw64\bin\openssl.exe", "$env:ProgramFiles\Git\usr\bin\openssl.exe" |
        Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $openssl) { throw 'openssl.exe not found' }
if (Test-Path "$Folder\device.key") { throw "$Folder already holds an identity. Move it away to make a new one; the PC then has to be paired again." }
New-Item -ItemType Directory -Force $Folder | Out-Null

function Invoke-OpenSsl {
    # openssl reports progress on stderr, which must not count as an error
    $ErrorActionPreference = 'Continue'
    & $openssl @args 2>$null
    if ($LASTEXITCODE -ne 0) { throw "openssl $($args[0]) failed" }
}

$device = 'uuid:' + [guid]::NewGuid().ToString()
$root = 'uuid:' + [guid]::NewGuid().ToString()
$config = @"
[req]
distinguished_name = dn
prompt = no
[dn]
CN = PiMCX private CA
[ca_ext]
basicConstraints = critical,CA:TRUE
keyUsage = critical,keyCertSign,cRLSign
subjectKeyIdentifier = hash
[device_ext]
subjectAltName = URI:$device
keyUsage = digitalSignature,nonRepudiation,keyEncipherment,dataEncipherment
extendedKeyUsage = clientAuth,1.3.6.1.4.1.311.10.5.12
authorityKeyIdentifier = keyid
[ca]
default_ca = ca_default
[ca_default]
database = index.txt
crlnumber = crlnumber.txt
default_md = sha256
"@

Push-Location $Folder
try {
    [IO.File]::WriteAllText("$Folder\openssl.cnf", $config)
    [IO.File]::WriteAllText("$Folder\index.txt", '')
    [IO.File]::WriteAllText("$Folder\crlnumber.txt", "01`n")

    Invoke-OpenSsl req -x509 -config openssl.cnf -extensions ca_ext -newkey "rsa:2048" -nodes -sha256 -days 7300 -keyout ca-key.pem -out ca.pem
    Invoke-OpenSsl x509 -in ca.pem -outform DER -out ca.cer
    Invoke-OpenSsl ca -config openssl.cnf -gencrl -keyfile ca-key.pem -cert ca.pem -crldays 7300 -out crl.pem
    Invoke-OpenSsl crl -in crl.pem -outform DER -out ca.crl

    Invoke-OpenSsl req -new -config openssl.cnf -subj '/CN=PiMCX Extender' -newkey "rsa:$Bits" -nodes -keyout device-key.pem -out device.csr
    Invoke-OpenSsl x509 -req -in device.csr -CA ca.pem -CAkey ca-key.pem -set_serial 1 -sha256 -days 7000 -extfile openssl.cnf -extensions device_ext -outform DER -out device.cer
    Invoke-OpenSsl rsa -in device-key.pem -traditional -outform DER -out device.key
    Remove-Item device.csr, device-key.pem, crl.pem
    [IO.File]::WriteAllText("$Folder\device.ini", "Device=$device`r`nRoot=$root`r`nName=$Name`r`n")
} finally {
    Pop-Location
}
"Created $device in $Folder"
"On the Media Center PC, in an administrator command prompt, in the folder with ca.cer and ca.crl:"
"    certutil -addstore Root ca.cer"
"    certutil -addstore CA ca.crl"
