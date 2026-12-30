# Ou est le code d'un sujet ? Donne les fonctions avec leurs lignes, sans avoir a lire les fichiers.
#   dev\ou.ps1 citerne           fonctions et reglages lies a la citerne
#   dev\ou.ps1 missile rampe     fonctions qui parlent des deux a la fois
#   dev\ou.ps1 "trou noir"       expression : entre guillemets
#   dev\ou.ps1 UpdateTanker      nom du code, tel quel
#   dev\ou.ps1 citerne -Max 30   plus de resultats ; -Tests : detail des tests
# Les sources sont relues a chaque appel : rien a regenerer, jamais perime. Mots d'Eric -> noms du code : dev\mots.txt
param([Parameter(Mandatory = $true, Position = 0, ValueFromRemainingArguments = $true)][string[]]$Mots, [int]$Max = 12, [switch]$Tests)
$src = Join-Path (Split-Path $PSScriptRoot -Parent) 'src'

function Get-Plain([string]$s) {
  $d = $s.ToLowerInvariant().Normalize([Text.NormalizationForm]::FormD)
  ([regex]::Replace($d, '\p{Mn}', '')).Trim()
}
# BlackHole -> BlackHole, blackHole, black hole, BLACK_HOLE ; "lock" n'est pas trouve dans "Block"
function Get-Pattern([string]$name) {
  if ($name -like 're:*') { return $name.Substring(3) }
  $p = @([regex]::Matches($name, '[A-Z]?[a-z0-9]+|[A-Z]+(?![a-z])') | ForEach-Object { $_.Value })
  if (-not $p) { return [regex]::Escape($name) }
  $cap = -join ($p | ForEach-Object { $_.Substring(0, 1).ToUpper() + $_.Substring(1) })
  $low = $cap.Substring(0, 1).ToLower() + $cap.Substring(1)
  $any = ($p | ForEach-Object { $_.ToLower() }) -join '[ _-]?'
  "$cap|(?<![A-Za-z])(?:$low|$any)|(?<![A-Z])$($any.ToUpper())"
}
# Lignes proches regroupees : 12-18, 40
function Get-Ranges([int[]]$lines, [int]$gap, [int]$maxCount) {
  $out = @(); $a = $lines[0]; $b = $a; $n = 1
  foreach ($l in ($lines + [int]::MaxValue)) {
    if ($l - $b -gt $gap) { $out += [pscustomobject]@{ T = $(if ($a -eq $b) { "$a" } else { "$a-$b" }); N = $n; A = $a }; $a = $l; $n = 0 }
    $b = $l; $n++
  }
  $keep = @($out | Sort-Object N -Descending | Select-Object -First $maxCount | Sort-Object A)
  ($keep.T -join ', ') + $(if ($out.Count -gt $maxCount) { ", +$($out.Count - $maxCount)" })
}

$lex = @{}
foreach ($l in [IO.File]::ReadAllLines("$PSScriptRoot\mots.txt")) {
  if ($l -match '^\s*([^#=]+?)\s*=(.+)$') { $left = $Matches[1]; $right = $Matches[2].Trim(); $v = if ($right.StartsWith('re:')) { @($right) } else { $right.Split(',').Trim() }; foreach ($k in $left.Split(',')) { $lex[(Get-Plain $k)] = $v } }
}
# "trou noir" tape sans guillemets est aussi reconnu
$asked = @($Mots); $whole = Get-Plain ($Mots -join ' ')
if ($asked.Count -gt 1 -and ($lex.ContainsKey($whole) -or $lex.ContainsKey(($whole -replace 's\b', '')))) { $asked = @($whole) }
$terms = @(foreach ($m in $asked) {
  $k = Get-Plain $m; $k1 = $k -replace '[sx]\b', ''
  $v = if ($lex.ContainsKey($k)) { $lex[$k] } elseif ($lex.ContainsKey($k1)) { $lex[$k1] } else { @($m) }
  [pscustomobject]@{ Mot = $m; Noms = $v; Re = [regex]((@($v) | ForEach-Object { Get-Pattern $_ }) -join '|') }
})
"$(($terms | ForEach-Object { "$($_.Mot) = $($_.Noms -join ', ')" }) -join ' ; ')"

