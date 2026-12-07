#!/usr/bin/env bash
set -u

BIN_ASAN="./build-linux/asciizer"
BIN_VG="./build-valgrind/asciizer"
BIN_WIN="./build-win/asciizer.exe"

WORKDIR="tests/tmp_suite"
BADDIR="${WORKDIR}/malformed"
OUTDIR="${WORKDIR}/out"

rm -rf "${WORKDIR}"
mkdir -p "${BADDIR}" "${OUTDIR}"

PASS=0
FAIL=0

pass(){
    echo "  [PASS] $1"
    PASS=$((PASS + 1))
}

fail(){
    echo "  [FAIL] $1"
    FAIL=$((FAIL + 1))
}

expect_exit(){
    local desc="$1"
    local expected="$2"
    shift 2
    local out
    local rc=0
    out=$("$@" 2>&1) || rc=$?
    if [ "$rc" -eq "$expected" ]; then
        pass "${desc} (exit=${rc})"
    else
        fail "${desc} (expected exit=${expected}, got=${rc}) :: ${out}"
    fi
}

expect_nonzero(){
    local desc="$1"
    shift 1
    local out
    local rc=0
    out=$("$@" 2>&1) || rc=$?
    if [ "$rc" -ne 0 ] && [ "$rc" -lt 128 ]; then
        pass "${desc} (clean error exit=${rc})"
    else
        fail "${desc} (expected clean non-zero <128, got=${rc}) :: ${out}"
    fi
}

expect_vg_clean(){
    local desc="$1"
    local expected="$2"
    shift 2
    local out
    local rc=0
    out=$(valgrind --quiet --error-exitcode=99 \
        --leak-check=full --show-leak-kinds=definite,indirect,possible \
        --track-origins=yes \
        "${BIN_VG}" "$@" 2>&1) || rc=$?
    if [ "$rc" -eq "$expected" ]; then
        pass "VALGRIND: ${desc} (exit=${rc}, 0 leaks/errors)"
    elif [ "$rc" -eq 99 ]; then
        fail "VALGRIND MEMORY ERROR/LEAK on '${desc}':\n${out}"
    else
        fail "VALGRIND: ${desc} (expected exit=${expected}, got=${rc}) :: ${out}"
    fi
}

echo "=== 0. Generating Valid & Malformed Test Fixtures ==="
ffmpeg -v error -y -f lavfi -i testsrc2=s=160x120:d=1 -frames:v 1 "${WORKDIR}/valid.jpg"
ffmpeg -v error -y -f lavfi -i testsrc2=s=160x120:d=1 -frames:v 1 "${WORKDIR}/valid.png"
ffmpeg -v error -y -f lavfi -i color=c=red:s=2x2:d=1 -vf "format=rgb24,scale=1:1" -frames:v 1 "${WORKDIR}/one_by_one.png"
ffmpeg -v error -y -f lavfi -i testsrc2=s=1000x2:d=1 -frames:v 1 "${WORKDIR}/extreme_aspect.png"
ffmpeg -v error -y -f lavfi -i "color=c=blue@0.5:s=64x64:d=1,format=rgba" -frames:v 1 "${WORKDIR}/alpha.png"
ffmpeg -v error -y -f lavfi -i testsrc2=s=128x96:d=1:r=10 "${WORKDIR}/anim.gif"
ffmpeg -v error -y -f lavfi -i testsrc2=s=320x180:d=2:r=20 -c:v libx264 -pix_fmt yuv420p "${WORKDIR}/my clip (1).mp4"

# Valid MP3 & audio-only MP4 (no video stream)
ffmpeg -v error -y -f lavfi -i sine=frequency=440:duration=1 -c:a libmp3lame "${BADDIR}/audio.mp3" 2>/dev/null \
  || printf 'ID3\x03\x00\x00\x00\x00\x00\x00\xff\xfb\x90\x00%s' "$(head -c 256 /dev/zero | tr '\0' 'A')" > "${BADDIR}/audio.mp3"
ffmpeg -v error -y -f lavfi -i sine=frequency=440:duration=1 -c:a aac "${BADDIR}/audio_only.mp4"

