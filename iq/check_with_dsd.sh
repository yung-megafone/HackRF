#!/usr/bin/env bash
# Decode generated DMR and P25 files with DSD-FME, an independent decoder.
#   DSD=/path/to/dsd-fme iq/check_with_dsd.sh
set -euo pipefail
cd "$(dirname "$0")"
dsd=${DSD:-dsd-fme}; py=${PYTHON:-python3}
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
"$py" -m labiq gen dmr --colour-code 7 --freq 440.5e6 --out "$tmp/dmr"
"$py" -m labiq gen p25 --nac 0x293 --freq 440.5e6 --out "$tmp/p25"
for m in dmr p25; do
    "$py" flowgraphs/rx_nfm.py --discriminator --file "$tmp/$m.C16" --out "$tmp/$m.wav"
    timeout 60 "$dsd" -fa -i "$tmp/$m.wav" -o null >"$tmp/$m.log" 2>&1 || true
done
dmr=$(grep -a -c 'Color Code=07.*IDLE' "$tmp/dmr.log" || true)
p25=$(grep -a -c 'NAC.*293.*TDU' "$tmp/p25.log" || true)
echo "DMR idle bursts decoded: $dmr   P25 TDUs decoded: $p25"
[ "$dmr" -ge 90 ] && [ "$p25" -ge 180 ]
