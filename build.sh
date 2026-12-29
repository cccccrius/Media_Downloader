#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

echo "=== [1/3] Vérification des prérequis de compilation (Qt6 + GTK4) ==="
REQUIRED_PKGS=(
    build-essential cmake pkg-config
    qt6-base-dev
    libgtk-4-dev libsoup-3.0-dev libjson-glib-dev libglib2.0-dev-bin
    binutils python3-pil
)
MISSING_PKGS=()
for pkg in "${REQUIRED_PKGS[@]}"; do
    if ! dpkg -s "$pkg" >/dev/null 2>&1; then
        MISSING_PKGS+=("$pkg")
    fi
done

if [ ${#MISSING_PKGS[@]} -gt 0 ]; then
    echo "Installation des paquets manquants : ${MISSING_PKGS[*]}"
    sudo apt-get update
    sudo apt-get install -y "${MISSING_PKGS[@]}"
else
    echo "Tous les prérequis système sont présents."
fi

# Génération de l'icône PNG commune dans qt/ et gtk/
mkdir -p "$SCRIPT_DIR/qt" "$SCRIPT_DIR/gtk"
python3 - "$SCRIPT_DIR/qt/icon.png" "$SCRIPT_DIR/gtk/icon.png" << 'PYEOF'
import sys
from PIL import Image, ImageDraw

size = 256
img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
draw = ImageDraw.Draw(img)
draw.rounded_rectangle([16, 48, size - 16, size - 48], radius=44, fill=(255, 0, 0, 255))
draw.polygon([(104, 92), (104, size - 92), (168, size // 2)], fill=(255, 255, 255, 255))
for out in sys.argv[1:]:
    img.save(out, "PNG")
PYEOF

echo "=== [2/3] Compilation de la version Qt6 (medias_downloader_qt) ==="
rm -rf "$SCRIPT_DIR/build_qt"
cmake -S "$SCRIPT_DIR/qt" -B "$SCRIPT_DIR/build_qt" -DCMAKE_BUILD_TYPE=Release
cmake --build "$SCRIPT_DIR/build_qt" -j"$(nproc)"
strip "$SCRIPT_DIR/build_qt/medias_downloader_qt"
cp "$SCRIPT_DIR/build_qt/medias_downloader_qt" "$SCRIPT_DIR/medias_downloader_qt"
rm -rf "$SCRIPT_DIR/build_qt"

echo "=== [3/3] Compilation de la version GTK4 (medias_downloader_gtk) ==="
rm -rf "$SCRIPT_DIR/build_gtk"
cmake -S "$SCRIPT_DIR/gtk" -B "$SCRIPT_DIR/build_gtk" -DCMAKE_BUILD_TYPE=Release
cp "$SCRIPT_DIR/gtk/icon.png" "$SCRIPT_DIR/build_gtk/icon.png"
cmake --build "$SCRIPT_DIR/build_gtk" -j"$(nproc)"
strip "$SCRIPT_DIR/build_gtk/medias_downloader_gtk"
cp "$SCRIPT_DIR/build_gtk/medias_downloader_gtk" "$SCRIPT_DIR/medias_downloader_gtk"
rm -rf "$SCRIPT_DIR/build_gtk"

echo "=== Compilation terminée ==="
echo " - ./medias_downloader_qt"
echo " - ./medias_downloader_gtk"