# Generate valid reference .asca files for mutating
"${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${WORKDIR}/ref_static.asca" -w 40 -b 24
"${BIN_ASAN}" -i "${WORKDIR}/my clip (1).mp4" -o "${WORKDIR}/ref_anim.asca" -w 40 -r 10 -b 8

# Craft malformed JPG, PNG, GIF, MP3-disguised, and ASCA binaries
python3 - "${WORKDIR}" "${BADDIR}" << 'PYEOF'
import os, struct, sys

wdir, bdir = sys.argv[1], sys.argv[2]

def write_file(name, data):
    with open(os.path.join(bdir, name), "wb") as f:
        f.write(data)

# 1. Malformed JPGs
write_file("empty.jpg", b"")
write_file("text_as.jpg", b"not a jpeg at all just plain ascii text")
write_file("trunc_header.jpg", b"\xFF\xD8\xFF\xE0\x00\x10JFIF")
with open(os.path.join(wdir, "valid.jpg"), "rb") as f:
    vjpg = bytearray(f.read())
write_file("trunc_body.jpg", bytes(vjpg[:max(32, len(vjpg)//4)]))
corrupt_jpg = bytearray(vjpg)
for i in range(len(corrupt_jpg)//2, len(corrupt_jpg)):
    corrupt_jpg[i] = 0xFF
write_file("corrupt_scan.jpg", bytes(corrupt_jpg))

# 2. Malformed PNGs
write_file("empty.png", b"")
write_file("trunc_sig.png", b"\x89PNG\r\n\x1a\n\x00\x00\x00\x0DIHDR")
with open(os.path.join(wdir, "valid.png"), "rb") as f:
    vpng = f.read()
write_file("trunc_idat.png", vpng[:len(vpng)//2])

# 3. Malformed GIFs
write_file("empty.gif", b"")
write_file("bad_header.gif", b"GIF89a\x10\x00")
write_file("garbage_payload.gif", b"GIF89a\x04\x00\x04\x00\x80\x00\x00\x00\x00\x00\xFF\xFF\xFF\x2C\x00\x00\x00\x00\x04\x00\x04\x00\x00\x08\x05\xFF\xFF\xFF\xFF\xFF\x00\x3B")
with open(os.path.join(wdir, "anim.gif"), "rb") as f:
    vgif = f.read()
write_file("trunc_anim.gif", vgif[:max(40, len(vgif)//3)])

# 4. Disguised MP3s
with open(os.path.join(bdir, "audio.mp3"), "rb") as f:
    mp3 = f.read()
write_file("mp3_as.jpg", mp3)
write_file("mp3_as.gif", mp3)
write_file("mp3_as.mp4", mp3)
write_file("mp3_as.asca", mp3)

# 5. Malformed .asca variants
def make_asca_hdr(magic=b"ASCA", ver=1, flags=0x02, w=4, h=4, frames=1, fps=0, bg=(0,0,0), font=0):
    return struct.pack("<4sBBHHIH3BB4s", magic, ver, flags, w, h, frames, fps, bg[0], bg[1], bg[2], font, b"\x00\x00\x00\x00")

valid_frame24 = struct.pack("<HH", 0, 0) + (b"A\xFF\x00\x00" * 16)

write_file("empty.asca", b"")
write_file("tiny.asca", b"ASCA\x01\x00")
write_file("bad_magic.asca", make_asca_hdr(magic=b"NOPE") + valid_frame24)
write_file("bad_version.asca", make_asca_hdr(ver=99) + valid_frame24)
write_file("unknown_flags.asca", make_asca_hdr(flags=0x80) + valid_frame24)
write_file("palette_truecolor_conflict.asca", make_asca_hdr(flags=0x06) + valid_frame24)
write_file("zero_dims.asca", make_asca_hdr(w=0, h=4) + valid_frame24)
write_file("oversized_dims.asca", make_asca_hdr(w=5000, h=5000) + valid_frame24)
write_file("zero_frames.asca", make_asca_hdr(frames=0))
write_file("static_multi_frame.asca", make_asca_hdr(flags=0x02, frames=2) + valid_frame24 * 2)
write_file("bad_font_hint.asca", make_asca_hdr(font=5) + valid_frame24)
write_file("truncated_payload.asca", make_asca_hdr() + valid_frame24[:-5])
write_file("extra_trailing_bytes.asca", make_asca_hdr() + valid_frame24 + b"\x00\x00")
bad_fflags_frame = struct.pack("<HH", 0, 0x00FF) + (b"A\xFF\x00\x00" * 16)
write_file("bad_frame_flags.asca", make_asca_hdr() + bad_fflags_frame)
PYEOF

echo ""
echo "=== 1. Valid Pipelines & Edge Cases (ASan/UBSan + Windows .exe) ==="
expect_exit "Help (--help)" 0 "${BIN_ASAN}" --help
expect_exit "Help (-?)" 0 "${BIN_ASAN}" -?
expect_exit "1x1 PNG -> .asca" 0 "${BIN_ASAN}" -i "${WORKDIR}/one_by_one.png" -o "${OUTDIR}/one.asca" -w 10 -e 1.5
expect_exit "Extreme aspect 1000x2 PNG -> .bmp" 0 "${BIN_ASAN}" -i "${WORKDIR}/extreme_aspect.png" -o "${OUTDIR}/extreme.bmp" -w 80
expect_exit "Transparent RGBA PNG + custom --bg -> .bmp" 0 "${BIN_ASAN}" -i "${WORKDIR}/alpha.png" -o "${OUTDIR}/alpha.bmp" -w 40 --bg 1A2B3C
expect_exit "Valid JPG -> 8-bit .asca" 0 "${BIN_ASAN}" -i "${WORKDIR}/valid.jpg" -o "${OUTDIR}/jpg8.asca" -w 60 -b 8 -e 1.2
expect_exit "Inspect 8-bit .asca" 0 "${BIN_ASAN}" --inspect "${OUTDIR}/jpg8.asca"
expect_exit "Animated GIF -> .asca (resampled -r 12)" 0 "${BIN_ASAN}" -i "${WORKDIR}/anim.gif" -o "${OUTDIR}/gif12.asca" -w 40 -r 12
expect_exit "MP4 with spaces -> animated .asca" 0 "${BIN_ASAN}" -i "${WORKDIR}/my clip (1).mp4" -o "${OUTDIR}/mp4.asca" -w 50 -r 10 -e 1.5
expect_exit "Animated .asca -> GIF89a" 0 "${BIN_ASAN}" -i "${OUTDIR}/mp4.asca" -o "${OUTDIR}/mp4.gif"
expect_exit "Animated .mp4 --frame 5 -> .bmp" 0 "${BIN_ASAN}" -i "${WORKDIR}/my clip (1).mp4" -o "${OUTDIR}/f5.bmp" -w 50 --frame 5
expect_exit "Animated .asca --frame 3 -> .bmp" 0 "${BIN_ASAN}" -i "${OUTDIR}/mp4.asca" -o "${OUTDIR}/af3.bmp" --frame 3
expect_exit "Static -d display (piped)" 0 bash -c "ASCIIZER_INLINE=1 '${BIN_ASAN}' -d '${WORKDIR}/ref_static.asca' > /dev/null"
expect_exit "Windows .exe --inspect Linux .asca" 0 "${BIN_WIN}" --inspect "${OUTDIR}/mp4.asca"
expect_exit "Windows .exe .asca -> .bmp" 0 "${BIN_WIN}" -i "${OUTDIR}/mp4.asca" -o "${OUTDIR}/win_f2.bmp" --frame 2
expect_exit "Windows .exe .asca -> .gif" 0 "${BIN_WIN}" -i "${OUTDIR}/mp4.asca" -o "${OUTDIR}/win_out.gif"

echo ""
echo "=== 2. Exit Code 1 (CLI Validation Errors) ==="
expect_exit "No arguments" 1 "${BIN_ASAN}"
expect_exit "Unknown flag" 1 "${BIN_ASAN}" --does-not-exist
expect_exit "Missing -o in convert mode" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png"
expect_exit "Conflicting -w and -s" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.asca" -w 80 -s 0.5
expect_exit "Invalid width 0" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.asca" -w 0
expect_exit "Invalid width >4096" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.asca" -w 9999
expect_exit "Invalid bpp 16" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.asca" -b 16
expect_exit "Invalid edge -1.0" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.asca" -e -1.0
expect_exit "Invalid edge 9.0" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.asca" -e 9.0
expect_exit "Invalid fps 0" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.asca" -r 0
expect_exit "Invalid --bg hex" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.asca" --bg ZZZZZZ
expect_exit "1-char --charset" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.asca" --charset "#"
expect_exit "Unknown -f format" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/x.bin" -f webp
expect_exit ".asca -> .asca rejected" 1 "${BIN_ASAN}" -i "${WORKDIR}/ref_static.asca" -o "${OUTDIR}/copy.asca"
expect_exit "Animated .mp4 -> .bmp without --frame" 1 "${BIN_ASAN}" -i "${WORKDIR}/my clip (1).mp4" -o "${OUTDIR}/no_f.bmp"
expect_exit "Animated .asca -> .bmp without --frame" 1 "${BIN_ASAN}" -i "${WORKDIR}/ref_anim.asca" -o "${OUTDIR}/no_f2.bmp"
expect_exit "Out-of-range --frame 999 on .asca" 1 "${BIN_ASAN}" -i "${WORKDIR}/ref_anim.asca" -o "${OUTDIR}/oob.bmp" --frame 999
expect_exit "Out-of-range --frame 5 on static image" 1 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/oob2.bmp" --frame 5

echo ""
echo "=== 3. Exit Code 2 (File I/O & Malformed JPG/PNG/GIF/MP3/ASCA) ==="
expect_exit "Nonexistent input" 2 "${BIN_ASAN}" -i "${BADDIR}/nope.png" -o "${OUTDIR}/x.asca"
expect_exit "Unwritable output dir" 2 "${BIN_ASAN}" -i "${WORKDIR}/valid.png" -o "/nonexistent_dir_xyz/out.asca"

for f in empty.jpg text_as.jpg trunc_header.jpg trunc_body.jpg corrupt_scan.jpg \
         empty.png trunc_sig.png trunc_idat.png \
         empty.gif bad_header.gif garbage_payload.gif trunc_anim.gif \
         audio.mp3 mp3_as.jpg mp3_as.gif; do
    expect_nonzero "Malformed input: ${f}" "${BIN_ASAN}" -i "${BADDIR}/${f}" -o "${OUTDIR}/bad_${f}.asca"
done

for f in empty.asca tiny.asca bad_magic.asca bad_version.asca unknown_flags.asca \
         palette_truecolor_conflict.asca zero_dims.asca oversized_dims.asca \
         zero_frames.asca static_multi_frame.asca bad_font_hint.asca \
         truncated_payload.asca extra_trailing_bytes.asca mp3_as.asca; do
    expect_exit "Malformed .asca (--inspect): ${f}" 2 "${BIN_ASAN}" --inspect "${BADDIR}/${f}"
    expect_exit "Malformed .asca (-d): ${f}" 2 bash -c "ASCIIZER_INLINE=1 '${BIN_ASAN}' -d '${BADDIR}/${f}' > /dev/null"
done

# bad_frame_flags.asca passes header inspection, then must fail on frame read (-d / .bmp export)
expect_exit "Malformed frame_flags (.asca -> .bmp)" 2 "${BIN_ASAN}" -i "${BADDIR}/bad_frame_flags.asca" -o "${OUTDIR}/bad_ff.bmp"
expect_exit "Malformed frame_flags (-d)" 2 bash -c "ASCIIZER_INLINE=1 '${BIN_ASAN}' -d '${BADDIR}/bad_frame_flags.asca' > /dev/null"

echo ""
echo "=== 4. Exit Code 4 (FFmpeg Missing / Unusable Video Stream) ==="
expect_exit "Missing ffmpeg on .mp4 (empty PATH)" 4 env PATH="" "${BIN_ASAN}" -i "${WORKDIR}/my clip (1).mp4" -o "${OUTDIR}/no_ff.asca"
expect_exit "Audio-only .mp4 (no video stream)" 4 "${BIN_ASAN}" -i "${BADDIR}/audio_only.mp4" -o "${OUTDIR}/aonly.asca"
expect_nonzero "MP3 renamed to .mp4" "${BIN_ASAN}" -i "${BADDIR}/mp3_as.mp4" -o "${OUTDIR}/mp3mp4.asca"

echo ""
echo "=== 5. Exit Code 5 (SIGINT Interrupt During Infinite Animated -d) ==="
ASCIIZER_INLINE=1 "${BIN_ASAN}" -d "${WORKDIR}/ref_anim.asca" > /dev/null 2>&1 &
PID=$!
sleep 0.3
kill -INT "$PID" 2>/dev/null || true
RC_INT=0
wait "$PID" || RC_INT=$?
if [ "$RC_INT" -eq 5 ]; then
    pass "SIGINT during animated -d (exit=5)"
else
    fail "SIGINT during animated -d (expected exit=5, got=${RC_INT})"
fi

echo ""
echo "=== 6. Exit Code 3 (OOM Memory Limit Check on Valgrind Build) ==="
# Cap virtual memory to 40 MB and request a 2000x2000 BMP rasterization (~1.5 GB canvas)
RC_OOM=0
( ulimit -v 40960; "${BIN_VG}" -i "${WORKDIR}/valid.png" -o "${OUTDIR}/oom.bmp" -w 2000 -h 2000 >/dev/null 2>&1 ) || RC_OOM=$?
if [ "$RC_OOM" -eq 3 ]; then
    pass "OOM allocation failure handled cleanly (exit=3)"
else
    fail "OOM check (expected exit=3, got=${RC_OOM})"
fi

echo ""
echo "=== 7. Valgrind Memcheck Sweep (Success Paths + Error/Cleanup Paths) ==="
expect_vg_clean "PNG -> 24-bit .asca (with Sobel)" 0 -i "${WORKDIR}/valid.png" -o "${OUTDIR}/vg1.asca" -w 60 -e 1.5 -b 24
expect_vg_clean "PNG -> 8-bit .bmp" 0 -i "${WORKDIR}/alpha.png" -o "${OUTDIR}/vg2.bmp" -w 40 -b 8 --bg 223344
expect_vg_clean "Animated GIF -> .asca" 0 -i "${WORKDIR}/anim.gif" -o "${OUTDIR}/vg_anim.asca" -w 40 -r 10
expect_vg_clean "Animated .asca -> GIF89a" 0 -i "${OUTDIR}/vg_anim.asca" -o "${OUTDIR}/vg_anim.gif"
expect_vg_clean "MP4 -> .asca" 0 -i "${WORKDIR}/my clip (1).mp4" -o "${OUTDIR}/vg_mp4.asca" -w 40 -r 8
expect_vg_clean "--inspect valid .asca" 0 --inspect "${OUTDIR}/vg_mp4.asca"
expect_vg_clean "Static -d playback" 0 -d "${OUTDIR}/vg1.asca"
expect_vg_clean "Error path: truncated JPG cleanup" 2 -i "${BADDIR}/trunc_body.jpg" -o "${OUTDIR}/vg_err1.asca"
expect_vg_clean "Error path: malformed GIF cleanup" 2 -i "${BADDIR}/garbage_payload.gif" -o "${OUTDIR}/vg_err2.asca"
expect_vg_clean "Error path: bad frame flags .asca cleanup" 2 -i "${BADDIR}/bad_frame_flags.asca" -o "${OUTDIR}/vg_err3.bmp"
expect_vg_clean "Error path: audio-only MP4 cleanup" 4 -i "${BADDIR}/audio_only.mp4" -o "${OUTDIR}/vg_err4.asca"

echo ""
echo "========================================"
echo "SUMMARY: ${PASS} passed, ${FAIL} failed"
echo "========================================"
[ "$FAIL" -eq 0 ]