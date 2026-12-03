param([ValidateRange(3,30)][int]$Repeticoes=7)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$false
$raiz='D:\br'
$env:PATH="C:\msys64\mingw64\bin;C:\msys64\usr\bin;$env:PATH"
Set-Location $raiz
$br=Join-Path $raiz 'bin\br.exe'
$source=Join-Path $raiz 'benchmarks\cow_copy_benchmark.br'
$bytecode=Join-Path $raiz 'build\cow_copy_benchmark.brc'
$cpp=Join-Path $raiz 'benchmarks\cow_copy_baseline.cpp'
$cppExe=Join-Path $raiz 'benchmarks\cow_copy_baseline.exe'
$csv=Join-Path $raiz 'benchmarks\cow_copy_results.csv'

& $br compilar $source -o $bytecode | Out-Null
if($LASTEXITCODE -ne 0){throw 'Falha ao compilar BRC1 do COW benchmark.'}
& g++ -std=c++17 -O2 -DNDEBUG $cpp -o $cppExe
if($LASTEXITCODE -ne 0){throw 'Falha ao compilar baseline C++ deep-copy.'}

$cases=@(
 [pscustomobject]@{Name='BR interpretado';Exe=$br;Args='--quiet benchmarks\cow_copy_benchmark.br'},
 [pscustomobject]@{Name='BRC1 COW';Exe=$br;Args='--quiet build\cow_copy_benchmark.brc'},
 [pscustomobject]@{Name='C++ deep-copy';Exe=$cppExe;Args=''}
)
function Measure-One($case,[int]$round,[bool]$warmup){
 $si=[Diagnostics.ProcessStartInfo]::new()
 $si.FileName=$case.Exe; $si.Arguments=$case.Args; $si.WorkingDirectory=$raiz
 $si.UseShellExecute=$false; $si.CreateNoWindow=$true
 $si.RedirectStandardOutput=$true; $si.RedirectStandardError=$true
 $p=[Diagnostics.Process]::new(); $p.StartInfo=$si
 $sw=[Diagnostics.Stopwatch]::StartNew(); [void]$p.Start()
 $outTask=$p.StandardOutput.ReadToEndAsync(); $errTask=$p.StandardError.ReadToEndAsync()
 $p.WaitForExit(); $sw.Stop(); $p.Refresh()
 $out=$outTask.GetAwaiter().GetResult().Trim()
 $err=$errTask.GetAwaiter().GetResult().Trim()
 if($p.ExitCode -ne 0){throw "$($case.Name) falhou: $err"}
 if($out -notmatch 'cow_copy_checksum=2003500'){throw "$($case.Name) checksum incorreto: $out"}
 $row=[pscustomobject]@{
   Caso=$case.Name;Rodada=if($warmup){0}else{$round};Aquecimento=$warmup
   Parede_ms=[math]::Round($sw.Elapsed.TotalMilliseconds,3)
   Checksum_ok=$true
 }
 $p.Dispose(); return $row
}
$rows=[Collections.Generic.List[object]]::new()
Write-Host 'Aquecimento do benchmark de copias...'
foreach($case in $cases){$null=Measure-One $case 0 $true}
for($i=1;$i -le $Repeticoes;$i++){
 Write-Host "Rodada $i/$Repeticoes"
 foreach($case in $cases){
  $row=Measure-One $case $i $false; $rows.Add($row)
  Write-Host ("  {0}: {1} ms" -f $row.Caso,$row.Parede_ms)
 }
}
$rows | Export-Csv -Path $csv -NoTypeInformation -Encoding UTF8
Write-Host '=== MEDIANAS COW COPY ==='
foreach($case in $cases){
 $g=@($rows | Where-Object Caso -eq $case.Name | Sort-Object Parede_ms)
 $m=$g[[int][math]::Floor($g.Count/2)]
 Write-Host ("{0}: mediana={1}ms" -f $case.Name,$m.Parede_ms)
}
Write-Host "CSV salvo: $csv"
