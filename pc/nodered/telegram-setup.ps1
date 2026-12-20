# Configure le bot Telegram des alertes (lot 6, etape 6.5). A lancer une fois, soi-meme.
# Avant : creer le bot avec @BotFather (/newbot), puis lui envoyer un message quelconque.
#
# Le jeton est un secret : saisi masque, jamais affiche, range dans les variables
# d'environnement de l'utilisateur Windows (TELEGRAM_TOKEN, TELEGRAM_CHAT_ID). Node-RED les
# lit au demarrage (start-nodered.ps1) ; rien ne va dans flows.json ni dans Git.
#
# Usage : powershell -ExecutionPolicy Bypass -File pc\nodered\telegram-setup.ps1
$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$secure = Read-Host 'Jeton du bot (masque)' -AsSecureString
$ptr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($secure)
$token = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($ptr).Trim()
[Runtime.InteropServices.Marshal]::ZeroFreeBSTR($ptr)
if ($token -notmatch '^\d+:[\w-]{30,}$') { Write-Host 'Ce texte ne ressemble pas a un jeton de bot.' -ForegroundColor Red; exit 1 }

# Une erreur web contient l'URL, donc le jeton : on n'affiche que le code.
function Invoke-Bot([string]$method, $body) {
    try { Invoke-RestMethod -Method Post -Uri "https://api.telegram.org/bot$token/$method" -Body $body }
    catch { Write-Host "Telegram : echec de $method (code $([int]$_.Exception.Response.StatusCode))" -ForegroundColor Red; exit 1 }
}

$bot = (Invoke-Bot 'getMe' @{}).result
Write-Host "Bot reconnu : @$($bot.username)"
$chats = @((Invoke-Bot 'getUpdates' @{}).result | ForEach-Object { $_.message.chat } |
    Where-Object { $_ -and $_.type -eq 'private' } | Sort-Object id -Unique)
if ($chats.Count -eq 0) { Write-Host "Aucun message recu : ecrire « bonjour » a @$($bot.username), puis relancer." -ForegroundColor Yellow; exit 1 }
$i = 0
if ($chats.Count -gt 1) {
    # N'importe qui peut ecrire a un bot : choisir le bon destinataire
    for ($k = 0; $k -lt $chats.Count; $k++) { Write-Host "  [$k] $($chats[$k].first_name) @$($chats[$k].username)" }
    $i = [int](Read-Host 'Numero du destinataire')
}
$chat = $chats[$i]
Write-Host "Destinataire : $($chat.first_name) @$($chat.username)"
if ((Read-Host 'Enregistrer et envoyer un message de test ? (o/n)') -ne 'o') { exit 0 }

[Environment]::SetEnvironmentVariable('TELEGRAM_TOKEN', $token, 'User')
[Environment]::SetEnvironmentVariable('TELEGRAM_CHAT_ID', [string]$chat.id, 'User')
[void](Invoke-Bot 'sendMessage' @{ chat_id = $chat.id; text = 'Mini-usine : alertes configurees.' })
Write-Host 'Termine. Redemarrer Node-RED pour prendre en compte les variables.' -ForegroundColor Green
