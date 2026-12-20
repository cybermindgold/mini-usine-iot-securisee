# Lance Node-RED avec les secrets lus dans les variables d'environnement de l'utilisateur
# Windows (jamais dans Git) :
#   NODE_RED_CREDENTIAL_SECRET  chiffre flows_cred.json (jeton InfluxDB)
#   TELEGRAM_TOKEN, TELEGRAM_CHAT_ID  bot des alertes (lot 6.5) ; absents = pas d'envoi
#   CMD_KEY                     cle HMAC des commandes (lot 4.6), = CMD_KEY_HEX de secrets.h
# Utile car une fenetre ouverte avant la creation d'une variable ne la voit pas.
foreach ($name in 'NODE_RED_CREDENTIAL_SECRET', 'CMD_KEY', 'TELEGRAM_TOKEN', 'TELEGRAM_CHAT_ID') {
    $v = [Environment]::GetEnvironmentVariable($name, 'User')
    if (-not $v) { Write-Warning "$name absente : voir docs (lot 3 / lot 4.6)"; continue }
    Set-Item -Path "env:$name" -Value $v
}
& 'D:\IoT\npm\node-red.cmd' -u 'D:\IoT\node-red'
