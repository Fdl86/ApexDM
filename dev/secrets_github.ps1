# Aide a saisir les secrets du depot : copie chaque nom puis chaque valeur dans le presse-papiers, sans rien afficher.
$root = Split-Path $PSScriptRoot -Parent
$repo = (Get-Content "$root\depot.txt" -TotalCount 1).Trim()
$cfg  = "$root\src\eos_config_local.h"
$key  = "$root\src\eos_config_local.cle"
if (-not (Test-Path $cfg)) { 'Identifiants Epic absents : lancez d''abord "build.cmd eos".'; exit 1 }
if (-not (Test-Path $key)) { & "$PSScriptRoot\epic_sdk.ps1" -Pack }
$t = [IO.File]::ReadAllText($cfg)
$list = foreach ($n in 'PRODUCT_ID', 'SANDBOX_ID', 'DEPLOYMENT_ID', 'CLIENT_ID', 'CLIENT_SECRET') {
  $m = [regex]::Match($t, "#define\s+EOS_CFG_$n\s+`"([^`"]+)`"")
  if (-not $m.Success) { "Valeur $n absente de src\eos_config_local.h"; exit 1 }
  [pscustomobject]@{ Name = "EOS_$n"; Value = $m.Groups[1].Value }
}
$list = @($list) + [pscustomobject]@{ Name = 'EOS_SDK_KEY'; Value = [IO.File]::ReadAllText($key).Trim() }

Add-Type -AssemblyName System.Windows.Forms
function Copy-Private([string]$text) { # Hors de l'historique du presse-papiers de Windows (Win + V) et de sa synchronisation
  $d = New-Object Windows.Forms.DataObject
  $d.SetText($text)
  $zero = New-Object IO.MemoryStream (, [byte[]](0, 0, 0, 0))
  foreach ($f in 'ExcludeClipboardContentFromMonitorProcessing', 'CanIncludeInClipboardHistory', 'CanUploadToCloudClipboard') { $d.SetData($f, $zero) }
  [Windows.Forms.Clipboard]::SetDataObject($d, $true, 5, 100)
}

$url = "https://github.com/$repo/settings/secrets/actions/new"
''
"Depot : $repo"
"Page  : $url"
''
'Pour chacun des 6 secrets : coller le nom, coller la valeur, puis cliquer sur "Add secret".'
'La page s''ouvre a chaque fois. Rien n''est affiche ici.'
try {
  $i = 0
  foreach ($s in $list) {
    $i++
    ''
    [void](Read-Host "[$i/$($list.Count)] $($s.Name) : Entree pour ouvrir la page et copier le NOM")
    Start-Process $url
    Copy-Private $s.Name
    [void](Read-Host '       Nom copie. Collez-le dans "Name", puis Entree pour copier la VALEUR')
    Copy-Private $s.Value
    [void](Read-Host '       Valeur copiee. Collez-la dans "Secret", cliquez "Add secret", puis Entree')
  }
} finally { [Windows.Forms.Clipboard]::Clear() }
''
'Termine, presse-papiers vide. Les 6 noms doivent etre visibles ici :'
"https://github.com/$repo/settings/secrets/actions"
