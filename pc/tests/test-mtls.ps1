# Tests des etapes 4.2 (mTLS) et 4.3 (ACL) contre le broker sur 8883.
# Un abonne "nodered" ecoute usine/# ; chaque essai publie un message unique et on regarde
# s'il arrive (MQTT 3.1.1 ne previent pas l'emetteur d'un refus d'ACL : le message disparait).
# Usage : powershell -ExecutionPolicy Bypass -File pc\tests\test-mtls.ps1
param(
    [string]$Broker = "localhost",
    [string]$Pki = (Join-Path $PSScriptRoot "..\pki"),
    [string]$Bin = "D:\IoT\Mosquitto"
)
$ErrorActionPreference = "Continue"
$pub = Join-Path $Bin "mosquitto_pub.exe"; $sub = Join-Path $Bin "mosquitto_sub.exe"
function Get-Tls([string]$who) {
    @("--cafile", "$Pki\ca.crt", "--cert", "$Pki\$who.crt", "--key", "$Pki\$who.key")
}
$results = @()
function Add-Result([string]$test, [bool]$ok, [string]$detail) {
    $script:results += [pscustomobject]@{ Test = $test; Resultat = $(if ($ok) { "OK" } else { "ECHEC" }); Detail = $detail }
}

# Abonne temoin (nodered) pendant tous les essais
$out = Join-Path $env:TEMP "mtls-sub.txt"; Remove-Item $out -ErrorAction SilentlyContinue
$subArgs = @("-h", $Broker, "-p", "8883", "-t", "usine/#", "-t", "ids/#", "-v", "-W", "60") + (Get-Tls nodered)
$proc = Start-Process -FilePath $sub -ArgumentList $subArgs -RedirectStandardOutput $out -NoNewWindow -PassThru
Start-Sleep -Milliseconds 1500
if ($proc.HasExited) { Add-Result "abonne nodered (certificat valide)" $false "connexion refusee"; $results | Format-Table -AutoSize; exit 1 }
Add-Result "abonne nodered (certificat valide)" $true "connecte en mTLS"

# Publie et renvoie le code de sortie de mosquitto_pub
function Send([string[]]$extra, [string]$topic, [string]$msg) {
    $a = @("-h", $Broker, "-p", "8883", "-t", $topic, "-m", $msg, "-q", "1") + $extra
    $e = & $pub @a 2>&1; return @{ code = $LASTEXITCODE; err = ($e | Out-String).Trim() }
}

# Essais : [nom, options TLS, sujet, doit arriver ?]
$tag = Get-Random
$cases = @(
    @("conv01 publie sa telemetrie",           (Get-Tls conv01),  "usine/conv01/telemetry", $true),
    @("conv01 publie au nom de conv02 (ACL)",  (Get-Tls conv01),  "usine/conv02/telemetry", $false),
    @("conv01 publie une commande (ACL)",      (Get-Tls conv01),  "usine/conv01/cmd",       $false),
    @("nodered publie une commande",           (Get-Tls nodered), "usine/conv01/cmd",       $true),
    @("ids publie une alerte",                 (Get-Tls ids),     "ids/alert",              $true),
    @("ids publie une commande (ACL)",         (Get-Tls ids),     "usine/conv01/cmd",       $false)
)
$i = 0
foreach ($c in $cases) {
    $i++; $msg = "essai-$tag-$i"
    $r = Send $c[1] $c[2] $msg
    $c += $msg, $r.code
    Set-Variable -Name "case$i" -Value $c
}

# Connexions qui doivent etre refusees pendant la poignee de main TLS
$r = Send @("--cafile", "$Pki\ca.crt") "usine/conv01/telemetry" "sans-certificat-$tag"
Add-Result "client SANS certificat" ($r.code -ne 0) ("code " + $r.code + " : " + ($r.err -split "`n")[0])
$r = Send @() "usine/conv01/telemetry" "en-clair-$tag"
Add-Result "client en clair sur 8883" ($r.code -ne 0) ("code " + $r.code + " : " + ($r.err -split "`n")[0])

Start-Sleep -Seconds 2
Stop-Process -Id $proc.Id -ErrorAction SilentlyContinue
$recu = if (Test-Path $out) { Get-Content $out -Raw } else { "" }
for ($k = 1; $k -le $i; $k++) {
    $c = Get-Variable -Name "case$k" -ValueOnly
    $arrive = $recu -match [regex]::Escape($c[4])
    $detail = "pub code $($c[5]), " + $(if ($arrive) { "message recu" } else { "message NON recu" })
    Add-Result $c[0] ($arrive -eq $c[3]) $detail
}
$results | Format-Table -AutoSize -Wrap
