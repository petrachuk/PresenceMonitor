# Записывает журнал устройства из последовательного порта в файл.
#
# Запуск:
#   powershell -ExecutionPolicy Bypass -File tools\serial-log.ps1 -Port COM4
#
# Каждая строка получает время компьютера. Каждый день пишется в свой файл:
# logs\log-ГГГГММДД.txt. Остановка: Ctrl+C.
# Если порт пропал (кабель, загрузка прошивки), скрипт ждёт и открывает
# его снова. Открытие порта не перезапускает плату (DTR выключен).
param(
  [string]$Port = 'COM4',
  [int]$Baud = 115200,
  [string]$Dir = (Join-Path $PSScriptRoot '..\logs')
)

New-Item -ItemType Directory -Force $Dir | Out-Null
$serial = New-Object System.IO.Ports.SerialPort $Port, $Baud
$serial.DtrEnable = $false
$pending = ''

Write-Host "Запись $Port в папку $Dir. Остановка: Ctrl+C."
try {
  while ($true) {
    try {
      if (-not $serial.IsOpen) {
        $serial.Open()
        Write-Host "$(Get-Date -Format 'HH:mm:ss') порт открыт"
      }
      Start-Sleep -Milliseconds 500
      $pending += $serial.ReadExisting()
    } catch {
      Write-Host "$(Get-Date -Format 'HH:mm:ss') порт недоступен: $($_.Exception.Message)"
      try { $serial.Close() } catch {}
      Start-Sleep -Seconds 3
      continue
    }

    # Записать только полные строки. Остаток ждёт следующего чтения.
    $lastBreak = $pending.LastIndexOf("`n")
    if ($lastBreak -lt 0) { continue }
    $lines = $pending.Substring(0, $lastBreak) -split "`r?`n"
    $pending = $pending.Substring($lastBreak + 1)

    $stamp = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
    $file = Join-Path $Dir ("log-{0}.txt" -f (Get-Date -Format 'yyyyMMdd'))
    $text = ''
    foreach ($line in $lines) {
      if ($line -eq '') { continue }
      $text += "$stamp,$line`r`n"
      if ($line.StartsWith('E,') -or $line.StartsWith('#')) { Write-Host "$stamp $line" }
    }
    if ($text -ne '') { [IO.File]::AppendAllText($file, $text) }
  }
} finally {
  if ($serial.IsOpen) { $serial.Close() }
}
