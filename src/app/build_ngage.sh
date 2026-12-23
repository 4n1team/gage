#!/bin/bash
# Build NGage.sis on the build host. Own tree only (~/n808build/ngage_layer); shared scripts are used read-only.
set -euo pipefail
APP=$HOME/n808build/app
SIGN=$HOME/n808build/bridge_src/signing
GOS=$HOME/n808build/gos_apps
ROOT=${ROOT:-$HOME/n808build/ngage_layer}
TGT=NGage; PRO=ngage.pro; UID3=0xE0A11841; PKGNAME="GAGE"; VER=${VER:-0,1,0}; OUT=NGage
# 0.6.0: only user-grantable capabilities, so a self-signed SIS installs on a stock (not hacked) Belle phone.
# Executable chunks (RChunk::CreateLocalCode), the low heap block, public folders on E:/F:, audio, sensors, RemCon need none of the system ones.
CAPS=${CAPS:-"LocalServices ReadUserData WriteUserData UserEnvironment"}
B=$ROOT/appbuild
rm -rf "$B"; mkdir -p "$B" "$ROOT/out"
cp $ROOT/src/app/* $ROOT/src/core/* "$B/"
echo "#define GAGE_VER \"v${VER//,/.}\"" > "$B/gage_ver.h"   # the version shown inside the app = the package version
# 0.6.4: files installed with the app (menu pieces, font atlases): src/assets/<file> -> !:\private\E0A11841\data\_skin\ui\<file>
if [ -d $ROOT/src/assets ]; then
  : > "$B/extra.pkg"
  for f in $ROOT/src/assets/*; do bn=$(basename "$f"); cp "$f" "$B/ui_$bn"; printf '"ui_%s"-"!:\\private\\E0A11841\\data\\_skin\\ui\\%s"\n' "$bn" "$bn" >> "$B/extra.pkg"; done
fi
# the symbol-name table the core resolves the games' imports by: src/db/names.db -> !:\private\E0A11841\data\names.db (without it games miss functions)
if [ -f $ROOT/src/db/names.db ]; then cp $ROOT/src/db/names.db "$B/db_names.db"; printf '"db_names.db"-"!:\\private\\E0A11841\\data\\names.db"\n' >> "$B/extra.pkg"; fi
# the game skin (GΔGE v1, no third-party marks): src/skin/<file> -> !:\private\E0A11841\data\_skin\<file>
if [ -d $ROOT/src/skin ]; then
  for f in $ROOT/src/skin/*; do bn=$(basename "$f"); cp "$f" "$B/sk_$bn"; printf '"sk_%s"-"!:\\private\\E0A11841\\data\\_skin\\%s"\n' "$bn" "$bn" >> "$B/extra.pkg"; done
fi
# 0.6.9: optional skins (photo Classic / QD): src/skins/<name>/<file> -> !:\private\E0A11841\data\_skin\<name>\<file>
if [ -d $ROOT/src/skins ]; then
  for d in $ROOT/src/skins/*/; do sn=$(basename "$d"); for f in "$d"*; do bn=$(basename "$f"); cp "$f" "$B/s_${sn}_$bn"; printf '"s_%s_%s"-"!:\\private\\E0A11841\\data\\_skin\\%s\\%s"\n' "$sn" "$bn" "$sn" "$bn" >> "$B/extra.pkg"; done; done
fi
# 0.0.9: our own game as a .zip in the inbox (the app unpacks it into the games folder on the first scan; the installer refuses game binaries outside \sys\bin): src/bundle/<file>.zip -> !:\GAGE\inbox\<file>.zip
if [ -d $ROOT/src/bundle ]; then
  for f in $ROOT/src/bundle/*.zip; do bn=$(basename "$f"); cp "$f" "$B/g_$bn"; printf '"g_%s"-"!:\\GAGE\\inbox\\%s"\n' "$bn" "$bn" >> "$B/extra.pkg"; done
fi
cp "$GOS"/build_inner.sh "$B/_inner.sh"
sudo -n docker run --rm --network=none --user "$(id -u):$(id -g)" \
  -v $APP/toolchain/root:/toolchain -v $APP/toolchain:/src:ro -v $SIGN:/sign:ro -v "$B":/w -w /w \
  -e VER="$VER" -e CAPS="$CAPS" -e PRO="$PRO" -e TGT="$TGT" -e UID3="$UID3" -e PKGNAME="$PKGNAME" -e OUT="$OUT" -e STARTUP=0 \
  an1-symbian:1 bash /w/_inner.sh || { echo "--- make.log tail"; grep -n -i "error" "$B/make.log" | head -40; exit 1; }
echo "== e32info"; python3 $APP/toolchain/e32info.py $B/$TGT.exe | head -8
echo "== checkimports"; python3 $APP/toolchain/checkimports.py $B/${TGT}_unc.exe $HOME/n808build/fs_core/sys/bin | tail -6 || true
cp $B/$OUT.sis $ROOT/out/
cd $ROOT/out && sha256sum $OUT.sis && ls -l $OUT.sis
