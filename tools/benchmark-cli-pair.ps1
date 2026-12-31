# Run from a staging directory with before\bwinfo.exe and after\bwinfo.exe.
param([Parameter(Mandatory=$true)][string]$Stage)
$ErrorActionPreference = 'Stop'
if (Test-Path -LiteralPath "$Stage\cli-samples.json") { throw 'Choose a fresh output directory.' }
$out=[Collections.Generic.List[object]]::new()
foreach($mode in 'memory','cpu','json','logging'){
  $seq=if($mode -eq 'logging'){@('before','after','after','before')}else{@('before','after','after','before','before','after','after','before')}
  foreach($b in $seq) {
    $exe="$stage\$b\bwinfo.exe"
    $a=switch($mode){'memory'{'--cli --mem --no-color'} 'cpu'{'--cli --cpu --no-color'} 'json'{'--json'} 'logging'{'--ndjson --watch 100 --count 31'}}
    $pr=[Diagnostics.Process]::new(); $pr.StartInfo.FileName=$exe; $pr.StartInfo.Arguments=$a
    $pr.StartInfo.UseShellExecute=$false; $pr.StartInfo.RedirectStandardOutput=$true
    $pr.StartInfo.StandardOutputEncoding=[Text.Encoding]::UTF8
    $watch=[Diagnostics.Stopwatch]::StartNew(); $null=$pr.Start()
    $stdout=$pr.StandardOutput.ReadToEnd();$pr.WaitForExit();$watch.Stop()
    if($pr.ExitCode -or !$stdout){throw "$a failed ($($pr.ExitCode))"}
    $item=[ordered]@{mode=$mode;variant=$b;elapsedMs=[math]::Round($watch.Elapsed.TotalMilliseconds,3);cpuMs=$pr.TotalProcessorTime.TotalMilliseconds}
    if($mode -eq 'json'){
      $r=$stdout|ConvertFrom-Json
      $item.network=$r.network.Count;$item.sensors=$r.sensors.Count
      $item.categories=@($r.sensors.kind|Sort-Object -Unique)
      if(!$r.memory.total_kb -or !$r.cpu.logical_threads){throw 'missing inventory'}
    }elseif($mode -eq 'logging'){
      $rows=@($stdout.Trim() -split '\r?\n' | ForEach-Object {$_|ConvertFrom-Json})
      if($rows.Count -ne 31){throw 'lost sample'}
      $steps=@();$gaps=0
      for($i=1;$i -lt $rows.Count;$i++){
       $r=$rows[$i]
       $steps+=([DateTimeOffset]$r.timestamp-[DateTimeOffset]$rows[$i-1].timestamp).TotalMilliseconds
       if($r.sample -ne ($i+1) -or @($r.report.sensors|Where-Object kind -eq 'cpu-core-load').Count -ne $r.report.cpu.logical_threads){$gaps++}
      }
      $item.completeCoreGaps=$gaps;$item.intervalsMs=$steps
      $item.sensorCounts=@($rows|ForEach-Object {$_.report.sensors.Count})
      $item.categories=@($rows[-1].report.sensors.kind|Sort-Object -Unique)
    }
    $pr.Dispose()
    $out.Add([pscustomobject]$item)
    "$mode $b $($item.elapsedMs)ms $($item.cpuMs) CPU ms $($item.sensors) gaps:$($item.completeCoreGaps)"
    $out|ConvertTo-Json -Depth 8|Set-Content "$stage\cli-samples.json"
  }
}
