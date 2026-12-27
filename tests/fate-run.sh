#!/bin/sh

export LC_ALL=C

base=$(dirname $0)
. "${base}/md5.sh"

base64=tests/base64${HOSTEXECSUF}

test="${1#fate-}"
target_samples=$2
target_exec=$3
target_path=$4
command=$5
cmp=${6:-diff}
ref=${7:-"${base}/ref/fate/${test}"}
fuzz=${8:-1}
threads=${9:-1}
thread_type=${10:-frame+slice}
cpuflags=${11:-all}
cmp_shift=${12:-0}
cmp_target=${13:-0}
size_tolerance=${14:-0}
cmp_unit=${15:-2}
gen=${16:-no}
test "$cmp" != null || gen=no # A test without a reference file has nothing to generate
hwaccel=${17:-none}
report_type=${18:-standard}
keep=${19:-0}
test "$keep" -ge 1 || cleanfiles=${20}
cleandir=

outdir="tests/data/fate"
outfile="${outdir}/${test}"
errfile="${outdir}/${test}.err"
cmpfile="${outdir}/${test}.diff"
repfile="${outdir}/${test}.rep"

case $threads in
    random*)
        threads_max=${threads#random}
        [ -z "$threads_max" ] && threads_max=16
        threads=$(awk "BEGIN { srand(); print 1+int(rand() * $threads_max) }" < /dev/null)
        ;;
esac


target_path(){
    case $1 in
    [a-zA-Z]:/*|/*)
        printf '%s\n' "$1"
        ;;
    *)
        printf '%s\n' "$target_path/$1"
        ;;
    esac
}

# $1=value1, $2=value2, $3=threshold
# prints 0 if absolute difference between value1 and value2 is <= threshold
compare(){
    awk "BEGIN { v = $1 - $2; printf ((v < 0 ? -v : v) > $3) }"
}

do_tiny_psnr(){
    psnr=$(tests/tiny_psnr${HOSTEXECSUF} "$1" "$2" $cmp_unit $cmp_shift 0) || return 1
    val=$(expr "$psnr" : ".*$3: *\([0-9.]*\)")
    size1=$(expr "$psnr" : '.*bytes: *\([0-9]*\)')
    size2=$(expr "$psnr" : '.*bytes:[ 0-9]*/ *\([0-9]*\)')
    val_cmp=$(compare $val $cmp_target $fuzz)
    size_cmp=$(compare $size1 $size2 $size_tolerance)
    if [ "$val_cmp" != 0 ] || [ "$size_cmp" != 0 ]; then
        echo "$psnr"
        if [ "$val_cmp" != 0 ]; then
            echo "$3: |$val - $cmp_target| >= $fuzz"
        fi
        if [ "$size_cmp" != 0 ]; then
            echo "size: |$size1 - $size2| >= $size_tolerance"
        fi
        return 1
    fi
}

oneoff(){
    do_tiny_psnr "$1" "$2" MAXDIFF
}

stddev(){
    do_tiny_psnr "$1" "$2" stddev
}

oneline(){
    printf '%s\n' "$1" | diff -u -b - "$2"
}

run(){
    test "${V:-0}" -gt 0 && echo "$target_exec" $target_path/"$@" >&3
    $target_exec $target_path/"$@"
}

runecho(){
    test "${V:-0}" -gt 0 && echo "$target_exec" $target_path/"$@" >&3
    $target_exec $target_path/"$@" >&3
}

run_with_temp(){
    run_with_patched_temp "$1" "$2" "$3"
}

# Overwrite bytes at a specific offset in a binary file.
# Usage: patch_bytes file offset octal-byte-string
patch_bytes(){
    file=$1
    offset=$2
    bytes=$3
    printf "%b" "$bytes" |
        dd of="$file" bs=1 seek="$offset" conv=notrunc 2>/dev/null
}

# Like run_with_temp but applies byte patches between creation and processing,
# allowing on-the-fly generation of files with controlled header corruption.
# Patches are trailing offset/bytes pairs; multiple pairs may be specified.
# Usage: run_with_patched_temp create_cmd process_cmd ext [offset bytes ...]
run_with_patched_temp(){
    create_tmp=$1
    process_tmp=$2
    filext=$3
    tmpfile=${outdir}/$test.$filext
    target_tmpfile=$(target_path "$tmpfile")
    cleanfiles="$cleanfiles $tmpfile"
    shift 3
    run $create_tmp "$target_tmpfile" || return 1
    while [ $# -ge 2 ]; do
        patch_bytes "$tmpfile" "$1" "$2" || {
            echo "Failed to patch $tmpfile at offset $1" >&2
            return 1
        }
        shift 2
    done
    run $process_tmp "$target_tmpfile"
}

probefmt(){
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -show_entries format=format_name -print_format default=nw=1:nk=1 "$@"
}

probecodec(){
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -show_entries stream=codec_name -print_format default=nw=1:nk=1 "$@"
}

probeaudiostream(){
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -show_entries stream=codec_name,codec_time_base,sample_fmt,channels,channel_layout:side_data "$@"
}

probetags(){
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -show_entries format_tags "$@"
}

runlocal(){
    test "${V:-0}" -gt 0 && echo ${base}/"$@" ${base} >&3
    ${base}/"$@" ${base}
}

probeframes(){
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -show_frames "$@"
}

probechapters(){
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -show_chapters "$@"
}

probe(){
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads "$@"
}

probegaplessinfo(){
    filename="$1"
    shift
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -select_streams a -show_entries format=start_time,duration:stream=index,start_pts,duration_ts "$filename" "$@"
    pktfile1="${outdir}/${test}.pkts"
    framefile1="${outdir}/${test}.frames"
    cleanfiles="$cleanfiles $pktfile1 $framefile1"
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -select_streams a -of compact -count_packets -show_entries packet=pts,dts,duration,flags:packet_side_data:stream=nb_read_packets "$filename" "$@" > "$pktfile1"
    head -n 8 "$pktfile1"
    tail -n 9 "$pktfile1"
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -select_streams a -of compact -count_frames -show_entries frame=pts,pkt_dts,best_effort_timestamp,pkt_duration,nb_samples:stream=nb_read_frames "$filename" "$@" > "$framefile1"
    head -n 8 "$framefile1"
    tail -n 9 "$framefile1"
}

ffmpeg(){
    dec_opts="-hwaccel $hwaccel -threads $threads -thread_type $thread_type"
    ffmpeg_args="-nostdin -nostats -noauto_conversion_filters -cpuflags $cpuflags"
    for arg in $@; do
        [ x${arg} = x-i ] && ffmpeg_args="${ffmpeg_args} ${dec_opts}"
        ffmpeg_args="${ffmpeg_args} ${arg}"
    done
    run ffmpeg${PROGSUF}${EXECSUF} ${ffmpeg_args}
}

# Read the two UInt32 values after the generated header's 0x320D local tag
# and array header (16 bytes, two elements of four bytes each).
mxf_video_line_map(){
    od -An -v -tu1 -N 65536 "$1" | awk '
        BEGIN { header_size = split("50 13 0 16 0 0 0 2 0 0 0 4", header) }
        {
            for (i = 1; bytes < 8 && i <= NF; i++) {
                if (matched < header_size) {
                    matched = $i == header[matched + 1] ? matched + 1 : ($i == header[1])
                } else {
                    bytes++
                    field = int((bytes - 1) / 4)
                    line[field] = 256 * line[field] + $i
                }
            }
        }
        END {
            if (bytes != 8)
                exit 1
            printf "video_line_map: (%d, %d)\n", line[0], line[1]
        }
    '
}

mxf_field_order(){
    probe_entries=$1
    shift
    mxf_file="$outdir/$test.mxf"
    probe_file="$outdir/$test.probe"
    cleanfiles="$cleanfiles $mxf_file $probe_file"
    ffmpeg -v error -y "$@" -f mxf "$(target_path "$mxf_file")" || return 1
    mxf_video_line_map "$mxf_file" || return 1
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -v debug -show_entries "$probe_entries" \
        -print_format default=nw=1 "$(target_path "$mxf_file")" > "$probe_file" 2>&1 ||
        { cat "$probe_file" >&2; return 1; }
    if [ -n "${mxf_expected_layout-}" ]; then
        awk -v expected="$mxf_expected_layout" '
            /] FrameLayout:/ { actual = $NF; sub(/\r$/, "", actual) }
            END {
                if (actual == expected)
                    exit 0
                printf "Expected FrameLayout %s, got %s\n", expected, (actual == "" ? "missing" : actual)
                exit 1
            }
        ' "$probe_file" || return 1
    fi
    awk '/] FieldDominance:/ { sub(/^.*] /, ""); print; exit }' "$probe_file"
    sed -n -e '/^height=/p' -e '/^field_order=/p' -e '/^display_aspect_ratio=/p' \
        -e '/^interlaced_frame=/p' -e '/^top_field_first=/p' "$probe_file"
}

ffprobe_demux(){
    filename=$1
    shift
    print_filename=$(basename "$filename")
    run ffprobe${PROGSUF}${EXECSUF} -print_filename "${print_filename}" \
        -of compact -bitexact -threads $threads -show_format -show_streams -show_packets  \
        -show_data_hash CRC32 "$filename" "$@"
}

framecrc(){
    ffmpeg "$@" -bitexact -f framecrc -
}

ffmetadata(){
    ffmpeg "$@" -bitexact -f ffmetadata -
}

framemd5(){
    ffmpeg "$@" -bitexact -f framemd5 -
}

crc(){
    ffmpeg "$@" -f crc -
}

md5pipe(){
    ffmpeg "$@" md5:
}

md5(){
    encfile="${outdir}/${test}.out"
    cleanfiles="$cleanfiles $encfile"
    ffmpeg -y "$@" $(target_path $encfile) || return
    do_md5sum $encfile | awk '{print $1}'
}

pcm(){
    ffmpeg -auto_conversion_filters "$@" -vn -f s16le -
}

qdmc_flush(){
    clip="$outdir/$test.mov"
    fresh="$outdir/$test.pcm"
    expected="$outdir/$test-expected.pcm"
    looped="$outdir/$test-looped.pcm"
    test "$keep" -ge 1 || cleanfiles="$cleanfiles $clip $fresh $expected $looped"

    # Loop a four-packet excerpt to exercise two decoder flushes.
    ffmpeg -i "$1" -map 0:a:0 -c:a copy -frames:a 4 -movie_timescale 44100 \
        -y "$(target_path "$clip")" || return
    pcm -i "$(target_path "$clip")" > "$fresh" || return
    # Four packets of 8192 stereo S16 samples.
    test "$(wc -c < "$fresh")" -eq 131072 || return 1
    cat "$fresh" "$fresh" "$fresh" > "$expected" || return
    pcm -stream_loop 2 -i "$(target_path "$clip")" > "$looped" || return
    cmp "$expected" "$looped"
}

fmtstdout(){
    fmt=$1
    shift 1
    ffmpeg -bitexact "$@" -bitexact -f $fmt -
}

enc_dec_pcm(){
    out_fmt=$1
    dec_fmt=$2
    pcm_fmt=$3
    src_file=$(target_path $4)
    shift 4
    encfile="${outdir}/${test}.${out_fmt}"
    cleanfiles="$cleanfiles $encfile"
    encfile=$(target_path ${encfile})
    ffmpeg -auto_conversion_filters -i $src_file "$@" -f $out_fmt -y ${encfile} || return
    ffmpeg -auto_conversion_filters -bitexact -i ${encfile} -c:a pcm_${pcm_fmt} -fflags +bitexact -f ${dec_fmt} -
}

SCALE_FLAGS="+accurate_rnd+bitexact"
FLAGS="-flags +bitexact -sws_flags $SCALE_FLAGS -fflags +bitexact"
DEC_OPTS="-threads $threads -thread_type $thread_type -idct simple $FLAGS"
ENC_OPTS="-threads 1        -idct simple -dct fastint"

enc_dec(){
    enc_fmt_in=$1
    srcfile=$2
    enc_fmt_out=$3
    enc_opt_out=$4
    dec_fmt_out=$5
    dec_opt_out=$6
    dec_opt_in=$7
    ffprobe_opts=$8
    twopass=$9
    encfile="${outdir}/${test}.${enc_fmt_out}"
    decfile="${outdir}/${test}.out.${dec_fmt_out}"
    cleanfiles="$cleanfiles $decfile"
    test "$keep" -ge 1 || cleanfiles="$cleanfiles $encfile"
    tsrcfile=$(target_path $srcfile)
    tencfile=$(target_path $encfile)
    tdecfile=$(target_path $decfile)

    if [ -n "$twopass" ]; then
        logfile_prefix="${outdir}/${test}.pass1"
        cleanfiles="$cleanfiles ${logfile_prefix}-0.log"
        tlogfile_prefix=$(target_path $logfile_prefix)
        ffmpeg -auto_conversion_filters -f $enc_fmt_in $DEC_OPTS -i $tsrcfile  \
            $ENC_OPTS $enc_opt_out $FLAGS -pass 1 -passlogfile $tlogfile_prefix \
            -f $enc_fmt_out -y $tencfile || return
        enc_opt_out="$enc_opt_out -pass 2 -passlogfile $tlogfile_prefix"
    fi

    ffmpeg -auto_conversion_filters -f $enc_fmt_in $DEC_OPTS -i $tsrcfile $ENC_OPTS $enc_opt_out $FLAGS \
        -f $enc_fmt_out -y $tencfile || return
    do_md5sum $encfile
    echo $(wc -c $encfile)
    ffmpeg -auto_conversion_filters $dec_opt_in $DEC_OPTS -i $tencfile $ENC_OPTS $dec_opt_out $FLAGS \
        -f $dec_fmt_out -y $tdecfile || return
    do_md5sum $decfile
    tests/tiny_psnr${HOSTEXECSUF} $srcfile $decfile $cmp_unit $cmp_shift
    test -z "$ffprobe_opts" || \
        run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads $ffprobe_opts $tencfile || return
}

transcode(){
    src_fmt=$1
    srcfile=$2
    enc_fmt=$3
    enc_opt=$4
    final_encode=$5
    ffprobe_opts=$6
    additional_input=$7
    final_decode=$8
    enc_opt_in=$9
    final_encode_muxer="${10}"
    test -z "$additional_input" || additional_input="$DEC_OPTS $additional_input"
    test -z "$final_encode_muxer" && final_encode_muxer="framecrc"
    encfile="${outdir}/${test}.${enc_fmt}"
    test $keep -ge 1 || cleanfiles="$cleanfiles $encfile"
    # lavfi graphs are not file paths, so do not run them through target_path.
    if [ "$src_fmt" = "lavfi" ]; then
        tsrcfile="$srcfile"
    else
        tsrcfile=$(target_path $srcfile)
    fi
    tencfile=$(target_path $encfile)
    ffmpeg -f $src_fmt $DEC_OPTS $enc_opt_in -i $tsrcfile $additional_input \
           $ENC_OPTS $enc_opt $FLAGS -f $enc_fmt -y $tencfile || return
    do_md5sum $encfile
    echo $(wc -c $encfile)
    ffmpeg $DEC_OPTS $final_decode -i $tencfile $ENC_OPTS $FLAGS $final_encode \
        -f $final_encode_muxer - || return
    test -z "$ffprobe_opts" || \
        run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads $ffprobe_opts $tencfile || return
}

# The MD5 of the Frames and their dimensions, without the other header lines
# of framemd5. Every Frame is hashed (-fps_mode passthrough: no Frame dropped
# or duplicated on its timestamp), ffmpeg exits with an error on a corrupt
# Frame (-xerror), and its status is checked before the filtering: the status
# of a pipe is the one of its last command on the shells without pipefail. No
# Frame is a failure too, reported on stderr as the caller captures stdout.
frames_md5(){
    md5=$(framemd5 -xerror "$@" -fps_mode passthrough) || return
    frames=$(printf '%s\n' "$md5" | grep '^[0-9]') || { echo "no Frame" >&2; return 1; }
    printf '%s\n' "$md5" | grep '^#dimensions '
    printf '%s\n' "$frames"
}

# Lossless round trips, checked by comparing the MD5 of the decoded Frames
# with the ones of the source Frames; the test fails when they differ, and
# needs no reference file (CMP = null). Without a hwaccel: software encoder,
# software decoder. With a hwaccel: software encoder then hwaccel decoder,
# then the hardware encoder (hw_enc_opt, when given) then software decoder.
# The source and the software decoder take the output options dec_out (e.g.
# a pixel format); the hwaccel decoder takes input options in hw_dec_in (e.g.
# a hw output format, so that a fallback to the software decoder fails) and
# output options in hw_dec_out (e.g. the download filters). On failure, the
# MD5 of the source and of the decoding which differs are printed. A test
# without any encoder to run fails.
enc_dec_lossless(){
    src_fmt=$1
    srcfile=$2
    enc_opt=$3
    dec_out=$4
    hw_enc_opt=$5
    hw_dec_in=$6
    hw_dec_out=$7
    encfile="${outdir}/${test}.nut"
    test $keep -ge 1 || cleanfiles="$cleanfiles $encfile"
    if [ "$src_fmt" = "lavfi" ]; then
        tsrcfile="$srcfile"
    else
        tsrcfile=$(target_path $srcfile)
    fi
    tencfile=$(target_path $encfile)
    if [ -z "$enc_opt" ] && { [ "$hwaccel" = none ] || [ -z "$hw_enc_opt" ]; }; then
        echo "no encoder to run"
        return 1
    fi
    hw=$hwaccel
    hwaccel=none
    src_md5=$(frames_md5 -f $src_fmt -i $tsrcfile $dec_out) || return
    echo "source:"
    echo "$src_md5"
    if [ -n "$enc_opt" ]; then
        ffmpeg -f $src_fmt -i $tsrcfile $enc_opt -bitexact -f nut -y $tencfile || return
        if [ "$hw" = none ]; then
            dec_md5=$(frames_md5 -i $tencfile $dec_out) || return
            what="software decoding"
        else
            hwaccel=$hw
            dec_md5=$(frames_md5 $hw_dec_in -i $tencfile $hw_dec_out) || return
            hwaccel=none
            what="$hw decoding of the software encoding"
        fi
        if [ "$dec_md5" != "$src_md5" ]; then
            echo "$what:"
            echo "$dec_md5"
            hwaccel=$hw
            return 1
        fi
    fi
    if [ "$hw" != none ] && [ -n "$hw_enc_opt" ]; then
        ffmpeg -f $src_fmt -i $tsrcfile $hw_enc_opt -bitexact -f nut -y $tencfile || return
        dec_md5=$(frames_md5 -i $tencfile $dec_out) || return
        if [ "$dec_md5" != "$src_md5" ]; then
            echo "software decoding of the hardware encoding:"
            echo "$dec_md5"
            hwaccel=$hw
            return 1
        fi
    fi
    hwaccel=$hw
}

dv_720p_sparse_audio(){
    full="${outdir}/${test}-full.dv"
    sparse="${outdir}/${test}-sparse.dv"
    joined="${outdir}/${test}-joined.dv"
    remuxed="${outdir}/${test}-remuxed.dv"
    graph='testsrc2=s=960x720:r=24,format=yuv422p'
    test "$keep" -ge 1 || cleanfiles="$cleanfiles $full $sparse $joined $remuxed"
    for i in 1 2 3 4; do
        graph="$graph;sine=r=48000:f=$((997*i)),aresample=ochl=stereo"
    done
    ffmpeg -filter_complex "$graph" -frames:v 2 -c:v dvvideo -threads:v 1 \
           -dct int -enc_time_base:v 1/50 -c:a pcm_s16le $FLAGS -f dv -y "$(target_path "$full")" || return
    ffmpeg -i "$(target_path "$full")" -map 0:v -map 0:a:0 -map 0:a:1 -c copy \
           $FLAGS -f dv -y "$(target_path "$sparse")" || return
    cat "$full" "$sparse" > "$joined" || return
    # In a second sparse pair, mark the first picture's two stereo pairs
    # invalid without changing AF SIZE. The second picture is still empty.
    seq=0
    while test "$seq" -lt 24; do
        aaux_mode=$((seq * 12000 + 6 * 80 + 5 + (1 - seq % 2) * 3 * 16 * 80))
        patch_bytes "$sparse" "$aaux_mode" '\0037' || return
        seq=$((seq + 1))
    done
    cat "$sparse" "$full" >> "$joined" || return
    ffmpeg -i "$(target_path "$joined")" -map 0 -c copy $FLAGS -f dv \
           -y "$(target_path "$remuxed")" || return
    framecrc -i "$(target_path "$remuxed")" -map 0 -c copy
}

stream_demux(){
    src_fmt=$1
    srcfile=$2
    src_opts=$3
    enc_opts=$4
    ffprobe_opts=$5
    tsrcfile=$(target_path $srcfile)
    ffmpeg $DEC_OPTS -f $src_fmt $src_opts -i $tsrcfile $ENC_OPTS $FLAGS $enc_opts \
        -f framecrc - || return
    test -z "$ffprobe_opts" || \
        run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads $ffprobe_opts $tsrcfile || return
}

stream_remux(){
    src_fmt=$1
    srcfile=$2
    src_opts=$3
    enc_fmt=$4
    stream_maps=$5
    final_decode=$6
    final_encode=$7
    ffprobe_opts=$8
    encfile="${outdir}/${test}.${enc_fmt}"
    test $keep -ge 1 || cleanfiles="$cleanfiles $encfile"
    tsrcfile=$(target_path $srcfile)
    tencfile=$(target_path $encfile)
    ffmpeg -f $src_fmt $src_opts -i $tsrcfile $stream_maps -codec copy $FLAGS \
        -f $enc_fmt -y $tencfile || return
    do_md5sum $encfile
    echo $(wc -c $encfile)
    ffmpeg $DEC_OPTS $final_decode -i $tencfile $ENC_OPTS $FLAGS $final_encode \
        -f framecrc - || return
    test -z "$ffprobe_opts" || \
        run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads $ffprobe_opts $tencfile || return
}

# this function is for testing external encoders,
# where the precise output is not controlled by us
# we can still test e.g. that the output can be decoded correctly
enc_external(){
    srcfile=$1
    enc_fmt=$2
    enc_opt=$3
    probe_opt=$4

    srcfile=$(target_path $srcfile)
    encfile=$(target_path "${outdir}/${test}.${enc_fmt}")
    test "$keep" -ge 1 || cleanfiles="$cleanfiles $encfile"

    ffmpeg -i $srcfile $enc_opt -f $enc_fmt -y $encfile || return
    run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads $probe_opt $encfile || return
}

# FIXME: There is a certain duplication between the avconv-related helper
# functions above and below that should be refactored.
ffmpeg2="$target_exec ${target_path}/ffmpeg${PROGSUF}${EXECSUF}"
raw_src="${target_path}/tests/vsynth1/%02d.pgm"
pcm_src="${target_path}/tests/data/asynth1.sw"

[ "${V-0}" -gt 0 ] && echov=echov || echov=:

echov(){
    echo "$@" >&3
}

AVCONV_OPTS="-nostdin -nostats -noauto_conversion_filters -y -cpuflags $cpuflags -filter_threads $threads"
COMMON_OPTS="-flags +bitexact -idct simple -sws_flags $SCALE_FLAGS -fflags +bitexact"
DEC_OPTS="$COMMON_OPTS -threads $threads"
ENC_OPTS="$COMMON_OPTS -threads 1 -dct fastint"

run_avconv(){
    $echov $ffmpeg2 $AVCONV_OPTS $*
    $ffmpeg2 $AVCONV_OPTS $*
}

do_avconv(){
    f="$1"
    shift
    set -- $* ${target_path}/$f
    run_avconv $* || return
    do_md5sum $f
    echo $(wc -c $f)
}

do_avconv_crc(){
    f="$1"
    shift
    printf "%s " "$f"
    run_avconv $* -f crc -
}

lavf_audio(){
    t="${test#lavf-}"
    outdir="tests/data/lavf"
    file=${outdir}/lavf.$t
    test "$keep" -ge 1 || cleanfiles="$cleanfiles $file"
    do_avconv $file -auto_conversion_filters $DEC_OPTS $1 -ar 44100 -f s16le -i $pcm_src \
              "$ENC_OPTS -metadata title=lavftest" -t 1 -qscale 10 $2 || return
    test "$4" = "disable_crc" ||
        do_avconv_crc $file -auto_conversion_filters $DEC_OPTS $3 -i $target_path/$file
}

lavf_container(){
    t="${test#lavf-}"
    outdir="tests/data/lavf"
    file=${outdir}/lavf.$t
    test "$keep" -ge 1 || cleanfiles="$cleanfiles $file"
    do_avconv $file -auto_conversion_filters $DEC_OPTS -f image2 -c:v pgmyuv -i $raw_src $DEC_OPTS \
              -ar 44100 -f s16le $1 -i $pcm_src "$ENC_OPTS -metadata title=lavftest" -b:a 64k -t 1 -qscale:v 10 $2 || return
    test "$3" = "disable_crc" ||
        do_avconv_crc $file -auto_conversion_filters $DEC_OPTS -i $target_path/$file $3
}

lavf_container_attach() {          lavf_container "" "$1 -attach ${raw_src%/*}/00.pgm -metadata:s:t mimetype=image/x-portable-greymap"; }
lavf_container_timecode_nodrop() { lavf_container "" "$1 -timecode 02:56:14:13"; }
lavf_container_timecode_drop()   { lavf_container "" "$1 -timecode 02:56:14.13 -r 30000/1001"; }

lavf_container_timecode()
{
    lavf_container_timecode_nodrop "$@"
    lavf_container_timecode_drop "$@"
    lavf_container "" "$1"
}

lavf_container_fate()
{
    t="${test#lavf-fate-}"
    outdir="tests/data/lavf-fate"
    file=${outdir}/lavf.$t
    cleanfiles="$cleanfiles $file"
    input="${target_samples}/$1"
    ffprobe_opts=$5
    do_avconv $file -auto_conversion_filters $DEC_OPTS $2 -i "$input" \
              "$ENC_OPTS -metadata title=lavftest" $3 -vcodec copy -acodec copy || return
    do_avconv_crc $file -auto_conversion_filters $DEC_OPTS -i $target_path/$file $4
    test -z "$ffprobe_opts" || \
        run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads $ffprobe_opts $file || return
}

lavf_image(){
    no_file_checksums="$3"
    nb_frames=13
    t="${test#lavf-}"
    outdir="tests/data/images/$t"
    mkdir -p "$outdir"
    file=${outdir}/%02d.$t
    if [ "$keep" -lt 1 ]; then
        for i in `seq $nb_frames`; do
            filename=`printf "$file" $i`
            cleanfiles="$cleanfiles $filename"
        done
    fi
    run_avconv $DEC_OPTS -f image2 -c:v pgmyuv -i $raw_src $1 \
              "$ENC_OPTS -metadata title=lavftest" -vf scale -frames $nb_frames \
              -y -qscale 10 $target_path/$file || return
    if [ -z "$no_file_checksums" ]; then
        do_md5sum ${outdir}/02.$t
        echo $(wc -c ${outdir}/02.$t)
    fi
    do_avconv_crc $file -auto_conversion_filters $DEC_OPTS $2 -i $target_path/$file $2
}

lavf_image2pipe(){
    t="${test#lavf-}"
    t="${t%pipe}"
    outdir="tests/data/lavf"
    file=${outdir}/${t}pipe.$t
    do_avconv $file -auto_conversion_filters $DEC_OPTS -f image2 -c:v pgmyuv -i $raw_src \
              -f image2pipe "$ENC_OPTS -metadata title=lavftest" -t 1 -qscale 10 || return
    do_avconv_crc $file -auto_conversion_filters $DEC_OPTS -f image2pipe -i $target_path/$file
}

img2_update_filemtime(){
    outdir="tests/data/lavf"
    file=${outdir}/img2_mtime_%03d.pgm
    cleanfiles="$cleanfiles ${outdir}/img2_mtime_001.pgm ${outdir}/img2_mtime_002.pgm ${outdir}/img2_mtime_003.pgm"
    ffmpeg -f lavfi -i "color=c=black:s=2x2:r=1:d=3,format=gray8" \
           -c:v pgm \
           -metadata creation_time="2024-01-01T00:00:00.000000Z" \
           -update_filemtime 1 \
           -y $file || return
    probe -f image2 -ts_from_file sec \
          -show_entries packet=pts \
          -of csv=p=0 \
          -i $file
}

lavf_video(){
    t="${test#lavf-}"
    outdir="tests/data/lavf"
    file=${outdir}/lavf.$t
    test "$keep" -ge 1 || cleanfiles="$cleanfiles $file"
    do_avconv $file -auto_conversion_filters $DEC_OPTS -f image2 -c:v pgmyuv -i $raw_src \
              "$ENC_OPTS -metadata title=lavftest" -t 1 -qscale 10 $1 $2 || return
    do_avconv_crc $file -auto_conversion_filters $DEC_OPTS -i $target_path/$file $1
}

refcmp_metadata(){
    refcmp=$1
    pixfmt=$2
    fuzz=${3:-0.001}
    filter=${4:-avgblur=4}
    ffmpeg -auto_conversion_filters $FLAGS $ENC_OPTS \
        -lavfi "testsrc2=size=300x200:rate=1:duration=5,format=${pixfmt},split[ref][tmp];[tmp]${filter}[enc];[enc][ref]${refcmp},metadata=print:file=-" \
        -f null /dev/null | awk -v ref=${ref} -v fuzz=${fuzz} -f ${base}/refcmp-metadata.awk -
}

cmp_metadata(){
    refcmp=$1
    pixfmt=$2
    fuzz=${3:-0.001}
    ffmpeg $FLAGS $ENC_OPTS \
        -lavfi "testsrc2=size=300x200:rate=1:duration=5,format=${pixfmt},${refcmp},metadata=print:file=-" \
        -f null /dev/null | awk -v ref=${ref} -v fuzz=${fuzz} -f ${base}/refcmp-metadata.awk -
}

refcmp_metadata_files(){
    file1=$1
    file2=$2
    refcmp=$3
    pixfmt=$4
    fuzz=${5:-0.001}
    ffmpeg -auto_conversion_filters $FLAGS -i $file1 $FLAGS -i $file2 $ENC_OPTS \
        -lavfi "[0:v]format=${pixfmt}[v0];[1:v]format=${pixfmt}[v1];[v0][v1]${refcmp},metadata=print:file=-" \
        -f null /dev/null | awk -v ref=${ref} -v fuzz=${fuzz} -f ${base}/refcmp-metadata.awk -
}

refcmp_metadata_transcode(){
    srcfile=$1
    enc_opt=$2
    enc_fmt=$3
    enc_ext=$4
    shift 4
    encfile="${outdir}/${test}.${enc_ext}"
    cleanfiles="$cleanfiles $encfile"
    tsrcfile=$(target_path $srcfile)
    tencfile=$(target_path $encfile)
    ffmpeg $DEC_OPTS -i $tsrcfile $ENC_OPTS $enc_opt $FLAGS -y -f $enc_fmt $tencfile || return
    refcmp_metadata_files $tencfile $tsrcfile "$@"
}

pixfmt_conversion(){
    conversion="${test#pixfmt-}"
    outdir="tests/data/pixfmt"
    raw_dst="$outdir/$conversion.out.yuv"
    file=${outdir}/${conversion}.yuv
    cleanfiles="$cleanfiles $raw_dst $file"
    run_avconv $DEC_OPTS -r 1 -f image2 -c:v pgmyuv -i $raw_src \
               $ENC_OPTS -f rawvideo -t 1 -s 352x288 -pix_fmt $conversion $target_path/$raw_dst || return
    do_avconv $file $DEC_OPTS -f rawvideo -s 352x288 -pix_fmt $conversion -i $target_path/$raw_dst \
              $ENC_OPTS -f rawvideo -s 352x288 -pix_fmt yuv444p -color_range mpeg
}

pixfmt_conversion_ext(){
    prefix=$1
    suffix=$2
    color_range="${test#pixfmt-}"
    color_range=${color_range%-*}
    conversion="${test#pixfmt-$color_range-}"
    outdir="tests/data/pixfmt"
    file=${outdir}/${color_range}-${conversion}.yuv
    cleanfiles="$cleanfiles $file"
    do_avconv $file $DEC_OPTS -lavfi ${prefix}testsrc=s=352x288,format=${color_range},scale=flags=$SCALE_FLAGS:sws_dither=none,format=$conversion \
              $ENC_OPTS -t 1 -f rawvideo -s 352x288 -pix_fmt ${color_range}${suffix} -color_range mpeg
}

pixdesc(){
    pix_fmt=${test#filter-pixdesc-}
    label=${test#filter-}
    raw_src="${target_path}/tests/vsynth1/%02d.pgm"

    md5file1="${outdir}/${test}-1.md5"
    md5file2="${outdir}/${test}-2.md5"
    cleanfiles="$cleanfiles $md5file1 $md5file2"

    ffmpeg $DEC_OPTS -f image2 -vcodec pgmyuv -i $raw_src \
        $FLAGS $ENC_OPTS -vf "scale,format=$pix_fmt" -vcodec rawvideo -frames:v 5 \
        "-pix_fmt $pix_fmt" -f nut md5:$md5file1
    ffmpeg $DEC_OPTS -f image2 -vcodec pgmyuv -i $raw_src \
        $FLAGS $ENC_OPTS -vf "scale,format=$pix_fmt,pixdesctest" -vcodec rawvideo -frames:v 5 \
        "-pix_fmt $pix_fmt" -f nut md5:$md5file2

    diff -q $md5file1 $md5file2 || return
    printf '%-20s' $label
    cat $md5file1
}

video_filter(){
    filters=$1
    shift
    label=${test#filter-}
    raw_src="${target_path}/tests/vsynth1/%02d.pgm"
    printf '%-20s' $label
    ffmpeg $DEC_OPTS -f image2 -vcodec pgmyuv -i $raw_src \
        $FLAGS $ENC_OPTS -vf "$filters" -vcodec rawvideo -frames:v 5 $* -f nut md5:
}

pixfmts(){
    filter=${test#filter-pixfmts-}
    filter=${filter%_*}
    filter_args=$1
    prefilter_chain=$2
    nframes=${3:-1}

    showfiltfmts="$target_exec $target_path/libavfilter/tests/filtfmts${EXECSUF}"
    scale_exclude_fmts=${outfile}_scale_exclude_fmts
    scale_in_fmts=${outfile}_scale_in_fmts
    scale_out_fmts=${outfile}_scale_out_fmts
    in_fmts=${outfile}_in_fmts

    # exclude pixel formats which are not supported as input
    $showfiltfmts scale | awk -F '[ \r]' '/^INPUT/{ fmt=substr($3, 5); print fmt }' | sort >$scale_in_fmts
    $showfiltfmts scale | awk -F '[ \r]' '/^OUTPUT/{ fmt=substr($3, 5); print fmt }' | sort >$scale_out_fmts
    comm -12 $scale_in_fmts $scale_out_fmts >$scale_exclude_fmts

    $showfiltfmts $filter | awk -F '[ \r]' '/^INPUT/{ fmt=substr($3, 5); print fmt }' | sort >$in_fmts
    pix_fmts=$(comm -12 $scale_exclude_fmts $in_fmts)

    outertest=$test
    for pix_fmt in $pix_fmts; do
        test=$pix_fmt
        video_filter "${prefilter_chain}scale,format=$pix_fmt,$filter=$filter_args" -pix_fmt $pix_fmt -frames:v $nframes || return
    done

    rm $in_fmts $scale_in_fmts $scale_out_fmts $scale_exclude_fmts
    test=$outertest
}

gapless(){
    sample=$(target_path $1)
    extra_args=$2

    decfile1="${outdir}/${test}.out-1"
    decfile2="${outdir}/${test}.out-2"
    decfile3="${outdir}/${test}.out-3"
    cleanfiles="$cleanfiles $decfile1 $decfile2 $decfile3"

    # test packet data
    ffmpeg -auto_conversion_filters $extra_args -i "$sample" \
           -bitexact -c:a copy -f framecrc -y $(target_path $decfile1) || return
    do_md5sum $decfile1
    # test decoded (and cut) data
    ffmpeg -auto_conversion_filters $extra_args -i "$sample" -bitexact -f wav md5: || return
    # the same as above again, with seeking to the start
    ffmpeg -auto_conversion_filters $extra_args -ss 0 -seek_timestamp 1 -i "$sample" \
           -bitexact -c:a copy -f framecrc -y $(target_path $decfile2) || return
    do_md5sum $decfile2
    ffmpeg -auto_conversion_filters $extra_args -ss 0 -seek_timestamp 1 -i "$sample" \
           -bitexact -f wav md5: || return
    # test packet data, with seeking to a specific position
    ffmpeg -auto_conversion_filters $extra_args -ss 5 -seek_timestamp 1 -i "$sample" \
           -bitexact -c:a copy -f framecrc -y $(target_path $decfile3) || return
    do_md5sum $decfile3
}

gaplessenc(){
    sample=$(target_path $1)
    format=$2
    codec=$3

    file1="${outdir}/${test}.out-1"
    cleanfiles="$cleanfiles $file1"

    # test data after reencoding
    ffmpeg -i "$sample" -bitexact -map 0:a -c:a $codec -af aresample \
           -f $format -y "$(target_path "$file1")" || return
    probegaplessinfo "$(target_path "$file1")"
}

audio_match(){
    sample=$(target_path $1)
    trefile=$2
    extra_args=$3

    decfile="${outdir}/${test}.wav"
    cleanfiles="$cleanfiles $decfile"

    ffmpeg -auto_conversion_filters -i "$sample" -bitexact $extra_args -y $(target_path $decfile) || return
    tests/audiomatch${HOSTEXECSUF} $decfile $trefile
}

concat(){
    template=$1
    sample=$2
    mode=$3
    extra_args=$4

    concatfile="${outdir}/${test}.ffconcat"
    packetfile="${outdir}/${test}.ffprobe"
    cleanfiles="$cleanfiles $concatfile $packetfile"

    awk "{gsub(/%SRCFILE%/, \"$sample\"); print}" $template > $concatfile

    if [ "$mode" = "md5" ]; then
        run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -show_streams -show_packets -safe 0 $extra_args $(target_path $concatfile) | tr -d '\r' > $packetfile
        do_md5sum $packetfile
    else
        run ffprobe${PROGSUF}${EXECSUF} -bitexact -threads $threads -show_streams -show_packets -of compact=p=0:nk=1 -safe 0 $extra_args $(target_path $concatfile)
    fi
}

seek_concat(){
    template=$1
    sample=$2
    shift 2

    concatfile="${outdir}/${test}.ffconcat"
    cleanfiles="$cleanfiles $concatfile"

    awk "{gsub(/%SRCFILE%/, \"$sample\"); print}" $template > $concatfile
    run libavformat/tests/seek${EXECSUF} $(target_path $concatfile) -safe 0 "$@"
}

seek_output(){
    format=$1
    output_args=$2
    shift 2

    file="${outdir}/${test}.${format}"
    cleanfiles="$cleanfiles $file"

    ffmpeg $output_args -fflags +bitexact -f $format -y $(target_path $file) || return
    run libavformat/tests/seek${EXECSUF} $(target_path $file) "$@"
}

# Seek in the first $1 bytes of the output.
seek_cut_output(){
    size=$1
    format=$2
    output_args=$3
    shift 3

    file="${outdir}/${test}.${format}"
    cleanfiles="$cleanfiles $file ${file}.cut"

    ffmpeg $output_args -fflags +bitexact -f $format -y $(target_path $file) || return
    dd if=$file of=${file}.cut bs=$size count=1 2>/dev/null
    run libavformat/tests/seek${EXECSUF} $(target_path ${file}.cut) "$@"
}

seek_chained_output(){
    output_args=$1
    shift

    file="${outdir}/${test}.ogg"
    cleanfiles="$cleanfiles $file ${file}.1 ${file}.2"

    ffmpeg $output_args -fflags +bitexact -serial_offset 1 -f ogg -y $(target_path ${file}.1) || return
    ffmpeg $output_args -fflags +bitexact -serial_offset 2 -f ogg -y $(target_path ${file}.2) || return
    cat ${file}.1 ${file}.2 > $file
    run libavformat/tests/seek${EXECSUF} $(target_path $file) "$@"
}

seek_concat_output(){
    output_args=$1
    shift

    file="${outdir}/${test}.ogg"
    concatfile="${outdir}/${test}.ffconcat"
    cleanfiles="$cleanfiles $file $concatfile"

    ffmpeg $output_args -fflags +bitexact -f ogg -y $(target_path $file) || return
    printf "ffconcat version 1.0\nfile %s\nduration 5\nfile %s\nduration 5\n" \
        "${test}.ogg" "${test}.ogg" > $concatfile
    run libavformat/tests/seek${EXECSUF} $(target_path $concatfile) "$@"
}

seek_staggered(){
    sample=$1
    offset=$2
    shift 2

    file="${outdir}/${test}.mov"
    cleanfiles="$cleanfiles $file"

    ffmpeg -i $sample -itsoffset $offset -i $sample -map 0:a -map 1:a -c copy \
        -fflags +bitexact -f mov -y $(target_path $file) || return
    run libavformat/tests/seek${EXECSUF} $(target_path $file) "$@"
}

venc_data(){
    file=$1
    stream=$2
    frames=$3
    run tools/venc_data_dump${EXECSUF} ${file} ${stream} ${frames} ${threads} ${thread_type}
}

generic_tags(){
    src_fmt="$1"
    srcfile="$2"
    enc_fmt="$3"
    enc_codec="$4"
    extra_args="${5:-}"
    transcode "$src_fmt" "$srcfile" "$enc_fmt" \
        "-c:a $enc_codec $extra_args" \
        "-c copy" \
        "-show_entries format_tags"
}

null(){
    :
}

# Make an empty directory for the files of the test.
output_dir(){
    filesdir="${outdir:?}/${test:?}.dir"
    target_dir=${target_exec:+$target_path/}$filesdir
    rm -rf "$filesdir" && mkdir -p "$filesdir" || return
    test "$keep" -ge 1 || cleandir=$filesdir
}

# List every file below the output directory.
list_files(){
    (cd "$filesdir" && find . -type f | sort)
}

# Print the given text files of the output directory.
show_files(){
    for file in "$@"; do
        echo "== $file"
        cat "$filesdir/$file" || return
    done
}

# Compare the packets of two inputs, given as input and output options.
same_packets(){
    for packets in 1 2; do
        framecrc $1 -c copy > "$filesdir/packets$packets" || return
        shift
    done
    grep -c "^[0-9]" "$filesdir/packets1" &&
        diff -u "$filesdir/packets1" "$filesdir/packets2"
}

# Print whether ffmpeg accepts its arguments. Its errors exit with 160 to 254, 8
# for an unknown name, or 127 in some Windows shells. It exits with 255 after a
# signal, and crashes and sanitizers have other values. 127 can also mean that
# ffmpeg did not run, so its exit message is required.
try(){
    run ffmpeg${PROGSUF}${EXECSUF} -nostdin -v verbose -y "$@" 2>"$filesdir/try.log"
    status=$?
    cat "$filesdir/try.log" >&2
    grep -q "Exiting with exit code" "$filesdir/try.log" || status="$status without an exit message"
    rm -f "$filesdir/try.log"
    case $status in
        0) echo accepted ;;
        255) echo "exit status 255" ;;
        8|127|1[6-9][0-9]|2[0-9][0-9]) echo refused ;;
        *) echo "exit status $status" ;;
    esac
}

# Try each further argument between the options in $1 and the output in $2. The
# first one should be valid.
try_options(){
    try_input=$1
    try_output=$2
    shift 2
    try_dir=$target_dir/
    for try_opts in "$@"; do
        try_label=$try_opts
        while [ "$try_label" != "${try_label#*"$try_dir"}" ]; do
            try_label=${try_label%%"$try_dir"*}${try_label#*"$try_dir"}
        done
        printf "%s: %s\n" "$try_label" "$(try $try_input $try_opts $try_output)"
    done
}

# Encrypt the first bytes of a file as in SAMPLE-AES, which no muxer writes, and
# compare the packets of an HLS playlist of it with the source.
# Usage: sample_aes source bytes mux_options "offset size count distance"...
# with one argument per frame, for the parts to encrypt.
sample_aes(){
    output_dir || return
    segment=encrypted.${1##*.}
    dd if="$1" of="$filesdir/plain" bs="$2" count=1 2>/dev/null &&
        cp "$filesdir/plain" "$filesdir/$segment" || return
    mux_opts=$3
    shift 3

    for frame in "$@"; do
        set -- $frame
        n=0
        while [ $n -lt $3 ]; do
            dd if="$filesdir/plain" bs=1 skip=$(($1 + n * $4)) count=$2 2>/dev/null || return
            n=$((n + 1))
        done > "$filesdir/clear"
        ffmpeg -f data -i "$target_dir/clear" -map 0 -c copy -f data \
            -encryption_key 30313233343536373839616263646566 \
            -encryption_iv 000102030405060708090a0b0c0d0e0f -y "crypto:$target_dir/cipher" || return
        n=0
        while [ $n -lt $3 ]; do
            dd if="$filesdir/cipher" bs=1 skip=$((n * $2)) count=$2 2>/dev/null |
                dd of="$filesdir/$segment" bs=1 seek=$(($1 + n * $4)) conv=notrunc 2>/dev/null || return
            n=$((n + 1))
        done
    done

    if [ -n "$mux_opts" ]; then
        ffmpeg -i "$target_dir/plain" -c copy $mux_opts "$target_dir/plain.ts" &&
            ffmpeg -i "$target_dir/$segment" -c copy $mux_opts "$target_dir/encrypted.ts" &&
            mv "$filesdir/plain.ts" "$filesdir/plain" || return
        segment=encrypted.ts
    fi

    printf "0123456789abcdef" > "$filesdir/key"
    {
        printf "%s\n" "#EXTM3U" "#EXT-X-TARGETDURATION:1" \
            "#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"key\",IV=0x000102030405060708090a0b0c0d0e0f"
        # the demuxer reads ahead, so the segment is repeated
        n=0
        while [ $n -lt 40 ]; do
            printf "%s\n" "#EXTINF:1," $segment
            n=$((n + 1))
        done
        echo "#EXT-X-ENDLIST"
    } > "$filesdir/list.m3u8"
    same_packets "-i $target_dir/plain -frames:0 2" \
        "-allowed_extensions ALL -i $target_dir/list.m3u8 -frames:0 2"
}

# Disable globbing: command arguments may contain globbing characters and
# must be kept verbatim
set -f

# A pipeline fails when any of its commands fails, if the shell supports it
(set -o pipefail) 2>/dev/null && set -o pipefail

exec 3>&2
eval $command >"$outfile" 2>$errfile
err=$?

if [ $err -gt 128 ]; then
    sig=$(kill -l $err 2>/dev/null)
    test "${sig}" = "${sig%[!A-Za-z]*}" || unset sig
fi

if test -e "$ref" || test $cmp = "oneline" || test $cmp = "null" || test $cmp = "grep" ; then
    case $cmp in
        diff)   diff -u -b "$ref" "$outfile"            >$cmpfile ;;
        rawdiff)diff -u    "$ref" "$outfile"            >$cmpfile ;;
        oneoff) oneoff     "$ref" "$outfile"            >$cmpfile ;;
        stddev) stddev     "$ref" "$outfile"            >$cmpfile ;;
        oneline)oneline    "$ref" "$outfile"            >$cmpfile ;;
        grep)   grep       "$ref" "$errfile"            >$cmpfile ;;
        null)   cat               "$outfile"            >$cmpfile ;;
    esac
    cmperr=$?
    test $err = 0 && err=$cmperr
    if [ "$report_type" = "ignore" ]; then
        test $err = 0 || echo "IGNORE\t${test}" && err=0 && unset sig
    else
        test $err = 0 || cat $cmpfile
    fi
else
    echo "reference file '$ref' not found"
    err=1
fi

if [ $err -eq 0 ] && test $report_type = "standard" ; then
    unset cmpo erro
else
    echo "threads=$threads" >> "$errfile"
    cmpo="$($base64 <$cmpfile)"
    erro="$($base64 <$errfile)"
fi
echo "${test}:${sig:-$err}:$cmpo:$erro" >$repfile

if test $err != 0 && test $gen != "no" && test "${ref#tests/data/}" = "$ref" ; then
    echo "GEN     $ref"
    cp -f "$outfile" "$ref"
    err=$?
fi

if test $err = 0; then
    if test $keep -lt 2; then
        set +f
        rm -f "$outfile" "$errfile" "$cmpfile" $cleanfiles
        test -z "$cleandir" || rm -rf "$cleandir"
    fi
elif test $gen = "no"; then
    echo "Test $test failed. Look at $errfile for details."
    test "${V:-0}" -gt 0 && cat $errfile
else
    echo "Updating reference failed, possibly no output file was generated."
fi
exit $err
