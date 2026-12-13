# Essais du lot 4.6 : commandes signees HMAC-SHA256 (T4.10 a T4.13).
#
#   .\test-hmac.ps1            T4.10, T4.11 a/b, T4.12 + horodatage perime
#   .\test-hmac.ps1 -Replay    T4.13 : apres un redemarrage de l'ESP32, rejoue la derniere
#                              commande capturee (doit toujours etre refusee)
#
# Joue le role d'un client autorise mais compromis (certificat "nodered") : mTLS et ACL le
# laissent publier sur usine/conv01/cmd, seul le HMAC peut bloquer ses commandes.
# Prerequis : Mosquitto 8883 et Node-RED lances (start-nodered.ps1), ESP32 connecte.
param([switch]$Replay)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$pki  = Join-Path $root "pc\pki"
$sub  = "D:\IoT\Mosquitto\mosquitto_sub.exe"
$pub  = "D:\IoT\Mosquitto\mosquitto_pub.exe"
$tls  = @("-h", "localhost", "-p", "8883", "--cafile", "$pki\ca.crt",
          "--cert", "$pki\nodered.crt", "--key", "$pki\nodered.key")
$work = Join-Path $env:TEMP "mini-usine-hmac"
New-Item -ItemType Directory -Force $work | Out-Null
$capture = Join-Path $work "derniere_commande.json"   # pas un secret : deja signee
$log     = Join-Path $work "mqtt.log"

# Publie un texte tel quel (fichier + -f : PowerShell 5.1 abime les guillemets en argument).
function Send-Cmd([string]$json) {
    $f = Join-Path $work "payload.json"
    [IO.File]::WriteAllText($f, $json)
    & $pub @tls -t "usine/conv01/cmd" -q 1 -f $f
}
function Get-Lines { if (Test-Path $log) { @(Get-Content $log) } else { @() } }

# Attend jusqu'a $sec secondes une nouvelle ligne de $topic apres la ligne $from du journal.
function Wait-Line([string]$topic, [int]$from, [int]$sec = 6) {
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $sec) {
        $l = Get-Lines
        for ($i = $from; $i -lt $l.Count; $i++) {
            if ($l[$i].StartsWith("$topic ")) { return $l[$i].Substring($topic.Length + 1) }
        }
        Start-Sleep -Milliseconds 200
    }
    return $null
}

$results = New-Object System.Collections.Generic.List[object]
function Add-Result($id, $test, $expected, $got, [bool]$ok) {
    $results.Add([pscustomobject]@{ Essai = $id; Test = $test; Attendu = $expected; Obtenu = $got
                                     Resultat = $(if ($ok) { "OK" } else { "ECHEC" }) })
}
# Un rejet doit arriver sur alarm avec la bonne raison.
function Test-Reject($id, $test, [string]$json, [string]$reason) {
    $n = (Get-Lines).Count
    Send-Cmd $json
    $a = Wait-Line "usine/conv01/alarm" $n
    $got = if ($a) { ($a | ConvertFrom-Json).reason } else { "(aucune alarme)" }
    Add-Result $id $test "rejet : $reason" $got ($got -like "*$reason*")
}

