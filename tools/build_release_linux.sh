#!/usr/bin/env bash
set -euo pipefail

VERSION="${1:-}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$REPO_ROOT"

if [[ -z "$VERSION" ]]; then
  if TAG="$(git describe --tags --exact-match 2>/dev/null)"; then
    VERSION="${TAG#v}"
  else
    VERSION="0.1.0-alpha.1"
  fi
fi

BUILD_DIR="$REPO_ROOT/build/linux-release"
BIN_PATH="$REPO_ROOT/bin/Linux/main"
PKG_NAME="Branquinho-v${VERSION}-linux-x86_64"
DIST_ROOT="$REPO_ROOT/dist"
STAGE_DIR="$DIST_ROOT/$PKG_NAME"
TAR_PATH="$DIST_ROOT/${PKG_NAME}.tar.gz"

echo "[1/4] Configurando CMake (Linux Release + strip)..."
cmake -S "$REPO_ROOT" -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_EXE_LINKER_FLAGS="-s"

JOBS="$(nproc 2>/dev/null || echo 4)"
echo "[2/4] Compilando main ($JOBS threads)..."
cmake --build "$BUILD_DIR" -j "$JOBS"

if [[ ! -f "$BIN_PATH" ]]; then
  echo "Erro: executavel nao encontrado em $BIN_PATH" >&2
  exit 1
fi

echo "[3/4] Montando pacote Linux (somente arquivos de runtime)..."
rm -rf "$STAGE_DIR" "$TAR_PATH"
mkdir -p "$STAGE_DIR/bin/Linux" "$STAGE_DIR/src/shaders" "$STAGE_DIR/data"

cp "$BIN_PATH" "$STAGE_DIR/bin/Linux/main"
chmod +x "$STAGE_DIR/bin/Linux/main"
cp "$REPO_ROOT"/src/shaders/*.glsl "$STAGE_DIR/src/shaders/"
[[ -f "$REPO_ROOT/README.md" ]] && cp "$REPO_ROOT/README.md" "$STAGE_DIR/"

cat > "$STAGE_DIR/Branquinho.sh" << 'EOF'
#!/usr/bin/env bash
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$DIR/bin/Linux/main" "$@"
EOF
chmod +x "$STAGE_DIR/Branquinho.sh"

rsync -a \
  --exclude='*.blend' \
  --exclude='*.blend1' \
  --exclude='*.psd' \
  --exclude='*.exr' \
  --exclude='*.fbx' \
  --exclude='*.zip' \
  --exclude='*.rar' \
  --exclude='*.o3d' \
  --exclude='*.backup.*' \
  --exclude='*.pre_*' \
  --exclude='*_preview.png' \
  --exclude='/test-terrain/' \
  --exclude='/duck/source/' \
  --exclude='/terrain/backup_mats/' \
  --exclude='/branquinho_v2/Model/' \
  --exclude='/vale.png' \
  --exclude='/vale_backup.png' \
  --exclude='/vale_processed_backup.png' \
  --exclude='/vale_processed.pre_dam_lift.png' \
  --exclude='/vale_processed.pre_editor.png' \
  --exclude='/terrain/osm_cache.json' \
  --exclude='/terrain/valid_mask.png' \
  --exclude='/terrain/trees_base.txt' \
  --exclude='/terrain/instances.json' \
  --exclude='/textures/FONTES.txt' \
  "$REPO_ROOT/data/" "$STAGE_DIR/data/"

echo "[4/4] Compactando $TAR_PATH..."
GZIP=-9 tar -C "$DIST_ROOT" -czf "$TAR_PATH" "$PKG_NAME"
ls -lh "$TAR_PATH"
