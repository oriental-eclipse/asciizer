#!/usr/bin/env bash
set -euo pipefail

BIN_REL="./build-release/asciizer"
BIN_VG="./build-valgrind/asciizer"
SDIR="tests/tmp_stress"

rm -rf "${SDIR}"
mkdir -p "${SDIR}"

echo "=== Generating Stress Media (4K PNG + 10s 1080p MP4) ==="
ffmpeg -v error -y -f lavfi -i testsrc2=s=3840x2160:d=1 -frames:v 1 "${SDIR}/4k.png"
ffmpeg -v error -y -f lavfi -i testsrc2=s=1920x1080:d=10:r=30 -c:v libx264 -preset ultrafast -pix_fmt yuv420p "${SDIR}/1080p_10s.mp4"

echo ""
echo "=== 1. Stress Benchmark: 4K PNG -> 240-col .bmp (Sobel ON, Release -O3) ==="
/usr/bin/time -f "  Elapsed: %es | CPU: %P | Peak RSS: %M KB" \
    "${BIN_REL}" -i "${SDIR}/4k.png" -o "${SDIR}/4k_out.bmp" -w 240 -e 1.5 -b 24

echo ""
echo "=== 2. Stress Benchmark: 10s 1080p MP4 -> 120-col 15fps .asca (150 frames, Release -O3) ==="
/usr/bin/time -f "  Elapsed: %es | CPU: %P | Peak RSS: %M KB" \
    "${BIN_REL}" -i "${SDIR}/1080p_10s.mp4" -o "${SDIR}/1080p.asca" -w 120 -r 15 -e 1.5 -b 24
"${BIN_REL}" --inspect "${SDIR}/1080p.asca"

echo ""
echo "=== 3. Stress Benchmark: 150-Frame .asca -> GIF89a LZW Stress (Release -O3) ==="
/usr/bin/time -f "  Elapsed: %es | CPU: %P | Peak RSS: %M KB" \
    "${BIN_REL}" -i "${SDIR}/1080p.asca" -o "${SDIR}/1080p.gif"
ls -lh "${SDIR}/1080p.asca" "${SDIR}/1080p.gif"

echo ""
echo "=== 4. Massif Heap Profile: 1080p MP4 Streaming (Proves Constant RAM) ==="
ffmpeg -v error -y -f lavfi -i testsrc2=s=1920x1080:d=2:r=15 -c:v libx264 -preset ultrafast -pix_fmt yuv420p "${SDIR}/1080p_2s.mp4"
valgrind --quiet --tool=massif --massif-out-file="${SDIR}/massif.out" \
    "${BIN_VG}" -i "${SDIR}/1080p_2s.mp4" -o "${SDIR}/massif.asca" -w 100 -r 10 -e 1.5
ms_print "${SDIR}/massif.out" | head -n 45

echo ""
echo "=== 5. Callgrind CPU Profile: Where Time Goes (Top Functions) ==="
valgrind --quiet --tool=callgrind --callgrind-out-file="${SDIR}/callgrind.out" \
    "${BIN_VG}" -i "${SDIR}/1080p_2s.mp4" -o "${SDIR}/cg.gif" -w 80 -r 5 -e 1.5
callgrind_annotate --threshold=1 "${SDIR}/callgrind.out" | grep -A 35 "PROGRAM TOTALS" || true