# Un bloc = de sa premiere ligne en colonne 0 jusqu'a l'accolade fermante en colonne 0
$open = [regex]'(?m)^(?!namespace|extern|public|private|protected|else|using)[A-Za-z_][^;{}#]*\{[^\r\n]*'
$glsl = [regex]'(?ms)^(?:static )?const char\s*\* ?(k\w+) = R"\(.*?^\)"'
$found = @(); $conf = @()
foreach ($path in [IO.Directory]::GetFiles($src)) {
  $file = [IO.Path]::GetFileName($path)
  if ($file -notmatch '\.(cpp|h|inl)$' -or $file -like 'eos_config*') { continue } # Identifiants : jamais ouverts
  $text = [IO.File]::ReadAllText($path)
  $hits = @{}; $any = $false
  for ($i = 0; $i -lt $terms.Count; $i++) { $hits[$i] = $terms[$i].Re.Matches($text); if ($hits[$i].Count) { $any = $true } }
  if (-not $any) { continue }

  $nl = [Collections.Generic.List[int]]::new(); $nl.Add(0)
  for ($p = $text.IndexOf("`n"); $p -ge 0; $p = $text.IndexOf("`n", $p + 1)) { $nl.Add($p + 1) }
  $lineOf = { param($pos) $x = $nl.BinarySearch([int]$pos); if ($x -lt 0) { -bnot $x } else { $x + 1 } }

  if ($file -eq 'config.h') {
    $rows = $text -split "\r?\n"
    $conf = @(for ($i = 0; $i -lt $terms.Count; $i++) { foreach ($h in $hits[$i]) { & $lineOf $h.Index } }) | Sort-Object -Unique
    continue
  }
  $blocks = @(foreach ($m in $open.Matches($text)) {
    $head = $m.Value.Substring(0, $m.Value.IndexOf('{'))
    $tail = $m.Value.Substring($head.Length)
    $a = & $lineOf $m.Index
    if ($tail -match '\}[;,\s]*(//.*)?$' -and $tail.Split('{').Count -eq $tail.Split('}').Count) { $b = & $lineOf ($m.Index + $m.Length) }
    else { $e = $text.IndexOf("`n}", $m.Index + $m.Length); $b = if ($e -lt 0) { $nl.Count } else { & $lineOf ($e + 1) } }
    $name = if ($head -match '(~?\w+)\s*\(') { $Matches[1] } elseif ($head -match '(?:struct|class|enum class|enum)\s+(\w+)') { $Matches[1] } elseif ($head -match '(\w+)\s*(\[[^\]]*\]\s*)*=?\s*$') { $Matches[1] } else { '?' }
    [pscustomobject]@{ File = $file; Name = $name; A = $a; B = $b; Lines = @(); Seen = @{}; Named = 0 }
  })
  $shaders = @(foreach ($m in $glsl.Matches($text)) { [pscustomobject]@{ Name = $m.Groups[1].Value; A = (& $lineOf $m.Index); B = (& $lineOf ($m.Index + $m.Length)) } })
  foreach ($b in $blocks) { foreach ($s in $shaders) { if ($b.A -gt $s.A -and $b.B -lt $s.B) { $b.Name = "$($s.Name) > $($b.Name)" } } }
  $rest = [pscustomobject]@{ File = $file; Name = '(hors fonction)'; A = 0; B = 0; Lines = @(); Seen = @{}; Named = 0 }

  $starts = [int[]]@($blocks | ForEach-Object { $_.A })
  for ($i = 0; $i -lt $terms.Count; $i++) {
    foreach ($h in $hits[$i]) {
      $l = & $lineOf $h.Index; $t = $rest
      if ($starts.Count) {
        $x = [Array]::BinarySearch($starts, $l); if ($x -lt 0) { $x = (-bnot $x) - 1 }
        if ($x -ge 0 -and $blocks[$x].B -ge $l) { $t = $blocks[$x] }
      }
      $t.Lines += $l; $t.Seen[$i] = $true
    }
    foreach ($b in $blocks) { if ($b.Seen[$i] -and $terms[$i].Re.IsMatch($b.Name)) { $b.Named++ } }
  }
  $found += @($blocks + $rest | Where-Object { $_.Lines.Count })
}

