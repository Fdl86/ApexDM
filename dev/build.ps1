# Compilation rapide de developpement : parallele, ne recompile que ce qui a change (build.cmd reste la reference).
#   dev\build.ps1            compile et lie dist\game.exe
#   dev\build.ps1 -Test      + --dm-test et --smoke-test
#   dev\build.ps1 -Only hud  un seul module, sans lien
# Ecrit le resultat en une ligne dans dev\ETAT.txt : c'est le seul fichier a lire pour savoir ou en est la compilation.
param([string]$Only = "", [switch]$Test, [int]$Jobs = 0)
$root = Split-Path $PSScriptRoot -Parent
$bin  = "$root\tools\w64devkit\bin"
$tmp  = "$root\.temp"
$obj  = "$root\build\obj_dev"
New-Item -ItemType Directory -Force $obj, $tmp, "$root\dist" | Out-Null
$env:PATH = "$bin;$env:PATH"; $env:TEMP = $tmp; $env:TMP = $tmp

# La liste des modules est lue dans build.cmd : un seul endroit a tenir a jour
$all   = ([regex]'set "MODULES=([^"]+)"').Match((Get-Content "$root\build.cmd" -Raw)).Groups[1].Value.Split(' ')
$files = if ($Only) { $Only.Split(',') } else { $all }
$ver   = ([regex]'kGameVersion\s*=\s*"([^"]+)"').Match((Get-Content "$root\src\config.h" -Raw)).Groups[1].Value
if ($Jobs -le 0) { $Jobs = [math]::Max(2, [Environment]::ProcessorCount - 2) }

function Write-State([string]$text) {
  $line = "v$ver | $(Get-Date -Format 'yyyy-MM-dd HH:mm') | $text"
  [IO.File]::WriteAllText("$PSScriptRoot\ETAT.txt", "$line`r`n")
  $line
}

$flags = '-std=c++17 -O3 -DNDEBUG -ffunction-sections -fdata-sections -Wall -Wextra -Wno-missing-field-initializers'
$inc   = "-I`"$root\deps\raylib-5.5\src`" -I`"$root\src`" -I`"$root\build`""
if (Test-Path "$root\deps\eos\SDK\Include\eos_sdk.h") { $inc += " -DHAVE_EOS_SDK=1 -I`"$root\deps\eos\SDK\Include`" -I`"$root\deps\eos\SDK\Bin\x64`" -Wa,-I`"$root\deps\eos\SDK\Bin\x64`"" }

# Meme fiche que build.cmd, reecrite seulement si elle change
$info = "#define APEX_REPO `"$((Get-Content "$root\depot.txt" -TotalCount 1).Trim())`"`r`n#define APEX_VERSION `"$ver`"`r`n#define APEX_BUILD 0`r`n"
if (-not (Test-Path "$root\build\build_info.h") -or [IO.File]::ReadAllText("$root\build\build_info.h") -ne $info) { [IO.File]::WriteAllText("$root\build\build_info.h", $info) }

$queue = [System.Collections.Queue]::new()
foreach ($f in $files) {
  $o = "$obj\$f.o"; $d = "$obj\$f.d"; $need = $true
  if ((Test-Path $o) -and (Test-Path $d)) {
    $t = (Get-Item $o).LastWriteTime; $need = $false
    $deps = ((Get-Content $d -Raw) -replace '\\\r?\n', ' ') -replace '^[^ ]+\.o:\s*', ''
    foreach ($p in ($deps -split '(?<!\\)\s+')) {
      $p = $p -replace '\\ ', ' '
      if ($p -and $p -notmatch 'deps[\\/]' -and (-not (Test-Path $p) -or (Get-Item $p).LastWriteTime -gt $t)) { $need = $true; break }
    }
  }
  if ($need) { $queue.Enqueue($f) }
}
"Modules : $(if ($queue.Count) { $queue -join ' ' } else { 'rien a recompiler' })"

