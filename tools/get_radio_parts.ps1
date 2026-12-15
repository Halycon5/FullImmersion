# The radios' two players, put where FullImmersion looks for them (%APPDATA%\FullImmersion\radio\):
#   yt-dlp.exe     finds YouTube's streams (https://github.com/yt-dlp/yt-dlp, its latest release)
#   libmpv-2.dll   plays them (mpv's Windows build by shinchiro, https://github.com/shinchiro/mpv-winbuild-cmake,
#                  the one mpv.io points Windows users to: the newest "mpv-dev-x86_64" archive)
# Run it again to update both. yt-dlp also updates itself: & "$env:APPDATA\FullImmersion\radio\yt-dlp.exe" -U
param([string]$Dir = "$env:APPDATA\FullImmersion\radio")
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
New-Item -ItemType Directory -Force $Dir | Out-Null
$tmp = Join-Path $env:TEMP ("fi-radio-" + [guid]::NewGuid())
New-Item -ItemType Directory -Force $tmp | Out-Null
try {
  Write-Host "yt-dlp.exe ..."
  Invoke-WebRequest 'https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe' -OutFile (Join-Path $tmp 'yt-dlp.exe')
  Move-Item -Force (Join-Path $tmp 'yt-dlp.exe') (Join-Path $Dir 'yt-dlp.exe')

  Write-Host "libmpv-2.dll ..."
  $rel = Invoke-RestMethod 'https://api.github.com/repos/shinchiro/mpv-winbuild-cmake/releases/latest' -Headers @{ 'User-Agent' = 'FullImmersion' }
  $asset = $rel.assets | Where-Object { $_.name -match '^mpv-dev-x86_64-\d+-git-[0-9a-f]+\.7z$' } | Select-Object -First 1
  if (-not $asset) { throw "no mpv-dev-x86_64 archive in shinchiro's release $($rel.tag_name)" }
  $archive = Join-Path $tmp $asset.name
  Invoke-WebRequest $asset.browser_download_url -OutFile $archive
  $out = Join-Path $tmp 'mpv'
  New-Item -ItemType Directory -Force $out | Out-Null
  $sevenZip = @("$env:ProgramFiles\7-Zip\7z.exe", "${env:ProgramFiles(x86)}\7-Zip\7z.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
  if ($sevenZip) { & $sevenZip x $archive "-o$out" -y | Out-Null }
  else { tar -xf $archive -C $out }  # Windows 11's tar reads .7z
  $dll = Get-ChildItem $out -Recurse -Filter 'libmpv-2.dll' | Select-Object -First 1
  if (-not $dll) { throw "libmpv-2.dll wasn't in $($asset.name)" }
  Copy-Item -Force $dll.FullName (Join-Path $Dir 'libmpv-2.dll')
  Write-Host "done: $Dir ($($asset.name), yt-dlp $((& (Join-Path $Dir 'yt-dlp.exe') --version)))"
} finally {
  Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}
