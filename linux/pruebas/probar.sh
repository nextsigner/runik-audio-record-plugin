#!/bin/sh
# Prueba el micrófono del celular por USB con un adb de mentira: no hace falta celular, ni Qt, ni ALSA
set -e
cd "$(dirname "$0")"
PRUEBA_TMP=$(mktemp -d); export PRUEBA_TMP
trap 'rm -rf "$PRUEBA_TMP"' EXIT
g++ -std=c++17 -Wall -Wextra -g ${SANEAR:-} prueba.cpp ../aaudio/celular_usb.cpp -o "$PRUEBA_TMP/prueba" -pthread
touch "$PRUEBA_TMP/jar"
export SCRCPY_SERVER_PATH="$PRUEBA_TMP/jar" RUNIK_USB_SYS="$PRUEBA_TMP/sys"
# Un celular enchufado, como lo muestra /sys (no va en el repositorio: Android no acepta ":" en los nombres)
U="$RUNIK_USB_SYS/1-2"; mkdir -p "$U" "$U:1.1"
echo PRUEBA1 > "$U/serial"; echo "moto de prueba" > "$U/product"
echo ff > "$U:1.1/bInterfaceClass"; echo 42 > "$U:1.1/bInterfaceSubClass"; echo 01 > "$U:1.1/bInterfaceProtocol"
for m in normal corta falla sinpermiso; do PATH="$PWD/bin:$PATH" PRUEBA_MODO=$m "$PRUEBA_TMP/prueba" $m; done
mkdir "$PRUEBA_TMP/vacio"
PATH="$PRUEBA_TMP/vacio" "$PRUEBA_TMP/prueba" falla
g++ -std=c++17 -Wall -Wextra -O2 colchon.cpp -o "$PRUEBA_TMP/colchon" && "$PRUEBA_TMP/colchon"
echo; tail -4 "$PRUEBA_TMP/pedidos"; echo "Todo bien"