if (-not $found -and -not $conf) { "Rien trouve. Mots connus : $((($lex.Keys | Sort-Object) -join ', '))"; exit 1 }

# Plusieurs mots : seulement les fonctions qui les ont tous, sinon celles qui en ont le plus
$best = ($found | ForEach-Object { $_.Seen.Count } | Measure-Object -Maximum).Maximum
if ($terms.Count -gt 1) {
  $alone = @(for ($i = 0; $i -lt $terms.Count; $i++) {
    $own = @($found | Where-Object { $_.A -and $_.Seen.Count -lt $best -and $_.File -notlike 'deathmatch_tests*' -and $terms[$i].Re.IsMatch($_.Name) } | Sort-Object { $_.Lines.Count } -Descending | Select-Object -First 5)
    if ($own) { "$($terms[$i].Mot) seul : $(($own | ForEach-Object { "$($_.File) $($_.A)-$($_.B) $($_.Name)" }) -join ', ')" }
  })
  $found = @($found | Where-Object { $_.Seen.Count -eq $best })
  if ($best -lt $terms.Count) { 'Aucune fonction ne reunit tous ces mots : resultats pour une partie seulement.' }
}
$isTest = { $_.File -like 'deathmatch_tests*' }
$test = @($found | Where-Object $isTest | Where-Object { $_.A })
$code = @($found | Where-Object { $Tests -or -not (& $isTest) })
$rank = @($code | Sort-Object @{ E = { 40 * $_.Named + [math]::Min(30, $_.Lines.Count) - $(if ($_.A) { 0 } else { 30 }) }; Descending = $true })
$show = @($rank | Select-Object -First $Max)
foreach ($g in ($show | Group-Object File)) {
  $g.Name
  foreach ($b in ($g.Group | Sort-Object A)) {
    $u = @($b.Lines | Sort-Object -Unique)
    if (-not $b.A) { "  lignes $(Get-Ranges $u 3 5) $($b.Name)" }
    elseif ($b.B - $b.A -gt 60 -and -not $b.Named) { "  $($b.A)-$($b.B) $($b.Name) : voir $(Get-Ranges $u 8 4)" }
    else { "  $($b.A)-$($b.B) $($b.Name)" }
  }
}
if ($rank.Count -gt $Max) {
  "+$($rank.Count - $Max) autres : " + ((($rank | Select-Object -Skip $Max | Group-Object File | Sort-Object Count -Descending | Select-Object -First 6) | ForEach-Object { "$($_.Name) $($_.Count)" }) -join ', ') + ' (-Max 40)'
}
if ($terms.Count -gt 1) { $alone }
if ($conf) {
  # Reglages : le paragraphe entier, avec sa premiere ligne ; les longs paragraphes ne donnent que les lignes utiles
  'config.h'
  $done = 0; $n = 0
  foreach ($l in $conf) {
    if ($l -le $done) { continue }
    if (++$n -gt 8) { "  ... autres lignes : $(Get-Ranges @($conf | Where-Object { $_ -ge $l }) 3 6)"; break }
    $a = $l; while ($a -gt 1 -and $rows[$a - 2].Trim() -and $rows[$a - 1] -notmatch '^    //') { $a-- }
    $b = $l; while ($b -lt $rows.Count -and $rows[$b].Trim() -and $rows[$b] -notmatch '^    //') { $b++ }
    if ($b - $a -gt 24) { $a = $l; $b = $l; foreach ($c in $conf) { if ($c -gt $b -and $c - $b -le 3) { $b = $c } } }
    $head = $rows[$a - 1].Trim() -replace '\s+', ' '
    "  $a$(if ($b -gt $a) { "-$b" }) $($head.Substring(0, [math]::Min(80, $head.Length)))"
    $done = $b
  }
}
if ($test -and -not $Tests) { "tests : $((($test | Sort-Object { $_.Lines.Count } -Descending | Select-Object -First 4) | ForEach-Object { "$($_.Name) $($_.A)-$($_.B)" }) -join ', ')" }