$run = @(); $errors = 0; $warnings = 0
while ($queue.Count -or $run.Count) {
  while ($queue.Count -and $run.Count -lt $Jobs) {
    $f = $queue.Dequeue()
    $p = Start-Process "$bin\g++.exe" -ArgumentList "-c $flags -MMD $inc `"$root\src\$f.cpp`" -o `"$obj\$f.o`"" -NoNewWindow -PassThru -RedirectStandardError "$obj\$f.err"
    $null = $p.Handle
    $run += [pscustomobject]@{ F = $f; P = $p }
  }
  $still = @()
  foreach ($r in $run) {
    if (-not $r.P.HasExited) { $still += $r; continue }
    $e = Get-Content "$obj\$($r.F).err" -Raw
    if ($r.P.ExitCode -ne 0) { $errors++; Remove-Item "$obj\$($r.F).o" -ErrorAction Ignore }
    if ($e) {
      $warnings += ([regex]::Matches($e, 'warning:')).Count
      "---- $($r.F)"; ($e -split "`n" | Where-Object { $_ -match 'error|warning' } | Select-Object -First 20)
    }
  }
  $run = $still
  Start-Sleep -Milliseconds 60
}
if ($errors) { Write-State "ECHEC de compilation ($errors module(s))"; exit 1 }
if ($Only)   { "OK (sans lien), $warnings avertissement(s)"; exit 0 }

& "$bin\g++.exe" -o "$root\dist\game.exe" ($all | ForEach-Object { "$obj\$_.o" }) "$root\build\libraylib.a" -O3 -static -static-libgcc -static-libstdc++ -mwindows '-Wl,--gc-sections' -lopengl32 -lgdi32 -lwinmm -lole32 -luuid -lws2_32 -lwinhttp -lbcrypt '-Wl,-s'
if ($LASTEXITCODE) { Write-State 'ECHEC du lien'; exit 1 }
New-Item -ItemType Directory -Force "$root\dist\textures" | Out-Null
foreach ($t in Get-ChildItem "$root\textures" -File -ErrorAction Ignore) {
  $to = "$root\dist\textures\$($t.Name)"
  if (-not (Test-Path $to) -or (Get-Item $to).Length -ne $t.Length -or (Get-Item $to).LastWriteTime -lt $t.LastWriteTime) { Copy-Item $t.FullName $to }
}
$state = "compile, $warnings avertissement(s)"
if (-not $Test) { Write-State "$state | tests non lances"; exit 0 }

# Les regles (dm-test) en 6 parts simultanees, independantes. Puis le rendu seul : ses FPS se mesurent sur un PC au calme,
# et DM_PART=9 lui evite de refaire les regles que les 6 parts viennent de verifier
$codes = @{ 'dm-test' = 0 }
$bad = '\[FAIL\]|^ERROR|SHADER.*(WARN|ERR)|^WARNING: SHADER'
$parts = foreach ($n in 1..6) {
  $env:DM_PART = "$n"
  $p = Start-Process "$root\dist\game.exe" '--dm-test' -WorkingDirectory "$root\dist" -PassThru -RedirectStandardOutput "$tmp\dm-test$n.log"
  $null = $p.Handle
  [pscustomobject]@{ N = $n; P = $p }
}
$limit = (Get-Date).AddSeconds(180)
foreach ($r in $parts) {
  $left = [math]::Max(1, [int]($limit - (Get-Date)).TotalMilliseconds)
  if (-not $r.P.WaitForExit($left)) { $r.P.Kill(); $codes['dm-test'] = 'bloque' } elseif ($r.P.ExitCode -and $codes['dm-test'] -eq 0) { $codes['dm-test'] = $r.P.ExitCode }
  "part $($r.N) : $([int]($r.P.ExitTime - $r.P.StartTime).TotalSeconds) s"
  Select-String "$tmp\dm-test$($r.N).log" -Pattern $bad | ForEach-Object { $_.Line }
}
$env:DM_PART = '9'
$p = Start-Process "$root\dist\game.exe" '--smoke-test' -WorkingDirectory "$root\dist" -PassThru -RedirectStandardOutput "$tmp\smoke-test.log"
$null = $p.Handle
if (-not $p.WaitForExit(180000)) { $p.Kill(); $codes['smoke-test'] = 'bloque' } else { $codes['smoke-test'] = $p.ExitCode }
Remove-Item Env:DM_PART
Select-String "$tmp\smoke-test.log" -Pattern $bad | ForEach-Object { $_.Line }
$fps = Select-String "$tmp\smoke-test.log" -Pattern 'RENDER-TEST.*: (\d+) FPS' | ForEach-Object { [int]$_.Matches[0].Groups[1].Value } | Measure-Object -Minimum
Write-State "$state | dm-test=$($codes['dm-test']) smoke-test=$($codes['smoke-test']) | FPS min $($fps.Minimum)"
if ("$($codes['dm-test'])$($codes['smoke-test'])" -ne '00') { exit 1 }