# Abonne en arriere-plan pendant tout l'essai (journal dans un fichier).
Remove-Item $log -ErrorAction SilentlyContinue
$p = Start-Process -FilePath $sub -PassThru -WindowStyle Hidden -RedirectStandardOutput $log `
     -ArgumentList ($tls + @("-v", "-t", "usine/conv01/alarm", "-t", "usine/conv01/cmd", "-t", "usine/conv01/telemetry"))
Start-Sleep 3
try {
    if ($Replay) {
        if (-not (Test-Path $capture)) { throw "Aucune commande capturee : lancer d'abord le script sans -Replay." }
        # a) Rejeu brut : refuse (par l'horodatage si la capture a plus de 30 s).
        Test-Reject "T4.13 a" "rejeu brut apres redemarrage" (Get-Content $capture -Raw) "commande rejetee"
        # b) Preuve que le nonce a survecu au redemarrage : meme nonce, mais horodatage frais
        #    et MAC recalcule (cle CMD_KEY). Seule la NVS peut encore la refuser.
        $key = [Environment]::GetEnvironmentVariable("CMD_KEY", "User")
        if ($key) {
            $c = Get-Content $capture -Raw | ConvertFrom-Json
            $ts = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
            $h = New-Object System.Security.Cryptography.HMACSHA256
            $h.Key = [byte[]] (-split ($key -replace '..', '0x$& '))
            $mac = -join ($h.ComputeHash([Text.Encoding]::ASCII.GetBytes("$($c.cmd)|$($c.value)|$ts|$($c.nonce)")) |
                          ForEach-Object { $_.ToString("x2") })
            $fresh = '{"cmd":"' + $c.cmd + '","value":' + $c.value + ',"ts":' + $ts + ',"nonce":' + $c.nonce + ',"mac":"' + $mac + '"}'
            Test-Reject "T4.13 b" "ancien nonce, horodatage frais, MAC valide" $fresh "rejeu"
        }
    } else {
        # T4.10 : commande legitime signee par Node-RED (bouton), capturee au passage.
        $n = (Get-Lines).Count
        Invoke-RestMethod -Method Post -Uri "http://127.0.0.1:1880/inject/btn_sp100" | Out-Null
        $cmd = Wait-Line "usine/conv01/cmd" $n
        if (-not $cmd) { throw "Node-RED n'a publie aucune commande (CMD_KEY absente ?)" }
        [IO.File]::WriteAllText($capture, $cmd)
        # Acceptee = aucune alarme de rejet. (La telemetrie publie la consigne ACTIVE, qui
        # reste 0 tant que la machine est a l'ARRET : on ne peut pas la lire ici. Preuve
        # complementaire : T4.12 refuse le rejeu pour "nonce deja utilise", donc le nonce
        # a bien ete accepte et enregistre.)
        $alarm = Wait-Line "usine/conv01/alarm" $n 3
        $got = if ($alarm) { ($alarm | ConvertFrom-Json).reason } else { "aucune alarme" }
        Add-Result "T4.10" "commande signee (bouton Node-RED)" "acceptee (aucune alarme)" $got (-not $alarm)

        $c = $cmd | ConvertFrom-Json
        Test-Reject "T4.11 a" "commande sans mac" '{"cmd":"setpoint","value":200}' "mac absent"

        $forged = $cmd -replace '"value":100', '"value":250'
        Test-Reject "T4.11 b" "valeur modifiee apres signature (100 -> 250)" $forged "mac invalide"

        Test-Reject "T4.12" "rejeu de la commande capturee" $cmd "rejeu"

        # Signature valide mais horodatage vieux de 2 min (necessite la cle CMD_KEY).
        $key = [Environment]::GetEnvironmentVariable("CMD_KEY", "User")
        if ($key) {
            $ts = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() - 120
            $nonce = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() + 1000
            $h = New-Object System.Security.Cryptography.HMACSHA256
            $h.Key = [byte[]] (-split ($key -replace '..', '0x$& '))
            $mac = -join ($h.ComputeHash([Text.Encoding]::ASCII.GetBytes("setpoint|120|$ts|$nonce")) |
                          ForEach-Object { $_.ToString("x2") })
            $old = '{"cmd":"setpoint","value":120,"ts":' + $ts + ',"nonce":' + $nonce + ',"mac":"' + $mac + '"}'
            Test-Reject "T4.11 c" "signature valide, horodatage de -120 s" $old "horodatage"
        }

        # Remise a zero de la consigne par une commande legitime.
        Invoke-RestMethod -Method Post -Uri "http://127.0.0.1:1880/inject/btn_sp0" | Out-Null
        Write-Host "Commande capturee pour T4.13 : $capture"
        Write-Host "T4.13 : redemarrer l'ESP32 (bouton RST), attendre sa reconnexion, puis : .\test-hmac.ps1 -Replay"
    }
} finally {
    Stop-Process -Id $p.Id -ErrorAction SilentlyContinue
}
$results | Format-Table -AutoSize -Wrap | Out-String -Width 200 | Write-Host
$ko = @($results | Where-Object Resultat -ne "OK").Count
Write-Host ("{0}/{1} essais OK" -f ($results.Count - $ko), $results.Count)
