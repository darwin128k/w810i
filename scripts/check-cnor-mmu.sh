#!/usr/bin/env bash
# Firmware-free checks of the explicit native-MMU model boundary.
# Requires a patched QEMU, GNU arm-none-eabi tools and Linux/WSL.
set -euo pipefail

qemu=${1:?Usage: bash scripts/check-cnor-mmu.sh /absolute/path/to/qemu-cnor}
prefix=${ARM_TOOLCHAIN_PREFIX:-arm-none-eabi-}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

make_probe() {
    local root=$1 name=$2
    cat > "$tmp/$name.S" <<ASM
.syntax unified
.arm
.global _start
_start:
    ldr r0, =$root
    mcr p15, 0, r0, c2, c0, 0
    mrc p15, 0, r0, c1, c0, 0
    orr r0, r0, #1
    mcr p15, 0, r0, c1, c0, 0
1:  b 1b
.ltorg
ASM
    "${prefix}gcc" -mcpu=arm926ej-s -marm -c "$tmp/$name.S" -o "$tmp/$name.o"
    "${prefix}objcopy" -O binary "$tmp/$name.o" "$tmp/$name.bin"
}

state() {
    local name=$1 image=$2 extra=$3
    cat > "$tmp/$name.json" <<JSON
{
 "format_version": 1,
 "entry": 1275068416,
 "cpsr": 211,
 "sctlr": 589944,
 "research_guards": false,
 "timebase": {"profile": "qemu-virtual-v1", "icount_shift": 3},
 "regions": [{"name": "external_ram", "address": 1275068416, "size": 16777216,
              "seeds": [{"address": 1275068416, "file": "$tmp/$image.bin"}],
              "assumed_fill": 0}],
 "executable_ranges": [{"start": 1275068416, "end": 1291845632}]
 $extra
}
JSON
}

# Query the actual stopped model via QMP; do not infer a stop from a timeout.
check_stop() (
    local name=$1 expected=$2 result line reader writer pid
    coproc VM { timeout 15 "$qemu" -machine "db2010,state=$tmp/$name.json,research-guards=off" \
        -display none -serial none -monitor none -net none -icount shift=3,align=off,sleep=off \
        -S -qmp stdio 2>"$tmp/$name.err"; }
    pid=$VM_PID
    exec {reader}<&"${VM[0]}"
    exec {writer}>&"${VM[1]}"
    trap 'kill "$pid" 2>/dev/null || true' EXIT
    read -r -t 5 -u "$reader" line
    [[ "$line" == *'"QMP"'* ]]
    qmp() {
        printf '%s\n' "$1" >&"$writer"
        while read -r -t 5 -u "$reader" line; do
            if [[ "$line" == *'"error"'* ]]; then
                printf '%s\n' "$line" >&2
                return 1
            fi
            if [[ "$line" == *'"return"'* ]]; then
                printf '%s\n' "$line"
                return 0
            fi
        done
        return 1
    }
    qmp '{"execute":"qmp_capabilities"}' >/dev/null
    qmp '{"execute":"cont"}' >/dev/null
    for _ in {1..100}; do
        result=$(qmp '{"execute":"query-status"}')
        if [[ "$result" == *'"debug"'* ]]; then
            result=$(qmp '{"execute":"qom-get","arguments":{"path":"/machine","property":"summary"}}')
            [[ "$result" == *"$expected"* ]] || { echo "$result" >&2; exit 1; }
            qmp '{"execute":"quit"}' >/dev/null
            wait "$pid"
            printf '%s: %s\n' "$name" "$expected"
            exit 0
        fi
        sleep 0.05
    done
    echo "$name: expected explicit model stop, not $result" >&2
    exit 1
)

check_invalid() {
    local name=$1 expected=$2 guards=${3:-off}
    if timeout 10 "$qemu" -machine "db2010,state=$tmp/$name.json,research-guards=$guards" \
        -display none -serial none -monitor none -net none -icount shift=3,align=off,sleep=off \
        >"$tmp/$name.out" 2>&1; then
        echo "$name: invalid profile accepted" >&2
        exit 1
    fi
    grep -F "$expected" "$tmp/$name.out"
}

make_probe 0x4c004000 in_ram
make_probe 0x50000000 outside_ram
state firmware in_ram ''
state invalid_root outside_ram ', "mmu_profile": "native-arm926"'
state invalid_profile in_ram ', "mmu_profile": "unknown"'
state incompatible in_ram ', "mmu_profile": "native-arm926", "section_table": {}'
state invalid_ram in_ram ', "mmu_profile": "native-arm926"'
sed -i 's/"size": 16777216/"size": 33554432/' "$tmp/invalid_ram.json"
state guarded in_ram ', "mmu_profile": "native-arm926"'
sed -i 's/"research_guards": false/"research_guards": true/' "$tmp/guarded.json"

state pio_legacy in_ram ', "pdi": {"profile": "w810-r61500-native-pio"}'
state pio_dma in_ram ', "mmu_profile": "native-arm926", "pdi": {"profile": "w810-r61500-native-pio"}, "pl080_dma": {}'
check_stop firmware region_translation_table_unmodeled
check_stop invalid_root native_mmu_root_outside_ram
check_invalid invalid_profile 'unsupported MMU profile'
check_invalid incompatible 'native MMU is incompatible with section_table'
check_invalid invalid_ram 'native MMU requires only writable W810 external RAM'
check_invalid guarded 'native MMU requires research-guards=off' on
check_invalid pio_legacy 'native W810 PIO panel requires native MMU without DMA'
check_invalid pio_dma 'native W810 PIO panel requires native MMU without DMA'
echo 'DB2010 native-MMU and panel profile boundary checks passed'
