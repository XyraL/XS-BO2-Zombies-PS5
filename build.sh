#!/bin/bash
# Builds the loader with the menu inside. Run on Linux or in WSL. See docs/BUILDING.md.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
sdk=${PS5_PAYLOAD_SDK:-/opt/ps5-payload-sdk}
gscc=${GSCC:?Set GSCC to the path of the gscc script compiler, see docs/BUILDING.md}
out="$here/xyral-bo2-zm-v0.1.elf"
cd "$here/src"
"$gscc" maps/mp/gametypes_zm/_clientids.gsc "$here/menu/xyral_zm.gsc" menu.gscbin
"$sdk/bin/prospero-clang" -std=gnu11 -Wall -Wextra -Werror -Os -o "$out" main.c hook.S script.S -lSceNotification
echo "built $out ($(stat -c%s "$out") bytes)"
