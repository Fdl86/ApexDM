# Cherche les identifiants Epic dans ce qui part sur GitHub. N'affiche jamais leur valeur, seulement le fichier fautif.
# Lance tout seul avant chaque commit (dev\hooks\pre-commit) et par GitHub avant chaque compilation.
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root
$values = @()
foreach ($f in @(Get-ChildItem "$root\src\eos_config_local*" -File -ErrorAction Ignore)) {
  $t = [IO.File]::ReadAllText($f.FullName)
  if ($f.Extension -eq '.h')        { $values += [regex]::Matches($t, '"([^"\s]{8,})"')      | ForEach-Object { $_.Groups[1].Value } }
  elseif ($f.Extension -eq '.ini')  { $values += [regex]::Matches($t, '=\s*(\S{8,})')        | ForEach-Object { $_.Groups[1].Value } }
  else                              { $values += $t.Trim() }
}
foreach ($n in 'EOS_PRODUCT_ID', 'EOS_SANDBOX_ID', 'EOS_DEPLOYMENT_ID', 'EOS_CLIENT_ID', 'EOS_CLIENT_SECRET', 'EOS_SDK_KEY') {
  $v = [Environment]::GetEnvironmentVariable($n)
  if ($v -and $v.Trim().Length -ge 8) { $values += $v.Trim() }
}
$values = @($values | Select-Object -Unique)

$files = @(git -c core.quotepath=off ls-files --cached)
$bad = @()
foreach ($f in $files) {
  if ($f -match '(^|/)(epic\.txt|eos\.ini|eos_config_local[^/]*)$|\.zip$|\.exe$|(^|/)saves/|^deps/eos/') { $bad += "$f (fichier interdit)"; continue }
  if (-not (Test-Path -LiteralPath $f)) { continue }
  $x = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes("$root\$f"))
  foreach ($v in $values) { if ($x.Contains($v)) { $bad += "$f (contient un identifiant Epic)"; break } }
}
if ($bad.Count) {
  'ARRET : ces fichiers ne doivent pas partir sur GitHub :'
  $bad | ForEach-Object { "  $_" }
  exit 1
}
"Controle des identifiants : $($files.Count) fichiers verifies, $($values.Count) valeurs cherchees, rien trouve."
exit 0
