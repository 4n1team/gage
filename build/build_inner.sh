#!/bin/bash
# runs inside the an1-symbian container, cwd = build dir (/w). Env: PRO TGT UID3 PKGNAME VER OUT CAPS STARTUP EXTRA_PKG_FILE
set -euo pipefail
. /src/env.sh
qmake -spec /toolchain/sdk/mkspecs/symbian-gcce "GOS_CAPS=$CAPS" $PRO
rm -f $TGT.exe ${TGT}_unc.exe $OUT.sis
set +e
make -j2 > make.log 2>&1
MRC=$?
set -e
grep -E -i "error|warning|undefined" make.log | grep -v -i "epoc32/include\|/toolchain/sdk/include\|note:\|symbian-gcce-link\|jpeg/j" | head -60 || true
if [ $MRC -ne 0 ]; then echo "BUILD FAILED (make rc $MRC)"; exit 1; fi
test -f $TGT.exe
DRV='!'
EXTRA=""
if [ "${STARTUP:-0}" = "1" ]; then
  # Startup List Management API: boot-time start of the exe (exe must be on C:)
  U=$(echo ${UID3#0x} | tr A-F a-f)
  cat > startup.rss <<EOF
#include <startupitem.rh>
RESOURCE STARTUP_ITEM_INFO gosstart
{
executable_name = "c:\\\\sys\\\\bin\\\\$TGT.exe";
recovery = EStartupItemExPolicyNone;
}
EOF
  cpp -nostdinc -undef -I/toolchain/sdk/epoc32/include -I/toolchain/sdk/epoc32/include/mw -I/toolchain/sdk/epoc32/include/platform -I/toolchain/sdk/epoc32/include/platform/mw startup.rss > startup.rpp
  rcomp -u -s./startup.rpp -o./$U.rsc
  DRV='c'
  EXTRA="\"$U.rsc\"-\"c:\\private\\101f875a\\import\\[$U].rsc\""
fi
{
  echo '&EN'
  echo "#{\"$PKGNAME\"},($UID3),${VER}"
  echo '%{"AN1"}'
  echo ':"AN1"'
  echo '[0x20022E6D],0,0,0,{"Symbian^3"}'
  echo '(0x2001E61C),4,7,4,{"Qt"}'
  echo "\"$TGT.exe\"-\"$DRV:\\sys\\bin\\$TGT.exe\""
  echo "\"$TGT.rsc\"-\"$DRV:\\resource\\apps\\$TGT.rsc\""
  echo "\"${TGT}_reg.rsc\"-\"$DRV:\\private\\10003a3f\\import\\apps\\${TGT}_reg.rsc\""
  [ -n "$EXTRA" ] && echo "$EXTRA"
  [ -f extra.pkg ] && cat extra.pkg
  true
} > app.pkg
tail -6 app.pkg
makesis app.pkg unsigned.sis >/dev/null
signsis unsigned.sis $OUT.sis /sign/an1dev.cer /sign/an1dev.key
cmd=$(grep -o "/toolchain/sdk/bin/elf2e32_qtwrapper[^&]*" Makefile | head -1)
cmd=${cmd/--output=.\/$TGT.exe/--output=./${TGT}_unc.exe}
cmd=${cmd/--compressionmethod inflate/--compressionmethod none}
eval "$cmd" >/dev/null
