# Composant health_model (lot 5, etape 5.5) : modele Edge Impulse + pont C.
#
#   ei/          export « C++ library » d'Edge Impulse, decompresse tel quel (a remplacer
#                en entier a chaque nouvel export ; son CMakeLists.txt, prevu pour Zephyr,
#                n'est pas utilise)
#   ei_bridge.*  notre code : fonction C appelable depuis ai.c
#
# Choix des sources : comme la branche ESP32 du CMake officiel (ei/edge-impulse-sdk/cmake/
# zephyr/CMakeLists.txt) : tout le .c/.cc/.cpp hors CMSIS, + arm_rms_f32.c, + l'assembleur
# ESP-NN (acceleration int8 de l'ESP32-S3). Les dossiers porting/<autre plateforme> sont
# compiles mais vides (#if EI_PORTING_xxx).
#
# esp-dsp : le SDK en embarque sa propre copie (porting/espressif/esp-dsp), qui ferait
# doublon avec le composant espressif/esp-dsp utilise par ai.c (memes symboles a l'edition
# de liens). On exclut ses sources et on le fait pointer sur le composant du projet
# (EIDSP_USE_ESP_DSP=1, PRIV_REQUIRES espressif__esp-dsp ; en-tetes identiques, v1.8.2).
# Sans esp-dsp, sa FFT passe par kissfft, qui recalcule ses tables de cosinus en double a
# chaque appel : l'ESP32-S3 n'a pas de calcul double materiel -> ~100 ms par inference.
# La table de la FFT est initialisee une fois par ai.c (dsps_fft2r_init_fc32, 512 points) :
# l'appel du SDK ne fait alors plus rien, et sa FFT de 256 points utilise la meme table.

set(EI ${CMAKE_CURRENT_LIST_DIR}/ei)

file(GLOB_RECURSE EI_SRCS
     "${EI}/edge-impulse-sdk/*.c"
     "${EI}/edge-impulse-sdk/*.cc"
     "${EI}/edge-impulse-sdk/*.cpp"
     "${EI}/tflite-model/*.cpp")
list(FILTER EI_SRCS EXCLUDE REGEX "/edge-impulse-sdk/CMSIS/")
list(FILTER EI_SRCS EXCLUDE REGEX "/porting/espressif/esp-dsp/")
list(APPEND EI_SRCS "${EI}/edge-impulse-sdk/CMSIS/DSP/Source/StatisticsFunctions/arm_rms_f32.c")

file(GLOB_RECURSE EI_ASM "${EI}/edge-impulse-sdk/porting/espressif/ESP-NN/*.S")

idf_component_register(SRCS "ei_bridge.cpp" ${EI_SRCS} ${EI_ASM}
                       INCLUDE_DIRS "."
                       PRIV_INCLUDE_DIRS "${EI}"
                                         "${EI}/edge-impulse-sdk"
                                         "${EI}/edge-impulse-sdk/porting/espressif/ESP-NN"
                                         "${EI}/edge-impulse-sdk/porting/espressif/ESP-NN/include"
                                         "${EI}/edge-impulse-sdk/porting/espressif/ESP-NN/src/common"
                       PRIV_REQUIRES esp_timer espressif__esp-dsp)

target_compile_definitions(${COMPONENT_LIB} PRIVATE
    EIDSP_USE_ESP_DSP=1
    EI_CLASSIFIER_TFLITE_ENABLE_ESP_NN=1
    asm=__asm__)                                  # requis par les en-tetes ESP-NN

# Les fichiers .S d'ESP-NN sont gardes par EI_CLASSIFIER_TFLITE_ENABLE_ESP_NN_S3, que le SDK
# deduit de CONFIG_IDF_TARGET_ESP32S3 (sdkconfig.h)... que l'assembleur ne voit pas : sans
# cette ligne ils sont vides et l'edition de liens echoue (esp_nn_*_esp32s3 introuvable).
if(CONFIG_IDF_TARGET_ESP32S3)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE EI_CLASSIFIER_TFLITE_ENABLE_ESP_NN_S3=1)
endif()

# Code genere : ses avertissements ne nous concernent pas (et ESP-IDF en fait des erreurs).
# Notre ei_bridge.cpp, lui, garde tous les avertissements.
set_source_files_properties(${EI_SRCS} PROPERTIES COMPILE_OPTIONS "-w;-Wno-error")
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>)

# Le projet est compile en -Og (option « Debug » de menuconfig, pratique pour deboguer).
# Pour le modele seul on optimise (gain modeste : 112 -> 103 ms, le gros venait de kissfft).
# -O2 place apres -Og l'emporte, et ne touche que ce composant.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
# En -O2, GCC signale dans le code du SDK (numpy.hpp, ei_flatten.h) des variables « peut-etre
# non initialisees » au moment ou il le genere dans ei_bridge.cpp : le #pragma de ce fichier ne
# suffit pas. On les garde en avertissement (visibles) sans bloquer la compilation.
set_source_files_properties(ei_bridge.cpp PROPERTIES COMPILE_OPTIONS
    "-Wno-error=uninitialized;-Wno-error=maybe-uninitialized")
