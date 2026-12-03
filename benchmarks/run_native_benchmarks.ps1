param(
    [ValidateRange(3, 30)]
    [int]$Repeticoes = 7
)

$ErrorActionPreference = 'Stop'
$raiz = 'D:\br'
$executavelBR = Join-Path $raiz 'bin\br.exe'
$fonteBR = Join-Path $raiz 'benchmarks\native_runtime_benchmark.br'
$bytecodeBR = Join-Path $raiz 'build\native_runtime_benchmark.brc'
$fonteCpp = Join-Path $raiz 'benchmarks\native_cpp_baseline.cpp'
$executavelCpp = Join-Path $raiz 'benchmarks\native_cpp_baseline.exe'
$csvPath = Join-Path $raiz 'benchmarks\resultados_native.csv'

$env:PATH = "C:\msys64\mingw64\bin;C:\msys64\usr\bin;$env:PATH"
Set-Location $raiz

foreach ($arquivo in @($executavelBR, $fonteBR, $fonteCpp)) {
    if (-not (Test-Path $arquivo)) {
        throw "Arquivo obrigatório não encontrado: $arquivo"
    }
}

Write-Host 'Compilando benchmark BR para BRC1...'
& $executavelBR compilar $fonteBR -o $bytecodeBR | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Falha ao compilar benchmark BR para BRC1.' }

Write-Host 'Compilando baseline C++ com -O2...'
& g++ -std=c++17 -O2 -DNDEBUG $fonteCpp -o $executavelCpp
if ($LASTEXITCODE -ne 0) { throw 'Falha ao compilar baseline C++.' }

$casos = @(
    [pscustomobject]@{ Nome = 'BR interpretado'; Executavel = $executavelBR; Argumentos = '--quiet benchmarks\native_runtime_benchmark.br'; Esperado = @('arithmetic_checksum=300000', 'function_checksum=50000', 'allocation_checksum=250') },
    [pscustomobject]@{ Nome = 'BRC1 bytecode'; Executavel = $executavelBR; Argumentos = '--quiet build\native_runtime_benchmark.brc'; Esperado = @('arithmetic_checksum=300000', 'function_checksum=50000', 'allocation_checksum=250') },
    [pscustomobject]@{ Nome = 'C++ -O2'; Executavel = $executavelCpp; Argumentos = ''; Esperado = @('arithmetic_checksum=300000', 'function_checksum=50000', 'allocation_checksum=250') }
)

function Invoke-Medicao {
    param(
        [pscustomobject]$Caso,
        [int]$Indice,
        [bool]$Aquecimento
    )

    $inicio = [System.Diagnostics.Stopwatch]::StartNew()
    $info = [System.Diagnostics.ProcessStartInfo]::new()
    $info.FileName = $Caso.Executavel
    $info.Arguments = $Caso.Argumentos
    $info.WorkingDirectory = $raiz
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true

    $processo = [System.Diagnostics.Process]::new()
    $processo.StartInfo = $info
    if (-not $processo.Start()) {
        throw "Não foi possível iniciar $($Caso.Nome)."
    }

    $tarefaSaida = $processo.StandardOutput.ReadToEndAsync()
    $tarefaErro = $processo.StandardError.ReadToEndAsync()
    $picoWorkingSet = 0L
    try { $picoWorkingSet = $processo.WorkingSet64 } catch {}
    while (-not $processo.HasExited) {
        $processo.Refresh()
        try {
            $workingSetAtual = $processo.WorkingSet64
            if ($workingSetAtual -gt $picoWorkingSet) { $picoWorkingSet = $workingSetAtual }
        } catch {}
        Start-Sleep -Milliseconds 5
    }
    $processo.WaitForExit()
    $processo.Refresh()
    $inicio.Stop()

    $saida = $tarefaSaida.GetAwaiter().GetResult().Trim()
    $erro = $tarefaErro.GetAwaiter().GetResult().Trim()

    if ($processo.ExitCode -ne 0) {
        throw "$($Caso.Nome) terminou com código $($processo.ExitCode). $erro"
    }

    foreach ($linha in $Caso.Esperado) {
        if ($saida -notmatch [regex]::Escape($linha)) {
            throw "$($Caso.Nome): checksum ausente ou incorreto: $linha"
        }
    }

    if ($erro -match 'Expressão inesperada') {
        throw "$($Caso.Nome): diagnóstico inesperado do parser: $erro"
    }

    $medicao = [pscustomobject]@{
        Caso = $Caso.Nome
        Rodada = if ($Aquecimento) { 0 } else { $Indice }
        Aquecimento = $Aquecimento
        Parede_ms = [math]::Round($inicio.Elapsed.TotalMilliseconds, 3)
        CPU_ms = [math]::Round($processo.TotalProcessorTime.TotalMilliseconds, 3)
        Pico_RAM_MB = [math]::Round($picoWorkingSet / 1MB, 2)
        Codigo_saida = $processo.ExitCode
        Checksum_ok = $true
        Stderr = $erro
    }
    $processo.Dispose()
    return $medicao
}

$amostras = [System.Collections.Generic.List[object]]::new()
Write-Host 'Aquecendo os três modos...'
foreach ($caso in $casos) {
    $null = Invoke-Medicao -Caso $caso -Indice 0 -Aquecimento $true
}

for ($rodada = 1; $rodada -le $Repeticoes; $rodada++) {
    Write-Host "Rodada $rodada/$Repeticoes"
    foreach ($caso in $casos) {
        $medicao = Invoke-Medicao -Caso $caso -Indice $rodada -Aquecimento $false
        $amostras.Add($medicao)
        Write-Host ("  {0}: {1} ms | CPU {2} ms | RAM pico {3} MB" -f $medicao.Caso, $medicao.Parede_ms, $medicao.CPU_ms, $medicao.Pico_RAM_MB)
    }
}

$amostras | Export-Csv -Path $csvPath -NoTypeInformation -Encoding UTF8

Write-Host ''
Write-Host '=== MEDIANAS ==='
$resumo = foreach ($caso in $casos) {
    $grupo = @($amostras | Where-Object { $_.Caso -eq $caso.Nome } | Sort-Object Parede_ms)
    $meio = [int][math]::Floor($grupo.Count / 2)
    $cpuOrdenada = @($grupo | Sort-Object CPU_ms)
    $ramOrdenada = @($grupo | Sort-Object Pico_RAM_MB)

    [pscustomobject]@{
        Caso = $caso.Nome
        Mediana_parede_ms = $grupo[$meio].Parede_ms
        Mediana_CPU_ms = $cpuOrdenada[$meio].CPU_ms
        Mediana_pico_RAM_MB = $ramOrdenada[$meio].Pico_RAM_MB
        Min_parede_ms = ($grupo | Measure-Object Parede_ms -Minimum).Minimum
        Max_parede_ms = ($grupo | Measure-Object Parede_ms -Maximum).Maximum
    }
}
$resumo | Format-Table -AutoSize
Write-Host "CSV salvo em: $csvPath"
