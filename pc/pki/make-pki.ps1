# Etape 4.1 : PKI de la mini-usine (courbe elliptique P-256, SHA-256).
#
#   ca.key / ca.crt          autorite de certification "Usine-CA" (10 ans).
#                            Creee UNE SEULE FOIS : si ca.key existe, elle est reutilisee.
#                            Refaire la CA obligerait a reflasher l'ESP32 et a tout redistribuer.
#   server.key / server.crt  certificat du broker Mosquitto (825 jours). Le SAN liste les
#                            adresses valides : l'ESP32 refuse un broker dont l'IP n'y est pas.
#                            Il est RE-EMIS a chaque lancement : si l'IP du PC change
#                            (autre box, jour de la demo), relancer le script avec la nouvelle IP.
#   conv01, nodered, ids     un certificat client par appareil (CN = identifiant MQTT, utilise
#                            par les ACL). Crees seulement s'ils n'existent pas.
#
# Les *.key ne sont JAMAIS versionnes (.gitignore). Sauvegarder ca.key hors du depot (cle USB).
#
# Usage : powershell -ExecutionPolicy Bypass -File pc\pki\make-pki.ps1 [-BrokerIP 192.168.11.104,10.0.0.5]
#         sans -BrokerIP : IPv4 actuelle de la carte Wi-Fi.
param(
    [string[]]$BrokerIP,
    [string]$OpenSSL = "D:\Git\usr\bin\openssl.exe",
    [string[]]$Clients = @("conv01", "nodered", "ids"),
    [switch]$ClientsOnly      # ajoute des clients sans re-emettre server.crt (ex. conv02, attaque A4)
)
# "Continue" : OpenSSL ecrit ses messages normaux sur stderr ; les erreurs sont detectees
# par le code de retour ($LASTEXITCODE) dans Invoke-OpenSSL.
$ErrorActionPreference = "Continue"
Set-Location $PSScriptRoot

function Invoke-OpenSSL {
    & $OpenSSL @args
    if ($LASTEXITCODE -ne 0) { throw "openssl $($args[0]) a echoue (code $LASTEXITCODE)" }
}

function New-EcKey([string]$file) {
    Invoke-OpenSSL ecparam -name prime256v1 -genkey -noout -out $file
}

# Signe une demande par la CA, avec un fichier d'extensions X.509 v3.
# Debut de validite fixe au 1er dec. 2026 : sans SNTP, l'ESP32 regle son horloge sur l'heure
# de compilation du firmware ; un server.crt re-emis apres cette date (jour de la demo) serait
# sinon juge "pas encore valide". -not_before / -not_after : OpenSSL 3.4 ou plus.
$NotBefore = "20261201000000Z"
function New-SignedCert([string]$name, [string]$cn, [string]$extText, [int]$days) {
    Invoke-OpenSSL req -new -key "$name.key" -subj "/CN=$cn" -out "$name.csr"
    Set-Content -Path "$name.ext" -Value $extText -Encoding Ascii
    $notAfter = (Get-Date).ToUniversalTime().AddDays($days).ToString("yyyyMMddHHmmss") + "Z"
    Invoke-OpenSSL x509 -req -in "$name.csr" -CA ca.crt -CAkey ca.key -CAcreateserial `
        -not_before $NotBefore -not_after $notAfter -sha256 -extfile "$name.ext" -out "$name.crt"
}

# --- 1. Autorite de certification -------------------------------------------------------
if (Test-Path ca.key) {
    Write-Host "CA existante reutilisee (ca.key present)" -ForegroundColor Yellow
} else {
    Write-Host "Creation de la CA Usine-CA" -ForegroundColor Cyan
    New-EcKey ca.key
    Set-Content -Path ca.ext -Encoding Ascii -Value @"
[req]
distinguished_name = dn
[dn]
[v3_ca]
basicConstraints = critical, CA:TRUE, pathlen:0
keyUsage = critical, keyCertSign, cRLSign
subjectKeyIdentifier = hash
"@
    Invoke-OpenSSL req -x509 -new -key ca.key -sha256 -days 3650 -subj "/CN=Usine-CA" `
        -config ca.ext -extensions v3_ca -out ca.crt
}

# --- 2. Certificat du broker -----------------------------------------------------------
if (-not $ClientsOnly) {
if (-not $BrokerIP) {
    $BrokerIP = @(Get-NetIPAddress -AddressFamily IPv4 -InterfaceAlias "Wi-Fi" -ErrorAction SilentlyContinue |
        Where-Object { $_.IPAddress -notlike "169.254*" } | Select-Object -ExpandProperty IPAddress)
    if (-not $BrokerIP) { throw "IP Wi-Fi introuvable : preciser -BrokerIP" }
}
# Avec -File, "a,b" arrive en une seule chaine : on la decoupe.
$BrokerIP = @($BrokerIP | ForEach-Object { $_ -split "," } | Where-Object { $_ })
$san = @("DNS:localhost", "IP:127.0.0.1") + ($BrokerIP | ForEach-Object { "IP:$_" })
Write-Host ("Certificat du broker, SAN = " + ($san -join ", ")) -ForegroundColor Cyan
if (-not (Test-Path server.key)) { New-EcKey server.key }
New-SignedCert server broker @"
basicConstraints = critical, CA:FALSE
keyUsage = critical, digitalSignature
extendedKeyUsage = serverAuth
subjectAltName = $($san -join ',')
"@ 825
}

# --- 3. Certificats clients ------------------------------------------------------------
foreach ($c in $Clients) {
    if (Test-Path "$c.crt") { Write-Host "client $c : deja present" -ForegroundColor Yellow; continue }
    Write-Host "client $c" -ForegroundColor Cyan
    New-EcKey "$c.key"
    New-SignedCert $c $c @"
basicConstraints = critical, CA:FALSE
keyUsage = critical, digitalSignature
extendedKeyUsage = clientAuth
"@ 825
}

# --- 4. Verification -------------------------------------------------------------------
Write-Host "`nVerification de la chaine :" -ForegroundColor Cyan
foreach ($f in @("server") + $Clients) { Invoke-OpenSSL verify -CAfile ca.crt "$f.crt" }
Write-Host "`nRAPPEL : copier ca.key sur une cle USB, hors du depot." -ForegroundColor Yellow
