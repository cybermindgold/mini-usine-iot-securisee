# Surveillance MQTT pour les tests du lot 3 (T3.2, T3.6, T3.12).
# Affiche, horodates par le PC : status (online/offline), changements d'etat, alarmes,
# et chaque COUPURE de telemetrie (plus de 2,5 s sans message) avec sa duree.
# Si le broker s'arrete (T3.12), le script attend et se reabonne tout seul.
# Depuis le lot 4 : connexion mTLS sur 8883 avec le certificat "ids" (lecture seule de
# usine/#). Le port 1883 en clair n'existe plus.
# Usage : powershell -ExecutionPolicy Bypass -File pc\tests\surveille-mqtt.ps1 [-Broker localhost] [-Device conv01]
param(
    [string]$Broker = "localhost",          # doit figurer dans le SAN de server.crt
    [string]$Device = "conv01",
    [string]$Cert   = "ids",
    [string]$Sub    = "D:\IoT\Mosquitto\mosquitto_sub.exe"
)
$pki = Join-Path (Split-Path -Parent $PSScriptRoot) "pki"
$tls = "-p 8883 --cafile `"$pki\ca.crt`" --cert `"$pki\$Cert.crt`" --key `"$pki\$Cert.key`""

$script:lastTelemetry = $null   # heure PC du dernier message telemetry
$script:inGap = $false
$script:count = 0

function Write-Event([string]$text, [string]$color = "White") {
    Write-Host ("{0}  {1}" -f (Get-Date -Format "HH:mm:ss.fff"), $text) -ForegroundColor $color
}

Write-Event "surveillance de usine/$Device/# sur ${Broker}:8883 en mTLS ($Cert) (Ctrl-C pour arreter)" Cyan
while ($true) {
    # -v : "sujet message". Lecture asynchrone par pas de 200 ms pour detecter la coupure
    # pendant qu'elle a lieu (aucun message n'arrive alors).
    $proc = New-Object System.Diagnostics.Process
    $proc.StartInfo.FileName = $Sub
    $proc.StartInfo.Arguments = "-h $Broker $tls -t usine/$Device/# -v -q 1"
    $proc.StartInfo.UseShellExecute = $false
    $proc.StartInfo.RedirectStandardOutput = $true
    $proc.StartInfo.RedirectStandardError = $true
    $proc.StartInfo.CreateNoWindow = $true
    [void]$proc.Start()
    $reader = $proc.StandardOutput
    $pending = $reader.ReadLineAsync()

    while ($true) {
        if ($pending.Wait(200)) {
            $line = $pending.Result
            if ($null -eq $line) { break }          # mosquitto_sub s'est arrete (broker coupe)
            $pending = $reader.ReadLineAsync()
            $sp = $line.IndexOf(' ')
            $topic = $line.Substring(0, [Math]::Max($sp, 0)); $msg = $line.Substring($sp + 1)
            $kind = $topic.Split('/')[-1]
            switch ($kind) {
                "telemetry" {
                    $now = Get-Date
                    if ($script:inGap) {
                        $d = ($now - $script:lastTelemetry).TotalSeconds
                        Write-Event ("REPRISE de la telemetrie apres {0:N1} s de coupure" -f $d) Green
                        $script:inGap = $false
                    }
                    $script:lastTelemetry = $now
                    $script:count++
                    if ($script:count % 60 -eq 0) { Write-Event "$($script:count) messages telemetry recus" DarkGray }
                }
                "status" {
                    $extra = ""
                    if ($msg -eq "offline" -and $script:lastTelemetry) {
                        $extra = " ({0:N1} s apres le dernier message telemetry)" -f ((Get-Date) - $script:lastTelemetry).TotalSeconds
                    }
                    Write-Event "STATUS $msg$extra" $(if ($msg -eq "online") { "Green" } else { "Red" })
                }
                "state" { Write-Event "ETAT   $msg" Yellow }
                "alarm" { Write-Event "ALARME $msg" Red }
                default { }
            }
        }
        # verification de coupure (toutes les ~200 ms)
        if (-not $script:inGap -and $script:lastTelemetry -and ((Get-Date) - $script:lastTelemetry).TotalSeconds -gt 2.5) {
            $script:inGap = $true
            Write-Event "COUPURE : plus de telemetrie depuis 2,5 s (dernier message a $($script:lastTelemetry.ToString('HH:mm:ss.fff')))" Red
        }
    }

    Write-Event "broker injoignable (mosquitto_sub arrete) : nouvel essai dans 2 s" Red
    if (-not $script:inGap -and $script:lastTelemetry) { $script:inGap = $true }
    Start-Sleep -Seconds 2
}
