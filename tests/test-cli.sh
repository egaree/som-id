#!/usr/bin/env bash
#
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Walter Dal Mut
#
# test-cli.sh — exercise the som-id tool against a plain file standing in
# for the EEPROM.
#
#   tests/test-cli.sh [DIR]
#
# DIR holds the already-built binaries DIR/som-id and DIR/tests/test
# (default: the current directory). Nothing is compiled here, so the same
# script runs on cross-built binaries under qemu-user. The expected records
# are built independently in Python (struct + binascii.crc_hqx), not with
# the code under test.
#
set -uo pipefail

DIR="$(cd "${1:-.}" && pwd)"
SOMID="$DIR/som-id"
UNIT="$DIR/tests/test"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

failures=0
ok()   { echo "ok    $*"; }
fail() { echo "FAIL  $*"; failures=$((failures + 1)); }

[ -x "$SOMID" ] || { echo "FAIL  $SOMID not found or not executable"; exit 1; }
[ -x "$UNIT" ]  || { echo "FAIL  $UNIT not found or not executable"; exit 1; }

# expect <exit code> <description> -- command...
# runs the command, stores stdout in $OUT and stderr in $ERR
expect() {
	local want=$1 what=$2 rc
	shift 3
	"$@" > "$T/out" 2> "$T/err"
	rc=$?
	OUT="$(cat "$T/out")"
	ERR="$(cat "$T/err")"
	if [ "$rc" -eq "$want" ]; then
		ok "$what (exit $rc)"
	else
		fail "$what: exit $rc, expected $want"
		sed 's/^/      out: /' "$T/out"
		sed 's/^/      err: /' "$T/err"
	fi
}

has_line() { printf '%s\n' "$OUT" | grep -qx -- "$1"; }

check_line() {
	if has_line "$1"; then ok "  $1"; else fail "  missing line '$1' in: $(echo "$OUT" | tr '\n' ' ')"; fi
}

blank() { head -c 256 /dev/zero | tr '\0' '\377' > "$1"; }

# record.py OUT [key=value...]: the reference record, then the overrides,
# CRC recomputed unless nocrc=1. Bytes 0x40..0xFF are 0xFF.
cat > "$T/record.py" <<'EOF'
import binascii, struct, sys
f = dict(magic=b'SMID', version=0x10, rev=1, product=1, variant=0, ddr=0,
         ram=64, mac0='001122334455', mac1='001122334457',
         serial='MA264800017C', flip=-1, nocrc=0)
for kv in sys.argv[2:]:
    k, v = kv.split('=', 1)
    f[k] = v.encode() if k == 'magic' else (v if k in ('mac0', 'mac1', 'serial') else int(v, 0))
r  = f['magic'] + bytes([f['version'], f['rev']]) + struct.pack('<H', f['product'])
r += bytes([f['variant'], f['ddr']]) + struct.pack('<H', f['ram']) + bytes(4)
r += bytes.fromhex(f['mac0']) + bytes.fromhex(f['mac1']) + f['serial'].encode() + bytes(22)
crc = binascii.crc_hqx(r, 0xffff)
r = bytearray(r + struct.pack('<H', crc))
if f['flip'] >= 0:
    r[f['flip']] ^= 1
open(sys.argv[1], 'wb').write(bytes(r) + b'\xff' * 192)
EOF
record() { python3 "$T/record.py" "$@"; }

E="$T/eeprom"

echo "== unit tests"
expect 0 "tests/test" -- "$UNIT"

echo "== blank EEPROM"
blank "$E"
expect 0 "show on a blank EEPROM" -- "$SOMID" -d "$E" show
check_line "status=blank"
expect 1 "verify on a blank EEPROM" -- "$SOMID" -d "$E" verify

echo "== write"
expect 0 "write" -- "$SOMID" -d "$E" write --product 0x0001 --rev 1 --ram 64 \
	--serial MA264800017C --mac0 00:11:22:33:44:55 --mac1 00:11:22:33:44:57
record "$T/expected"
if cmp -s "$E" "$T/expected"; then ok "written record matches the Python reference byte for byte"
else fail "written record differs from the Python reference"; cmp -l "$E" "$T/expected" | head; fi

expect 0 "show after write" -- "$SOMID" -d "$E" show
want="status=ok
version=1.0
product=0x0001
rev=1
variant=0
ddr=0
ram_mib=64
mac0=00:11:22:33:44:55
mac1=00:11:22:33:44:57
serial=MA264800017C
invalid="
if [ "$OUT" = "$want" ]; then ok "show prints the exact key=value block"
else fail "show output differs:"; diff <(echo "$want") <(echo "$OUT") | sed 's/^/      /'; fi
expect 0 "verify after write" -- "$SOMID" -d "$E" verify

echo "== no silent overwrite"
cp "$E" "$T/before"
expect 1 "second write without --force" -- "$SOMID" -d "$E" write --product 2 --rev 1 --ram 64 --serial MA264800017C
cmp -s "$E" "$T/before" && ok "  file unchanged" || fail "  file changed by a refused write"
expect 0 "write --force without --mac1" -- "$SOMID" -d "$E" write --force --product 0x0001 --rev 1 --ram 64 \
	--serial MA264800017C --mac0 00:11:22:33:44:55
expect 0 "show" -- "$SOMID" -d "$E" show
check_line "mac1=none"

echo "== damaged records"
record "$E" flip=0x1C nocrc=1
expect 0 "show, one byte flipped" -- "$SOMID" -d "$E" show
check_line "status=badcrc"
[ "$(echo "$OUT" | wc -l)" -eq 1 ] && ok "  only the status line" || fail "  more than the status line for badcrc"
record "$E" magic=XMID
expect 0 "show, wrong magic" -- "$SOMID" -d "$E" show
check_line "status=badmagic"
record "$E" version=0x20
expect 0 "show, unknown major" -- "$SOMID" -d "$E" show
check_line "status=badversion"
check_line "product=0x0001"
expect 1 "verify, unknown major" -- "$SOMID" -d "$E" verify

