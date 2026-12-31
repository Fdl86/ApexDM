# Le contrat d'Epic ne permet pas de publier son SDK. Le depot public n'en contient donc qu'une version chiffree
# (dev\epic_sdk.bin ; deps\epic_sdk.bin jusqu'a la 3.9), que GitHub ouvre avec le secret EOS_SDK_KEY au moment de compiler.
#   dev\epic_sdk.ps1 -Pack     chiffre les fichiers utiles de deps\eos\SDK (cle creee dans src\eos_config_local.cle)
#   dev\epic_sdk.ps1 -Unpack   recree deps\eos\SDK (cle : variable EOS_SDK_KEY, sinon le fichier)
param([switch]$Pack, [switch]$Unpack)
$ErrorActionPreference = 'Stop'
$root    = Split-Path $PSScriptRoot -Parent
$sdk     = "$root\deps\eos\SDK"
$bin     = "$root\dev\epic_sdk.bin"
$keyFile = "$root\src\eos_config_local.cle"
$tmp     = "$root\.temp\epic_sdk.zip"
New-Item -ItemType Directory -Force "$root\.temp" | Out-Null
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

function Get-Keys([string]$hex) {
  $hex = "$hex".Trim()
  if ($hex -notmatch '^[0-9a-fA-F]{64}$') { throw 'EOS_SDK_KEY : 64 caracteres hexadecimaux attendus' }
  $key = New-Object byte[] 32
  for ($i = 0; $i -lt 32; $i++) { $key[$i] = [Convert]::ToByte($hex.Substring($i * 2, 2), 16) }
  $sha = [Security.Cryptography.SHA256]::Create()
  @{ Aes = $key; Mac = $sha.ComputeHash($key + [Text.Encoding]::ASCII.GetBytes('mac')) }
}
function New-Aes($k) { $a = [Security.Cryptography.Aes]::Create(); $a.KeySize = 256; $a.Mode = 'CBC'; $a.Padding = 'PKCS7'; $a.Key = $k.Aes; $a }

if ($Pack) {
  if (-not (Test-Path $keyFile)) {
    $b = New-Object byte[] 32
    [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($b)
    [IO.File]::WriteAllText($keyFile, (($b | ForEach-Object { $_.ToString('x2') }) -join ''))
  }
  $k = Get-Keys ([IO.File]::ReadAllText($keyFile))
  if (Test-Path $tmp) { Remove-Item $tmp }
  $z = [IO.Compression.ZipFile]::Open($tmp, 'Create')
  $files = @(Get-ChildItem "$sdk\Include" -Recurse -File) + (Get-Item "$sdk\Bin\EOSSDK-Win64-Shipping.dll", "$sdk\Bin\x64\xaudio2_9redist.dll")
  foreach ($f in $files) { [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $f.FullName, $f.FullName.Substring($sdk.Length + 1).Replace('\', '/'), 'Optimal') }
  $z.Dispose()
  $aes = New-Aes $k; $aes.GenerateIV()
  $plain = [IO.File]::ReadAllBytes($tmp); Remove-Item $tmp
  $body = $aes.IV + $aes.CreateEncryptor().TransformFinalBlock($plain, 0, $plain.Length)
  $hmac = New-Object Security.Cryptography.HMACSHA256 (, $k.Mac)
  [IO.File]::WriteAllBytes($bin, [byte[]]($hmac.ComputeHash([byte[]]$body) + $body))
  "SDK Epic chiffre : dev\epic_sdk.bin, $($files.Count) fichiers, $([math]::Round((Get-Item $bin).Length / 1MB, 1)) Mo"
}
elseif ($Unpack) {
  $hex = if ($env:EOS_SDK_KEY) { $env:EOS_SDK_KEY } else { [IO.File]::ReadAllText($keyFile) }
  $k = Get-Keys $hex
  $all  = [IO.File]::ReadAllBytes($bin)
  $body = New-Object byte[] ($all.Length - 32)
  [Array]::Copy($all, 32, $body, 0, $body.Length)
  $hmac = New-Object Security.Cryptography.HMACSHA256 (, $k.Mac)
  if ([BitConverter]::ToString($hmac.ComputeHash($body)) -ne [BitConverter]::ToString($all, 0, 32)) { throw 'EOS_SDK_KEY ne correspond pas a dev\epic_sdk.bin' }
  $iv = New-Object byte[] 16; [Array]::Copy($body, 0, $iv, 0, 16)
  $aes = New-Aes $k; $aes.IV = $iv
  [IO.File]::WriteAllBytes($tmp, $aes.CreateDecryptor().TransformFinalBlock($body, 16, $body.Length - 16))
  if (Test-Path $sdk) { throw 'deps\eos\SDK existe deja : rien n''a ete change' }
  New-Item -ItemType Directory -Force $sdk | Out-Null
  [IO.Compression.ZipFile]::ExtractToDirectory($tmp, $sdk)
  Remove-Item $tmp
  "SDK Epic pret : $((Get-ChildItem $sdk -Recurse -File).Count) fichiers"
}
else { 'Utilisation : dev\epic_sdk.ps1 -Pack | -Unpack' }
