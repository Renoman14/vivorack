#!/bin/bash
# Crea VivoRack.app en esta Mac. Uso:  bash Crear_Mac.sh
cd "$(dirname "$0")" || exit 1
SRC="$PWD"; WORK="$HOME/Library/Caches/VivoRackBuild"; LOG="$HOME/Desktop/VivoRack_compilacion.txt"
CMAKE_VER=3.30.5
export MACOSX_DEPLOYMENT_TARGET=11.0     # tambien para las herramientas internas de JUCE
fail() { echo; echo "No se pudo terminar: $1"; echo "Envia el archivo del Escritorio: VivoRack_compilacion.txt"; exit 1; }

[ "$(uname)" = Darwin ] || { echo "Este script es para Mac."; exit 1; }
if ! xcode-select -p >/dev/null 2>&1; then
  xcode-select --install
  echo "Se abrio una ventana de Apple. Pulsa Instalar, espera a que termine y ejecuta otra vez este comando."
  exit 0
fi
mkdir -p "$WORK" || exit 1
{ date; sw_vers; uname -m; xcode-select -p; clang --version; } > "$LOG" 2>&1

echo "1/4  Preparando herramientas..."
CMAKE="$(command -v cmake)"
if [ -z "$CMAKE" ]; then
  CMAKE="$WORK/cmake-$CMAKE_VER-macos-universal/CMake.app/Contents/bin/cmake"
  if [ ! -x "$CMAKE" ]; then
    curl -fL --retry 3 -o "$WORK/cmake.tar.gz" "https://github.com/Kitware/CMake/releases/download/v$CMAKE_VER/cmake-$CMAKE_VER-macos-universal.tar.gz" >> "$LOG" 2>&1 || fail "no se pudo descargar CMake"
    tar -xzf "$WORK/cmake.tar.gz" -C "$WORK" >> "$LOG" 2>&1 || fail "CMake llego incompleto"
  fi
fi

echo "2/4  Descargando JUCE..."
if [ ! -f "$WORK/JUCE/CMakeLists.txt" ]; then
  rm -rf "$WORK/JUCE"
  git clone --depth 1 -b 7.0.12 https://github.com/juce-framework/JUCE.git "$WORK/JUCE" >> "$LOG" 2>&1 || fail "no se pudo descargar JUCE"
fi

echo "3/4  Compilando (puede tardar varios minutos)..."
rm -rf "$WORK/build"
"$CMAKE" -G "Unix Makefiles" -S "$SRC" -B "$WORK/build" -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR="$WORK/JUCE" \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" >> "$LOG" 2>&1 || fail "fallo la configuracion"
"$CMAKE" --build "$WORK/build" --target VivoRack -j "$(sysctl -n hw.ncpu)" >> "$LOG" 2>&1 || fail "fallo la compilacion"
APP="$WORK/build/VivoRack_artefacts/Release/VivoRack.app"
[ -d "$APP" ] || fail "no aparecio VivoRack.app"

echo "4/4  Instalando..."
DEST=/Applications; [ -w "$DEST" ] || { DEST="$HOME/Applications"; mkdir -p "$DEST"; }
rm -rf "$DEST/VivoRack.app"
ditto "$APP" "$DEST/VivoRack.app" >> "$LOG" 2>&1 || fail "no se pudo copiar a $DEST"
codesign --force --deep --sign - "$DEST/VivoRack.app" >> "$LOG" 2>&1 || fail "no se pudo firmar"
echo; echo "Listo: $DEST/VivoRack.app"
open "$DEST/VivoRack.app"
