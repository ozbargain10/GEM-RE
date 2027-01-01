$ErrorActionPreference = 'Continue'
$last = ''
while ($true) {
  try {
    $wc = New-Object System.Net.WebClient
    $wc.Proxy = $null
    $s = $wc.DownloadString('http://10.0.2.2:8123/cmd.txt')
    if ($s -and $s.Length -gt 0) {
      $i = $s.IndexOf("`n")
      if ($i -lt 0) { $token = $s.Trim(); $cmd = '' } else { $token = $s.Substring(0, $i).Trim(); $cmd = $s.Substring($i + 1) }
      if ($token -and $token -ne $last) {
        $last = $token
        $out = ''
        if ($cmd.Trim().Length -gt 0) {
          try {
            [IO.File]::WriteAllText('C:\drag\run.cmd', $cmd, [Text.Encoding]::ASCII)
            $out = (cmd.exe /c C:\drag\run.cmd 2>&1 | Out-String)
          } catch { $out = "EX: $_" }
        }
        [IO.File]::WriteAllText('C:\drag\out.txt', $out, [Text.Encoding]::UTF8)
        try { $wc.UploadFile('http://10.0.2.2:8124/out.txt', 'POST', 'C:\drag\out.txt') | Out-Null } catch {}
      }
    }
  } catch {}
  Start-Sleep -Milliseconds 700
}
