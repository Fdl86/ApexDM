# Archives de livraison dans archives\ : sources seules, ou version jouable avec -Play, sans les identifiants Epic.
# -Ami : contenu de dist\ sans les sauvegardes, AVEC les identifiants compiles (jeu en ligne). Ne jamais la publier.
param([switch]$Play, [switch]$Ami)
$root = Split-Path $PSScriptRoot -Parent
$ver  = ([regex]'kGameVersion\s*=\s*"([^"]+)"').Match((Get-Content "$root\src\config.h" -Raw)).Groups[1].Value
New-Item -ItemType Directory -Force "$root\archives" | Out-Null
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$out = "$root\archives\ApexDeathmatch_v${ver}_$(if ($Ami) { 'multijoueur_PRIVE' } elseif ($Play) { 'jouable' } else { 'sources' }).zip"
Remove-Item $out -ErrorAction Ignore
if ($Play) {
  # game.exe contient les identifiants Epic saisis sur ce PC : la version livree est relinkee sans eux, puis controlee
  $bin = "$root\tools\w64devkit\bin"; $env:PATH = "$bin;$env:PATH"; $env:TEMP = "$root\.temp"; $env:TMP = "$root\.temp"
  $mods = ([regex]'set "MODULES=([^"]+)"').Match((Get-Content "$root\build.cmd" -Raw)).Groups[1].Value.Split(' ')
  New-Item -ItemType Directory -Force "$root\build\play" | Out-Null
  $exe = "$root\build\play\game.exe"; Remove-Item $exe -ErrorAction Ignore
  & "$bin\g++.exe" -c -std=c++17 -O3 -DNDEBUG -DAPEX_NO_LOCAL_EOS -ffunction-sections -fdata-sections "-I$root\deps\raylib-5.5\src" "-I$root\src" "$root\src\net.cpp" -o "$root\build\play\net.o"
  if ($LASTEXITCODE) { 'ECHEC net.cpp'; exit 1 }
  $objs = $mods | ForEach-Object { if ($_ -eq 'net') { "$root\build\play\net.o" } else { "$root\build\obj_dev\$_.o" } }
  & "$bin\g++.exe" -o $exe $objs "$root\build\libraylib.a" -O3 -static -static-libgcc -static-libstdc++ -mwindows '-Wl,--gc-sections' -lopengl32 -lgdi32 -lwinmm -lole32 -luuid -lws2_32 -lwinhttp -lbcrypt '-Wl,-s'
  if ($LASTEXITCODE) { 'ECHEC du lien'; exit 1 }
  if (Test-Path "$root\src\eos_config_local.h") {
    $txt = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($exe))
    foreach ($m in [regex]::Matches((Get-Content "$root\src\eos_config_local.h" -Raw), '#define\s+EOS_CFG_\w+\s+"([^"]{6,})"')) {
      if ($txt.Contains($m.Groups[1].Value)) { 'ARRET : un identifiant Epic est present dans l''executable'; exit 1 }
    }
    'Controle : aucun identifiant Epic dans l''executable'
  }
}
$files = if ($Ami) { Get-Item "$root\dist\game.exe", "$root\dist\EOSSDK-Win64-Shipping.dll", "$root\README.txt" }
         elseif ($Play) { Get-Item "$root\build\play\game.exe", "$root\README.txt" }
         else { (Get-ChildItem $root -File) + (Get-ChildItem "$root\src", "$root\dev" -File -Recurse) | Where-Object { $_.Name -notmatch '^eos_config_local|\.zip$|^eos\.ini$|^epic.*\.txt$' } }
if ($Play -or $Ami) { $files = @($files) + @(Get-ChildItem "$root\textures" -File) }
$z = [IO.Compression.ZipFile]::Open($out, 'Create')
foreach ($f in $files) {
  $name = if ($f.DirectoryName -eq "$root\textures") { "ApexDeathmatch/textures/$($f.Name)" } elseif ($Play -or $Ami) { "ApexDeathmatch/$($f.Name)" } else { $f.FullName.Substring($root.Length + 1).Replace('\', '/') }
  [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z, $f.FullName, $name, 'Optimal')
}
$z.Dispose()
"$out : $($files.Count) fichiers, $([math]::Round((Get-Item $out).Length / 1KB)) Ko"