echo "== invalid fields with a good CRC"
record "$E" rev=0
expect 1 "verify, rev 0" -- "$SOMID" -d "$E" verify
check_line "invalid=rev"
record "$E" mac0=020000000001
expect 1 "verify, local MAC" -- "$SOMID" -d "$E" verify
check_line "invalid=mac0"
expect 0 "verify --allow-local, local MAC" -- "$SOMID" -d "$E" verify --allow-local
record "$E" product=0 ram=0 serial=MA264800017D
expect 1 "verify, several invalid fields" -- "$SOMID" -d "$E" verify
check_line "invalid=product,ram_mib,serial"

echo "== rejected arguments"
blank "$E"; cp "$E" "$T/before"
base=(--product 1 --rev 1 --ram 64 --serial MA264800017C)
reject() {
	local what=$1; shift
	expect 2 "rejected: $what" -- "$SOMID" -d "$E" write "$@"
	cmp -s "$E" "$T/before" || fail "  file changed by a rejected write ($what)"
}
reject "serial with a wrong check character" --product 1 --rev 1 --ram 64 --serial MA264800017D
reject "lower-case serial"         --product 1 --rev 1 --ram 64 --serial ma264800017c
reject "multicast MAC"             "${base[@]}" --mac0 01:00:5e:00:00:01
reject "short MAC"                 "${base[@]}" --mac0 00:11:22:33:44
reject "MAC with dashes"           "${base[@]}" --mac0 00-11-22-33-44-55
reject "MAC with non-hex digits"   "${base[@]}" --mac1 zz:11:22:33:44:55
reject "local MAC without --allow-local" "${base[@]}" --mac0 02:00:00:00:00:01
reject "product 0"                 --product 0 --rev 1 --ram 64 --serial MA264800017C
reject "product 0xFFFF"            --product 0xFFFF --rev 1 --ram 64 --serial MA264800017C
reject "rev 300"                   --product 1 --rev 300 --ram 64 --serial MA264800017C
reject "missing --ram"             --product 1 --rev 1 --serial MA264800017C
reject "product with trailing junk" --product 1x --rev 1 --ram 64 --serial MA264800017C
expect 0 "local MAC with --allow-local" -- "$SOMID" -d "$E" write "${base[@]}" --mac0 02:00:00:00:00:01 --allow-local
expect 0 "upper-case hex MAC accepted" -- "$SOMID" -d "$E" write --force "${base[@]}" --mac0 00:11:22:33:44:AA
expect 0 "show" -- "$SOMID" -d "$E" show
check_line "mac0=00:11:22:33:44:aa"

echo "== numbers: decimal or 0x hexadecimal, never octal"
blank "$E"; cp "$E" "$T/before"
reject "rev with a leading space"  --product 1 --rev " 5" --ram 64 --serial MA264800017C
reject "rev with a plus sign"      --product 1 --rev +5 --ram 64 --serial MA264800017C
reject "rev 0x with no digits"     --product 1 --rev 0x --ram 64 --serial MA264800017C
expect 0 "zero-padded numbers are decimal" -- "$SOMID" -d "$E" write --product 0x0001 --rev 010 --ram 064 \
	--serial MA264800017C
expect 0 "show" -- "$SOMID" -d "$E" show
check_line "rev=10"
check_line "ram_mib=64"

echo "== serial"
expect 0 "serial MA264800017" -- "$SOMID" serial MA264800017
check_line "MA264800017C"
expect 2 "serial too short" -- "$SOMID" serial MA2648

echo "== missing or short EEPROM"
expect 2 "show, missing file" -- "$SOMID" -d "$T/missing" show
check_line "status=absent"
expect 2 "verify, missing file" -- "$SOMID" -d "$T/missing" verify
expect 2 "write, missing file" -- "$SOMID" -d "$T/missing" write "${base[@]}"
head -c 10 /dev/zero > "$T/short"
expect 2 "show, 10-byte file" -- "$SOMID" -d "$T/short" show
check_line "status=absent"

echo "== write rejected by the device"
if [ "$(id -u)" = 0 ]; then
	echo "skip  running as root: a read-only file does not simulate WP"
else
	blank "$E"; chmod 444 "$E"
	expect 1 "write to a read-only EEPROM" -- "$SOMID" -d "$E" write "${base[@]}"
	if printf '%s\n' "$ERR" | grep -q WP; then ok "  message points at the WP pin"
	else fail "  message does not mention WP: $ERR"; fi
	chmod 644 "$E"
fi
# at24 reports a NACK (ST parts with WP high) as a failed write(2): /dev/full
# fails every write. Other 24Cxx parts ACK and drop the data, so only the
# read-back shows it: /dev/zero accepts writes and reads back zeros.
expect 1 "write that the device fails (/dev/full)" -- "$SOMID" -d /dev/full write --force "${base[@]}"
if printf '%s\n' "$ERR" | grep -q WP; then ok "  message points at the WP pin"
else fail "  message does not mention WP: $ERR"; fi
expect 1 "write that the device drops (/dev/zero)" -- "$SOMID" -d /dev/zero write --force "${base[@]}"
if printf '%s\n' "$ERR" | grep -q 'read-back differs' && printf '%s\n' "$ERR" | grep -q WP; then
	ok "  read-back mismatch reported, with the WP hint"
else fail "  read-back message without WP hint: $ERR"; fi

echo
if [ "$failures" -ne 0 ]; then
	echo "test-cli: $failures failure(s)"
	exit 1
fi
echo "test-cli: all ok"
