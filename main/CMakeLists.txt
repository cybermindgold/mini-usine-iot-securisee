# Lot 4 (etape 4.4) : certificats integres au programme (EMBED_TXTFILES ajoute un '\0' final,
# exige par Mbed TLS pour le format PEM). device.key est exclu de Git (*.key) : sans lui,
# on arrete la compilation avec un message clair plutot que de produire un firmware en clair.
# CMAKE_CURRENT_LIST_DIR : dossier de ce fichier, y compris pendant la premiere passe
# d'ESP-IDF (ou CMAKE_CURRENT_SOURCE_DIR designe un autre dossier).
set(CERT_DIR "${CMAKE_CURRENT_LIST_DIR}/certs")
foreach(f ca.crt device.crt device.key)
    if(NOT EXISTS "${CERT_DIR}/${f}")
        message(FATAL_ERROR
            "main/certs/${f} manquant. Lancer pc/pki/make-pki.ps1 puis copier "
            "pc/pki/ca.crt, pc/pki/<appareil>.crt et pc/pki/<appareil>.key dans main/certs/ "
            "sous les noms ca.crt, device.crt et device.key.")
    endif()
endforeach()

idf_component_register(SRCS "collect.c" "main.c"
                            "app_state.c"
                            "shared.c"
                            "safety.c"
                            "sensors.c"
                            "control.c"
                            "ai.c"
                            "net.c"
                            "secure_cmd.c"
                            "display.c"
                            "collect.c"
                    INCLUDE_DIRS "."
                    EMBED_TXTFILES "certs/ca.crt" "certs/device.crt" "certs/device.key")
