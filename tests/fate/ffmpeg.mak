FATE_FFMPEG-$(call FILTERFRAMECRC, COLOR) += fate-ffmpeg-filter_complex
fate-ffmpeg-filter_complex: CMD = framecrc -filter_complex color=d=1:r=5 -fflags +bitexact

FATE_FFMPEG-$(call FILTERFRAMECRC, COLOR SPLIT NULLSINK NULL) += fate-ffmpeg-filter_complex-nullsink
fate-ffmpeg-filter_complex-nullsink: CMD = framecrc -filter_complex "color=d=1:r=5,split[a][b];[a]nullsink;[b]null" -fflags +bitexact

# Ticket 6603
FATE_FFMPEG-$(call FILTERFRAMECRC, AEVALSRC ASETNSAMPLES ARESAMPLE, AC3_FIXED_ENCODER) += fate-ffmpeg-filter_complex_audio
fate-ffmpeg-filter_complex_audio: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=0:d=0.1,asetnsamples=1537" -c ac3_fixed

# Ticket 6375, use case of NoX
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MOV, PNG ALAC, ARESAMPLE_FILTER) += fate-ffmpeg-attached_pics
fate-ffmpeg-attached_pics: CMD = threads=2 framecrc -i $(TARGET_SAMPLES)/lossless-audio/inside.m4a -threads 1 -max_muxing_queue_size 16 -af aresample

FATE_SAMPLES_FFMPEG-$(call FILTERDEMDEC, COLORKEY OVERLAY SCALE, MPEGPS IMAGE_PPM_PIPE, CAVS PPM, CAVSVIDEO_PARSER) += fate-ffmpeg-filter_colorkey
fate-ffmpeg-filter_colorkey: tests/data/filtergraphs/colorkey
fate-ffmpeg-filter_colorkey: CMD = framecrc -auto_conversion_filters -idct simple -fflags +bitexact -flags +bitexact  -sws_flags +accurate_rnd+bitexact -i $(TARGET_SAMPLES)/cavs/cavs.mpg -fflags +bitexact -flags +bitexact -sws_flags +accurate_rnd+bitexact -i $(TARGET_SAMPLES)/lena.pnm -an -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/colorkey -sws_flags +accurate_rnd+bitexact -fflags +bitexact -flags +bitexact -qscale 2 -frames:v 10

FATE_FFMPEG-$(call FILTERFRAMECRC, COLOR) += fate-ffmpeg-lavfi
fate-ffmpeg-lavfi: CMD = framecrc -lavfi color=d=1:r=5 -fflags +bitexact

# -reinit_filter 0 keeps the graph when the size changes, so n keeps counting
FATE_FFMPEG-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SENDCMD CROP, LAVFI_INDEV WRAPPED_AVFRAME_DECODER FILE_PROTOCOL) += fate-ffmpeg-noreinit-resize
fate-ffmpeg-noreinit-resize: tests/data/filtergraphs/noreinit-resize
fate-ffmpeg-noreinit-resize: CMD = framecrc -reinit_filter 0 -f lavfi -graph_file $(TARGET_PATH)/tests/data/filtergraphs/noreinit-resize -i dummy -vf crop=16:8:2*n:0

FATE_FFMPEG-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SETPARAMS SCALE, LAVFI_INDEV WRAPPED_AVFRAME_DECODER MPEG2VIDEO_ENCODER) += fate-ffmpeg-chroma-location
fate-ffmpeg-chroma-location: CMD = framecrc -auto_conversion_filters -f lavfi -i testsrc2=s=64x64:r=25:d=1,format=yuv420p,setparams=chroma_location=topleft -sws_flags +accurate_rnd+bitexact -flags +bitexact -idct simple -dct fastint -threads 1 -c:v mpeg2video -qscale:v 2 -frames:v 1

FATE_FFMPEG-$(call ALLYES, TESTSRC2_FILTER FORMAT_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER SPEEDHQ_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-ffmpeg-speedhq-444-psnr
fate-ffmpeg-speedhq-444-psnr: CMD = framecrc -cpuflags 0 -f lavfi -i testsrc2=s=128x64:r=25:d=1,format=yuv444p -flags +bitexact+psnr -idct simple -dct fastint -threads 1 -c:v speedhq -qscale:v 3 -frames:v 1

FATE_SPEEDHQ_MB_QUANT = fate-ffmpeg-speedhq-qp-rd fate-ffmpeg-speedhq-masking
FATE_FFMPEG-$(call ENCMUX, SPEEDHQ, NULL, TESTSRC2_FILTER FORMAT_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER) += $(FATE_SPEEDHQ_MB_QUANT)
$(FATE_SPEEDHQ_MB_QUANT): CMP = grep
$(FATE_SPEEDHQ_MB_QUANT): REF = SpeedHQ does not support macroblock quantization
fate-ffmpeg-speedhq-qp-rd: CMD = ffmpeg -f lavfi -i testsrc2=s=32x32,format=yuv444p -frames:v 1 -c:v speedhq -q:v 12 -mbd rd -mpv_flags +qp_rd -f null -; test $$? -ne 0
fate-ffmpeg-speedhq-masking: CMD = ffmpeg -f lavfi -i testsrc2=s=128x128,format=yuv444p -frames:v 1 -c:v speedhq -b:v 100k -lumi_mask 5 -f null -; test $$? -ne 0

# DefineBitsLossless2, 3x1024 red/green checkerboard, alpha 64/192. Row padding totals one palette.
SWF_PAL8 = data:application/octet-stream;base64,RldTCU8AAACAAAAB4AACgAAAGQEAPwkwAAAAAQADAwAABAF42u3FgQkAQAgDsbqZo/9oL44hoUfTSefNKtMeSZIkSZI86gcc+AgBQAAAAA==
FATE_FFMPEG-$(call ENCMUX, RAWVIDEO, FRAMECRC, RAWVIDEO_DECODER SWF_DEMUXER ZLIB DATA_PROTOCOL PIPE_PROTOCOL) += fate-swf-pal8
fate-swf-pal8: CMD = framecrc -f swf -i "$(SWF_PAL8)" -pix_fmt +pal8

# Odd dimensions: Quality Stats and the RD MB decision must include the last chroma sample.
FATE_FFMPEG-$(call ENCMUX, MPEG4, FRAMECRC, COLOR_FILTER FORMAT_FILTER GEQ_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER PIPE_PROTOCOL) += fate-ffmpeg-mpeg4-odd-psnr
fate-ffmpeg-mpeg4-odd-psnr: CMD = framecrc -f lavfi -i "color=s=33x33:r=25:d=1,format=yuv420p,geq=lum=mod(X*13+Y*Y*5+N*31\,256):cb=mod(X*X*13+Y*3+N*17\,256):cr=mod(X*11+Y*X*13+N*23\,256)" -flags +bitexact+psnr -idct simple -dct fastint -threads 1 -c:v mpeg4 -mbd rd -qscale:v 24 -frames:v 2

# Gray encoding codes and reconstructs neutral chroma, including 4:2:2 inter blocks 6 and 7.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, FRAMECRC, TESTSRC2_FILTER FORMAT_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER PIPE_PROTOCOL) += fate-ffmpeg-mpeg2-422-gray-psnr
fate-ffmpeg-mpeg2-422-gray-psnr: CMD = framecrc -f lavfi -i testsrc2=s=64x48:r=25:d=1,format=yuv422p -flags +bitexact+gray+psnr -idct simple -dct fastint -threads 1 -c:v mpeg2video -qscale:v 3 -g 3 -frames:v 5

# AIC quantizes the gray chroma DC residual itself.
FATE_FFMPEG-$(call ENCMUX, H263P, FRAMECRC, TESTSRC2_FILTER FORMAT_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER PIPE_PROTOCOL) += fate-ffmpeg-h263p-aic-gray-psnr
fate-ffmpeg-h263p-aic-gray-psnr: CMD = framecrc -f lavfi -i testsrc2=s=32x32:r=25:d=1,format=yuv420p -flags +bitexact+gray+psnr+aic -idct simple -dct fastint -threads 1 -c:v h263p -qscale:v 3 -frames:v 1

# B-VOP macroblocks skipped with their co-located MB must not reconstruct a residual.
FATE_FFMPEG-$(call ENCMUX, MPEG4, FRAMECRC, TESTSRC2_FILTER FORMAT_FILTER TRIM_FILTER LOOP_FILTER SETPTS_FILTER DRAWBOX_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER PIPE_PROTOCOL) += fate-ffmpeg-mpeg4-bskip-psnr
fate-ffmpeg-mpeg4-bskip-psnr: CMD = framecrc -f lavfi -i "testsrc2=s=64x64:r=25:d=1,format=yuv420p,trim=end_frame=1,loop=loop=4:size=1,setpts=N/25/TB,drawbox=x=16:y=16:w=8:h=8:c=white@0.15:t=fill:enable=mod(n\,2)" -flags +bitexact+psnr -idct simple -dct fastint -threads 1 -c:v mpeg4 -qscale:v 31 -bf 1 -frames:v 5

FATE_FFMPEG-$(call ENCMUX, MPEG4, M4V, TESTSRC2_FILTER FILE_PROTOCOL) += fate-mpeg4-skip-rd
fate-mpeg4-skip-rd: CMD = md5 -filter_complex testsrc2=s=160x112:r=25 -frames:v 2 -c:v mpeg4 -flags +bitexact -dct fastint -idct simple -threads 1 -q:v 12 -mbd rd -mpv_flags +qp_rd+skip_rd -f m4v

# Explicit -color_primaries and -color_trc override the frame defaults in the encoder context.
FATE_FFMPEG_FFPROBE-$(call REMUX, MPEG2VIDEO MPEGVIDEO, \
    MPEG2VIDEO_ENCODER LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER \
    FORMAT_FILTER SETPARAMS_FILTER MPEG1VIDEO_DECODER MPEGVIDEO_PARSER \
    EXTRACT_EXTRADATA_BSF) += \
    fate-ffmpeg-color-tags fate-ffmpeg-color-tags-primaries fate-ffmpeg-color-tags-unknown
fate-ffmpeg-color-tags:           COLOR_OPTS = -color_primaries bt470bg -color_trc linear
fate-ffmpeg-color-tags-primaries: COLOR_OPTS = -color_primaries bt470bg
# Keep the colour description present to check the explicit unspecified codes.
fate-ffmpeg-color-tags-unknown:   COLOR_OPTS = -color_primaries unknown -color_trc unknown -seq_disp_ext always
fate-ffmpeg-color-tags fate-ffmpeg-color-tags-primaries fate-ffmpeg-color-tags-unknown: CMD = transcode lavfi "testsrc2=s=64x64:r=25:d=0.04,format=yuv420p,setparams=color_primaries=bt709:color_trc=bt709" mpeg2video \
    "-c:v mpeg2video -qscale:v 2 -frames:v 1 $(COLOR_OPTS)" "-c copy" \
    "-show_entries stream=color_primaries,color_transfer -of default=nw=1"
FATE_FFMPEG_FFPROBE += $(FATE_FFMPEG_FFPROBE-yes)

FATE_FFMPEG-$(if $(CONFIG_SMALL),no,$(call ALLYES, TESTSRC2_FILTER SCALE_FILTER FORMAT_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER RAWVIDEO_ENCODER NULL_MUXER)) += fate-ffmpeg-print-graphs-compact
fate-ffmpeg-print-graphs-compact: CMD = ffmpeg -f lavfi -i testsrc2=s=64x64:r=25:d=0.08 -filter_complex "[0:v]scale=32:32,format=yuv420p[v]" -map "[v]" -c:v rawvideo -print_graphs_file - -print_graphs_format compact -f null -

FATE_FFMPEG-$(call ENCDEC2, MPEG4, RAWVIDEO, AVI, RAWVIDEO_DEMUXER FRAMECRC_MUXER) += fate-force_key_frames
fate-force_key_frames: tests/data/vsynth1.yuv
fate-force_key_frames: CMD = enc_dec \
  "rawvideo -s 352x288 -pix_fmt yuv420p" tests/data/vsynth1.yuv    \
  avi "-c mpeg4 -g 240 -qscale 10 -force_key_frames 0.5,0:00:01.5" \
  framecrc "" "-skip_frame nokey"

# test -force_key_frames source with and without framerate conversion
# * we don't care about the actual video content, so replace it with
#   a 2x2 black square to speed up encoding
# * force mpeg2video to only emit keyframes when explicitly requested
fate-force_key_frames-source: CMD = framecrc -i $(TARGET_SAMPLES)/h264/intra_refresh.h264 \
  -vf crop=2:2,drawbox=color=black:t=fill    \
  -c:v mpeg2video -g 400 -sc_threshold 99999 \
  -force_key_frames source
fate-force_key_frames-source-drop: CMD = framecrc -i $(TARGET_SAMPLES)/h264/intra_refresh.h264 \
  -vf crop=2:2,drawbox=color=black:t=fill    \
  -c:v mpeg2video -g 400 -sc_threshold 99999 \
  -force_key_frames source -r 1
fate-force_key_frames-source-dup: CMD = framecrc -i $(TARGET_SAMPLES)/h264/intra_refresh.h264 \
  -vf crop=2:2,drawbox=color=black:t=fill    \
  -c:v mpeg2video -g 400 -sc_threshold 99999 \
  -force_key_frames source -r 39 -force_fps -strict experimental

fate-force_key_frames-scd_metadata: CMD = framecrc -i $(TARGET_SAMPLES)/h264/intra_refresh.h264 \
  -vf scdet=threshold=10,crop=2:2,drawbox=color=black:t=fill \
  -c:v mpeg2video -g 400 \
  -force_key_frames scd_metadata

FATE_SAMPLES_FFMPEG-$(call ENCDEC, MPEG2VIDEO H264, FRAMECRC H264, H264_PARSER CROP_FILTER DRAWBOX_FILTER SCDET_FILTER PIPE_PROTOCOL) += \
    fate-force_key_frames-source fate-force_key_frames-source-drop fate-force_key_frames-source-dup fate-force_key_frames-scd_metadata

# Tests that the video is properly autorotated using the contained
# display matrix and that the generated file does not contain
# a display matrix any more.
FATE_SAMPLES_FFMPEG_FFPROBE-$(call TRANSCODE, MPEG2VIDEO, MOV, H264_DECODER EXTRACT_EXTRADATA_BSF) += fate-autorotate
fate-autorotate: CMD = transcode "mov" $(TARGET_SAMPLES)/filter/sample-in-issue-505.mov mov "-c:v mpeg2video -an" "-c copy -t 0.5" "-show_entries stream_side_data_list"

FATE_SAMPLES_FFMPEG-$(call FILTERDEMDEC, OVERLAY SCALE, RAWVIDEO VOBSUB, RAWVIDEO DVDSUB, DVDSUB_ENCODER) += fate-sub2video
fate-sub2video: tests/data/vsynth_lena.yuv
fate-sub2video: CMD = framecrc -auto_conversion_filters \
  -f rawvideo -r 5 -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth_lena.yuv \
  -ss 132 -i $(TARGET_SAMPLES)/sub/vobsub.idx \
  -filter_complex "sws_flags=+accurate_rnd+bitexact\;[0:0]scale=720:480[v]\;[v][1:0]overlay[v2]" \
  -map "[v2]" -c:v rawvideo -threads 1 -map 1:s -c:s dvdsub

# Very basic sub2video example, decode and convert to AVFrame with sub2video.
# Attempt to not touch timestamps.
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, VOBSUB, DVDSUB, SCALE_FILTER) += fate-sub2video_basic
fate-sub2video_basic: CMD = framecrc -auto_conversion_filters \
  -i $(TARGET_SAMPLES)/sub/vobsub.idx \
  -pix_fmt bgra \
  -fps_mode passthrough -copyts \
  -filter_complex "sws_flags=+accurate_rnd+bitexact\;[0:s:0]scale" \
  -c:v rawvideo -threads 1

# Time-limited run with a sample that doesn't require seeking and
# contains samples within the initial period.
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, SUP, PGSSUB, SCALE_FILTER RAWVIDEO_ENCODER) += fate-sub2video_time_limited
fate-sub2video_time_limited: CMD = framecrc -auto_conversion_filters \
  -i $(TARGET_SAMPLES)/sub/pgs_sub.sup \
  -pix_fmt bgra \
  -fps_mode passthrough -copyts \
  -t 15 \
  -filter_complex "sws_flags=+accurate_rnd+bitexact\;[0:s:0]scale" \
  -c:v rawvideo -threads 1

FATE_FFMPEG-$(call ENCDEC, PCM_S16LE, PCM_S16LE) += fate-unknown_layout-pcm
fate-unknown_layout-pcm: $(AREF)
fate-unknown_layout-pcm: CMD = md5 \
  -guess_layout_max 0 -f s16le -ac 1 -ar 44100 -i $(TARGET_PATH)/$(AREF) -f s16le

FATE_FFMPEG-$(call FILTERDEMDECENCMUX, ARESAMPLE, PCM_S32LE, PCM_S32LE, AC3_FIXED, AC3) += fate-unknown_layout-ac3
fate-unknown_layout-ac3: $(AREF)
fate-unknown_layout-ac3: CMD = md5 -auto_conversion_filters \
  -guess_layout_max 0 -f s32le -ac 1 -ar 44100 -i $(TARGET_PATH)/$(AREF) \
  -f ac3 -flags +bitexact -c ac3_fixed

FATE_FFMPEG-$(call FILTERDEMDEC, AMIX ARESAMPLE SINE, RAWVIDEO, \
                           PCM_S16LE RAWVIDEO, LAVFI_INDEV  \
                           MPEG4_ENCODER AC3_FIXED_ENCODER) \
                           += fate-shortest
fate-shortest: tests/data/vsynth1.yuv
fate-shortest: CMD = framecrc -auto_conversion_filters -f lavfi -i "sine=3000:d=10" -f lavfi -i "sine=1000:d=1" -sws_flags +accurate_rnd+bitexact -fflags +bitexact -flags +bitexact -idct simple -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv -filter_complex "[0:a:0][1:a:0]amix=inputs=2[audio]" -map 2:v:0 -map "[audio]" -sws_flags +accurate_rnd+bitexact -fflags +bitexact -flags +bitexact -idct simple -dct fastint -qscale 10 -threads 1 -c:v mpeg4 -c:a ac3_fixed -shortest

# Fill the pre-mux FIFO with eight audio packets before video is ready.
# Map audio first so its EOF is sent before video EOF can start the muxer.
# The framecrc header exceeds -fs 1, so the muxer stops on the first packet
# even if the audio EOF was lost. This lets the broken version exit
# successfully, so reject error, fatal and panic log-level markers instead.
# This avoids matching the message text and ignores ordinary diagnostics
# from external executors.
FATE_FFMPEG-$(call ALLYES, LAVFI_INDEV TESTSRC2_FILTER SINE_FILTER TRIM_FILTER \
                           WRAPPED_AVFRAME_DECODER WRAPPED_AVFRAME_ENCODER \
                           FRAMECRC_MUXER PIPE_PROTOCOL) += fate-ffmpeg-premux-eof
fate-ffmpeg-premux-eof: CMP = null
fate-ffmpeg-premux-eof: CMD = framecrc -loglevel level+error -f lavfi \
    -i "testsrc2=s=64x64:r=10:d=0.2[out0];sine=r=8000:samples_per_frame=256:d=0.256[out1]" \
    -map 0:a -map 0:v -vf trim=start=0.4 -c:v wrapped_avframe -c:a copy \
    -max_muxing_queue_size:a 8 -muxing_queue_data_threshold:a 8 -fs 1 \
    && awk "/[[](error|fatal|panic)[]]/ { exit 1 }" "$$errfile"

# -shortest used to stall when the audio frames reaching the sync queue were
# smaller than the encoder frame size: the audio FIFO grew until
# av_fifo_write() returned ENOSPC. Both sources share one lavfi input:
# video produces two frames, but input EOF waits for the audio sink too,
# so audio can run ahead without -re. d=45 (360000 frames at n=1) leaves
# room for frames drained by the heartbeat over the 1 MiB / sizeof(void*)
# FIFO limit (262144 entries on 32-bit, 131072 on 64-bit).
FATE_FFMPEG-$(call ALLYES, LAVFI_INDEV COLOR_FILTER ANULLSRC_FILTER \
                           ARESAMPLE_FILTER AFORMAT_FILTER \
                           FORMAT_FILTER PCM_U8_DECODER \
                           WRAPPED_AVFRAME_DECODER MPEG4_ENCODER \
                           AAC_ENCODER NULL_MUXER) \
                           += fate-ffmpeg-shortest-small-audio-frames
fate-ffmpeg-shortest-small-audio-frames: CMP = null
fate-ffmpeg-shortest-small-audio-frames: CMD = ffmpeg -auto_conversion_filters \
    -f lavfi -i "color=s=16x16:r=1:d=2[out0];anullsrc=r=8000:cl=mono:n=1:d=45[out1]" \
    -map 0:v -map 0:a -c:v mpeg4 -c:a aac -shortest -shortest_buf_duration 0.1 -f null -

# The audio frame extending past the end of a frame-limited video stream is
# cut there, it used to be dropped, making the audio up to a frame too short.
FATE_FFMPEG-$(call ALLYES, LAVFI_INDEV COLOR_FILTER SINE_FILTER \
                           WRAPPED_AVFRAME_DECODER PCM_S16LE_DECODER \
                           RAWVIDEO_ENCODER PCM_S16LE_ENCODER FRAMECRC_MUXER \
                           PIPE_PROTOCOL) \
                           += fate-ffmpeg-frames-cut-audio fate-ffmpeg-frames-cut-audio-round
fate-ffmpeg-frames-cut-audio: CMD = framecrc \
    -f lavfi -i "color=s=16x16:r=30000/1001:d=2[out0];sine=r=48000:samples_per_frame=4800:d=2[out1]" \
    -map 0:v -map 0:a -frames:v 10
# the end, 1601.6 samples, rounds to the whole frame
fate-ffmpeg-frames-cut-audio-round: CMD = framecrc \
    -f lavfi -i "color=s=16x16:r=30000/1001:d=2[out0];sine=r=48000:samples_per_frame=1602:d=2[out1]" \
    -map 0:v -map 0:a -frames:v 1

# the cut audio ending at 14715, after 14714.7, passes the muxing sync queue
FATE_FFMPEG-$(call ALLYES, LAVFI_INDEV COLOR_FILTER SINE_FILTER \
                           AFORMAT_FILTER ARESAMPLE_FILTER \
                           RAWVIDEO_ENCODER PCM_S16LE_ENCODER FRAMECRC_MUXER \
                           PIPE_PROTOCOL) \
                           += fate-ffmpeg-frames-cut-audio-copy
fate-ffmpeg-frames-cut-audio-copy: CMD = framecrc \
    -filter_complex "color=s=16x16:r=30000/1001:d=2[v];sine=r=44100:samples_per_frame=4410:d=2[a]" \
    -f lavfi -i "sine=r=44100:samples_per_frame=4410:d=2,aformat=u8" \
    -map "[v]" -map "[a]" -map 0:a -c:a:1 copy -frames:v 10

# streamcopy of reordered packets with -frames on one stream must not drop
# trailing reordered packets from another stream
FATE_FFMPEG-$(call ALLYES, LAVFI_INDEV TESTSRC2_FILTER FORMAT_FILTER \
                           WRAPPED_AVFRAME_DECODER MPEG2VIDEO_ENCODER \
                           MPEGVIDEO_PARSER EXTRACT_EXTRADATA_BSF \
                           MATROSKA_MUXER MATROSKA_DEMUXER \
                           FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) \
                           += fate-ffmpeg-frames-copy-reordered
fate-ffmpeg-frames-copy-reordered: CMD = transcode lavfi \
    "testsrc2=s=32x32:r=25,format=yuv420p" matroska \
    "-frames:v 15 -c:v mpeg2video -bf 2 -g 15 -q:v 10 -flags +bitexact -dct fastint -idct simple -threads 1" \
    "-map 0:v -map 0:v -c copy -frames:v:0 15"

# test interleaving video with a sparse subtitle stream
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MATROSKA,, COLOR_FILTER VOBSUB_DEMUXER \
                           RAWVIDEO_ENCODER MATROSKA_MUXER) += fate-shortest-sub
fate-shortest-sub: CMD = transcode                                                                    \
        vobsub $(TARGET_SAMPLES)/sub/vobsub.idx matroska                                              \
        "-filter_complex 'color=s=1x1:rate=1:duration=400' -pix_fmt rgb24 -allow_raw_vfw 1 -c:s copy -c:v rawvideo"  \
        "-map 0 -c copy -shortest -shortest_buf_duration 40 -max_delay 1"

# Basic test for fix_sub_duration, which calculates duration based on the
# following subtitle's pts.
FATE_SAMPLES_FFMPEG-$(call FILTERDEMDECENCMUX, MOVIE, MPEGVIDEO, \
                           MPEG2VIDEO, SUBRIP, SRT, LAVFI_INDEV  \
                           MPEGVIDEO_PARSER CCAPTION_DECODER PIPE_PROTOCOL) \
                           += fate-ffmpeg-fix_sub_duration
fate-ffmpeg-fix_sub_duration: CMD = fmtstdout srt -fix_sub_duration \
  -real_time 1 -f lavfi \
  -i "movie=$(TARGET_SAMPLES)/sub/Closedcaption_rollup.m2v[out0+subcc]"

# Basic test for fix_sub_duration_heartbeat, which causes a buffered subtitle
# to be pushed out when a video keyframe is received from an encoder.
FATE_SAMPLES_FFMPEG-$(call FILTERDEMDECENCMUX, MOVIE, MPEGVIDEO, \
                           MPEG2VIDEO, SUBRIP, SRT, LAVFI_INDEV  \
                           MPEGVIDEO_PARSER CCAPTION_DECODER \
                           MPEG2VIDEO_ENCODER NULL_MUXER PIPE_PROTOCOL) \
                           += fate-ffmpeg-fix_sub_duration_heartbeat
fate-ffmpeg-fix_sub_duration_heartbeat: CMD = fmtstdout srt -fix_sub_duration \
  -real_time 1 -f lavfi \
  -i "movie=$(TARGET_SAMPLES)/sub/Closedcaption_rollup.m2v[out0+subcc]" \
  -map 0:v  -map 0:s -fix_sub_duration_heartbeat:v:0 \
  -c:v mpeg2video -b:v 2M -g 30 -sc_threshold 1000000000 \
  -c:s srt \
  -f null -
# FIXME: disabling comparison against reference as after ffmpeg multithreading
#        went in, this test started depending on how far the input side
#        progressed compared to how quickly the output encoded packets,
#        causing spurious failures on the CI.
fate-ffmpeg-fix_sub_duration_heartbeat: CMP = null

# FIXME: the integer AAC decoder does not produce the same output on all platforms
# so until that is fixed we use the volume filter to silence the data
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MATROSKA, H264 AAC_FIXED, PCM_S32LE_ENCODER VOLUME_FILTER ARESAMPLE_FILTER) += fate-ffmpeg-streamloop-transcode-av
fate-ffmpeg-streamloop-transcode-av: CMD = \
    framecrc -auto_conversion_filters -stream_loop 3 -c:a aac_fixed -i $(TARGET_SAMPLES)/mkv/1242-small.mkv \
    -af volume=0:precision=fixed -c:a pcm_s32le

FATE_STREAMCOPY-$(call REMUX, MP4 MOV, EAC3_DEMUXER) += fate-copy-trac3074
fate-copy-trac3074: CMD = transcode eac3 $(TARGET_SAMPLES)/eac3/csi_miami_stereo_128_spx.eac3\
                     mp4 "-codec copy -map 0" "-codec copy"

FATE_STREAMCOPY-$(call TRANSCODE, RAWVIDEO DVVIDEO, MOV, PCM_S16LE_DECODER) += fate-copy-trac236
fate-copy-trac236: CMD = transcode mov $(TARGET_SAMPLES)/mov/fcp_export8-236.mov\
                     mov "-codec copy -map 0"

FATE_STREAMCOPY-$(call TRANSCODE, RAWVIDEO MPEG2VIDEO, MXF, MPEGTS_DEMUXER MPEGVIDEO_PARSER MPEGAUDIO_PARSER MP2_DECODER ARESAMPLE_FILTER PCM_S16LE_DECODER) += fate-copy-trac4914
fate-copy-trac4914: CMD = transcode mpegts $(TARGET_SAMPLES)/mpeg2/xdcam8mp2-1s_small.ts\
                      mxf "-c:a pcm_s16le -af aresample -c:v copy"

FATE_STREAMCOPY-$(call TRANSCODE, RAWVIDEO MPEG2VIDEO, AVI, MPEGTS_DEMUXER MPEGVIDEO_PARSER MPEGAUDIO_PARSER EXTRACT_EXTRADATA_BSF MP2_DECODER ARESAMPLE_FILTER) += fate-copy-trac4914-avi
fate-copy-trac4914-avi: CMD = transcode mpegts $(TARGET_SAMPLES)/mpeg2/xdcam8mp2-1s_small.ts\
                          avi "-c:a copy -c:v copy" "-af aresample"

FATE_STREAMCOPY-$(call TRANSCODE, RAWVIDEO H264, AVI, H264_DEMUXER H264_PARSER EXTRACT_EXTRADATA_BSF) += fate-copy-trac2211-avi
fate-copy-trac2211-avi: CMD = transcode "h264 -r 14" $(TARGET_SAMPLES)/h264/bbc2.sample.h264\
                          avi "-c:v copy"

ifneq (,$(filter fate-lavf-apng,$(FATE_LAVF_VIDEO)))
FATE_STREAMCOPY-$(call TRANSCODE, RAWVIDEO APNG, APNG) += fate-copy-apng
endif
fate-copy-apng: fate-lavf-apng
fate-lavf-apng: KEEP_FILES ?= 1
fate-copy-apng: CMD = transcode apng tests/data/lavf/lavf.apng apng "-c:v copy"

FATE_STREAMCOPY-$(call DEMMUX, OGG, OGG) += fate-limited_input_seek fate-limited_input_seek-copyts
fate-limited_input_seek: CMD = md5 -ss 1.5 -t 1.3 -i $(TARGET_SAMPLES)/vorbis/moog_small.ogg -c:a copy -fflags +bitexact -f ogg
fate-limited_input_seek-copyts: CMD = md5 -ss 1.5 -t 1.3 -i $(TARGET_SAMPLES)/vorbis/moog_small.ogg -c:a copy -copyts -fflags +bitexact -f ogg

FATE_STREAMCOPY-$(call REMUX, PSP MOV, H264_PARSER H264_DECODER) += fate-copy-psp
fate-copy-psp: CMD = transcode "mov" $(TARGET_SAMPLES)/h264/wwwq_cut.mp4\
                      psp "-c copy" "-codec copy"

FATE_STREAMCOPY-$(call FRAMEMD5, FLV, H264, H264_PARSER) += fate-ffmpeg-streamloop-copy
fate-ffmpeg-streamloop-copy: CMD = framemd5 -stream_loop 2 -i $(TARGET_SAMPLES)/flv/streamloop.flv -c copy

tests/data/audio_shorter_than_video.nut: TAG = GEN
tests/data/audio_shorter_than_video.nut: tests/data/vsynth_lena.yuv
tests/data/audio_shorter_than_video.nut: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -sws_flags +accurate_rnd+bitexact -fflags +bitexact -flags +bitexact -idct simple -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth_lena.yuv \
        -f lavfi -i "sine=1000:d=1" \
        -sws_flags +accurate_rnd+bitexact -fflags +bitexact -flags +bitexact -idct simple -dct fastint -qscale 10 -c:v mpeg4 -threads 1 -c:a pcm_s16le -bitexact \
        -y $(TARGET_PATH)/tests/data/audio_shorter_than_video.nut 2>/dev/null

FATE_STREAMCOPY-$(call FRAMEMD5, NUT, RAWVIDEO PCM_S16LE MPEG4,  \
                                 RAWVIDEO_DEMUXER LAVFI_INDEV    \
                                 MPEG4_ENCODER PCM_S16LE_ENCODER \
                                 SINE_FILTER ARESAMPLE_FILTER AMIX_FILTER \
                                 NUT_MUXER AC3_FIXED_ENCODER)    \
                               += fate-copy-shortest1 fate-copy-shortest2
fate-copy-shortest1 fate-copy-shortest2: tests/data/audio_shorter_than_video.nut
fate-copy-shortest1: CMD = framemd5 -auto_conversion_filters -fflags +bitexact -flags +bitexact -f lavfi -i "sine=3000:d=10" -f lavfi -i "sine=1000:d=1" -i $(TARGET_PATH)/tests/data/audio_shorter_than_video.nut -filter_complex "[0:a:0][1:a:0]amix=inputs=2[audio]" -map 2:v:0 -map "[audio]" -fflags +bitexact -flags +bitexact -c:v copy -c:a ac3_fixed -shortest
fate-copy-shortest2: CMD = framemd5 -auto_conversion_filters -fflags +bitexact -flags +bitexact -f lavfi -i "sine=3000:d=10" -i $(TARGET_PATH)/tests/data/audio_shorter_than_video.nut -filter_complex "[0:a:0][1:a:0]amix=inputs=2[audio]" -map 1:v:0 -map "[audio]" -fflags +bitexact -flags +bitexact -c:v copy -c:a ac3_fixed -shortest

fate-streamcopy: $(FATE_STREAMCOPY-yes)
FATE_SAMPLES_FFMPEG-yes += $(FATE_STREAMCOPY-yes)

FATE_SAMPLES_FFMPEG-$(call TRANSCODE, RAWVIDEO, MATROSKA, MOV_DEMUXER QTRLE_DECODER) += fate-rgb24-mkv
fate-rgb24-mkv: CMD = transcode "mov" $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov\
                      matroska "-c:v rawvideo -threads 1 -pix_fmt rgb24 -allow_raw_vfw 1 -frames:v 1"

FATE_SAMPLES_FFMPEG-$(call REMUX, MOV, AAC_DEMUXER AAC_DECODER AAC_PARSER AAC_ADTSTOASC_BSF) += fate-adtstoasc_ticket3715
fate-adtstoasc_ticket3715: CMD = transcode "aac" $(TARGET_SAMPLES)/aac/foo.aac\
                      mov "-c copy -bsf:a aac_adtstoasc" "-codec copy"

FATE_SAMPLES_FFMPEG-$(call REMUX, H264, MOV_DEMUXER H264_MP4TOANNEXB_BSF H264_PARSER H264_DECODER EXTRACT_EXTRADATA_BSF) += fate-h264_mp4toannexb_ticket2991
fate-h264_mp4toannexb_ticket2991: CMD = transcode "mp4" $(TARGET_SAMPLES)/h264/wwwq_cut.mp4\
                                  h264 "-c:v copy -bsf:v h264_mp4toannexb" "-codec copy"

FATE_SAMPLES_FFMPEG-$(call TRANSCODE, MPEG4 MPEG2VIDEO, AVI, MPEGPS_DEMUXER MPEGVIDEO_DEMUXER MPEGVIDEO_PARSER EXTRACT_EXTRADATA_BSF REMOVE_EXTRADATA_BSF) += fate-ffmpeg-bsf-remove-k fate-ffmpeg-bsf-remove-r fate-ffmpeg-bsf-remove-e
fate-ffmpeg-bsf-remove-k: CMD = transcode "mpeg" $(TARGET_SAMPLES)/mpeg2/matrixbench_mpeg2.lq1.mpg\
                          avi "-bsf:v remove_extra=k" "-codec copy"
fate-ffmpeg-bsf-remove-r: CMD = transcode "mpeg" $(TARGET_SAMPLES)/mpeg2/matrixbench_mpeg2.lq1.mpg\
                          avi "-bsf:v remove_extra=keyframe" "-codec copy"
fate-ffmpeg-bsf-remove-e: CMD = transcode "mpeg" $(TARGET_SAMPLES)/mpeg2/matrixbench_mpeg2.lq1.mpg\
                          avi "-bsf:v remove_extra=e" "-codec copy"

# A missing DTS must not hide a one-sample gap between audio packets, also
# when a decoder with frame threads is drained.
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, FLAC, FLAC, SETTS_BSF) += fate-ffmpeg-audio-pts-gap
fate-ffmpeg-audio-pts-gap: CMD = threads=4 thread_type=frame framecrc -bsf:a "setts=pts=PTS+N:dts=NOPTS" -i $(TARGET_SAMPLES)/filter/out-of-phase-1000hz.flac

FATE_SAMPLES_FFMPEG-$(call DEMMUX, APNG, FRAMECRC, SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-setts-bsf
fate-ffmpeg-setts-bsf: CMD = framecrc -i $(TARGET_SAMPLES)/apng/clock.png -c:v copy -bsf:v "setts=duration=if(eq(NEXT_PTS\,NOPTS)\,PREV_OUTDURATION\,(NEXT_PTS-PTS)/2):ts=PTS/2" -fflags +bitexact

FATE_SAMPLES_FFMPEG-$(call DEMMUX, AAC, FRAMECRC, AAC_PARSER TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-pts fate-ffmpeg-trim-bsf-dts fate-ffmpeg-trim-bsf-pkt fate-ffmpeg-trim-bsf-dts-pts fate-ffmpeg-trim-bsf-pts-dts fate-ffmpeg-trim-bsf-pts-duration fate-ffmpeg-trim-bsf-dts-duration fate-ffmpeg-trim-bsf-samples fate-ffmpeg-trim-bsf-msec fate-ffmpeg-trim-bsf-rel fate-ffmpeg-trim-bsf-duration-zero fate-ffmpeg-trim-bsf-pkt-rel fate-ffmpeg-trim-bsf-untrimmed
fate-ffmpeg-trim-bsf-pts: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=1806336:end=18063360
fate-ffmpeg-trim-bsf-dts: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=3612672:start_type=dts:end=10838016:end_type=dts
fate-ffmpeg-trim-bsf-dts-pts: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=3612672:start_type=dts:end=18063360
fate-ffmpeg-trim-bsf-pts-dts: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=1806336:end=10838016:end_type=dts
fate-ffmpeg-trim-bsf-pts-duration: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=1806336:end=1000:end_type=dur_ts
fate-ffmpeg-trim-bsf-dts-duration: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=3612672:start_type=dts:end=1000:end_type=dur_ts
fate-ffmpeg-trim-bsf-pkt: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=5:start_type=pkt_index:end=15:end_type=pkt_index
fate-ffmpeg-trim-bsf-samples: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=903168:end=17160192
fate-ffmpeg-trim-bsf-msec: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=1000:start_type=msec_pt:end=5000:end_type=dur_t_msec
fate-ffmpeg-trim-bsf-rel: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=1806336:start_rel=1:end=1000:end_type=dur_ts
fate-ffmpeg-trim-bsf-duration-zero: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=1806336:end=0:end_type=dur_ts
fate-ffmpeg-trim-bsf-pkt-rel: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=1806336:end=5:end_type=pkt_index:end_rel=1
fate-ffmpeg-trim-bsf-untrimmed: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=903168:end=17160192:trim_packets=0

# Both trims land on the same 1024 sample packet, 256 off each end. The composed
# skip leaves a 512 sample frame.
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, AAC, AAC, AAC_PARSER TRIM_BSF ARESAMPLE_FILTER) += fate-ffmpeg-trim-bsf-skip-samples
fate-ffmpeg-trim-bsf-skip-samples: CMD = framecrc -bsf:a trim=start=2257920,trim=end=3161088 -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a pcm_s16le -af aresample

# Both bounds fall in a presentation gap the first packet's duration is stretched
# over, where only the decoded sample count places them.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, AAC, FRAMECRC, AAC_PARSER TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-gap-end fate-ffmpeg-trim-bsf-gap-start
fate-ffmpeg-trim-bsf-gap-end: CMD = framecrc -copyts -bsf:a "setts=duration=if(eq(N\,0)\,18063360\,DURATION):pts=PTS+if(gte(N\,1)\,16257024\,0),trim=end=9031680" -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy
fate-ffmpeg-trim-bsf-gap-start: CMD = framecrc -copyts -bsf:a "setts=duration=if(eq(N\,0)\,18063360\,DURATION):pts=PTS+if(gte(N\,1)\,16257024\,0),trim=start=9031680" -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -frames:a 1

# The same gap where the size gives no sample count, so no bound falls inside the
# packet and it is judged whole.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, OGG, FRAMECRC, TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-opus-gap-end fate-ffmpeg-trim-bsf-opus-gap-start
fate-ffmpeg-trim-bsf-opus-gap-end: CMD = framecrc -copyts -bsf:a "setts=duration=if(eq(N\,0)\,10000\,DURATION):pts=PTS+if(gte(N\,1)\,9040\,0),trim=end=9188" -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -c:a copy
fate-ffmpeg-trim-bsf-opus-gap-start: CMD = framecrc -copyts -bsf:a "setts=duration=if(eq(N\,0)\,10000\,DURATION):pts=PTS+if(gte(N\,1)\,9040\,0),trim=start=9188" -i $(TARGET_SAMPLES)/audiomatch/tones_opus_48000_stereo.opus -c:a copy -frames:a 2

# The 2112 sample priming spans three packets, so a trim from 512 stays inside
# it and carries the 1088 samples left over to the second packet.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-priming
fate-ffmpeg-trim-bsf-priming: CMD = framecrc -copyts -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a trim=start=512

# Same priming with the durations erased. The codec frame size still leaves the
# packet at 1024, carrying 1088 samples of priming rather than the whole 2112.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-priming-nodur
fate-ffmpeg-trim-bsf-priming-nodur: CMD = framecrc -copyts -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a setts=duration=0,trim=start=1:start_type=pkt_index -frames:a 3

# The skip counts decoded samples, so a gap opened after the dropped packet
# leaves the same 1088.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-priming-gap
fate-ffmpeg-trim-bsf-priming-gap: CMD = framecrc -copyts -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a "setts=pts=PTS+if(gte(N\,1)\,10000\,0),trim=start=1:start_type=pkt_index" -frames:a 2

# Nor does the packet the skip lands on need a timestamp at all.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-priming-nopts
fate-ffmpeg-trim-bsf-priming-nopts: CMD = framecrc -copyts -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a "setts=pts=if(gte(N\,1)\,NOPTS\,PTS),trim=start=1:start_type=pkt_index" -frames:a 2

# The same gap with the duration stretched across it. A duration places the next
# packet and does not count this one's samples.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-priming-gap-duration
fate-ffmpeg-trim-bsf-priming-gap-duration: CMD = framecrc -copyts -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a "setts=duration=if(eq(N\,0)\,11024\,DURATION):pts=PTS+if(gte(N\,1)\,10000\,0),trim=start=1:start_type=pkt_index" -frames:a 1

# The end is measured from the first sample the stream contributes, which the
# priming pushes to 4160, leaving the last packet a 960 sample tail skip.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-priming-duration
fate-ffmpeg-trim-bsf-priming-duration: CMD = framecrc -copyts -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a trim=start=512:end=2048:end_type=dur_ts

# Untouched mode has no sample space, so a dropped packet takes its skip along.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-priming-untrimmed
fate-ffmpeg-trim-bsf-priming-untrimmed: CMD = framecrc -copyts -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a trim=start=1:start_type=pkt_index:trim_packets=0 -frames:a 3

FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, SIDE_DATA_BSF PIPE_PROTOCOL) += fate-ffmpeg-side-data-bsf-remove
fate-ffmpeg-side-data-bsf-remove: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a side_data=remove=skip_samples -frames:a 2

# Only the first and the last packets carry skip samples: the priming and the
# padding.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, SIDE_DATA_BSF PIPE_PROTOCOL) += fate-ffmpeg-side-data-bsf-select
fate-ffmpeg-side-data-bsf-select: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a side_data=select=skip_samples -frames:a 2

FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, SIDE_DATA_BSF PIPE_PROTOCOL) += fate-ffmpeg-side-data-bsf-select-none
fate-ffmpeg-side-data-bsf-select-none: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.m4a -c:a copy -bsf:a side_data=select=palette -frames:a 2

# The display matrix is stream side data, which ffprobe shows on the output.
# Removing another type keeps it.
FATE_SAMPLES_FFMPEG_FFPROBE-$(call REMUX, MOV, SIDE_DATA_BSF) += fate-ffmpeg-side-data-bsf-keep-stream
fate-ffmpeg-side-data-bsf-keep-stream: CMD = transcode mov $(TARGET_SAMPLES)/filter/sample-in-issue-505.mov mov "-c copy -an -t 0.5 -bsf:v side_data=remove=palette" "-c copy" "-select_streams v -show_entries stream_side_data_list"

FATE_SAMPLES_FFMPEG_FFPROBE-$(call REMUX, MOV, SIDE_DATA_BSF) += fate-ffmpeg-side-data-bsf-remove-stream
fate-ffmpeg-side-data-bsf-remove-stream: CMD = transcode mov $(TARGET_SAMPLES)/filter/sample-in-issue-505.mov mov "-c copy -an -t 0.5 -bsf:v side_data=remove=displaymatrix" "-c copy" "-select_streams v -show_entries stream_side_data_list"

# The composed skips cover 800 + 300 of the 1024 samples, leaving nothing.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, AAC, FRAMECRC, AAC_PARSER TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-skip-samples-empty
fate-ffmpeg-trim-bsf-skip-samples-empty: CMD = framecrc -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts -c:a copy -bsf:a trim=start=3217536,trim=end=3083472

FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-pts fate-ffmpeg-trim-bsf-video-dts fate-ffmpeg-trim-bsf-video-dts-pts fate-ffmpeg-trim-bsf-video-pts-dts fate-ffmpeg-trim-bsf-video-dts-duration fate-ffmpeg-trim-bsf-video-pts-duration fate-ffmpeg-trim-bsf-video-pkt fate-ffmpeg-trim-bsf-video-samples fate-ffmpeg-trim-bsf-video-untrimmed
fate-ffmpeg-trim-bsf-video-pts: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v trim=start=60:end=600
fate-ffmpeg-trim-bsf-video-dts: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v trim=start=120:start_type=dts:end=360:end_type=dts
fate-ffmpeg-trim-bsf-video-dts-pts: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v trim=start=120:start_type=dts:end=600
fate-ffmpeg-trim-bsf-video-pts-dts: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v trim=start=60:end=360:end_type=dts
fate-ffmpeg-trim-bsf-video-dts-duration: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v trim=start=120:start_type=dts:end=100:end_type=dur_ts
fate-ffmpeg-trim-bsf-video-pts-duration: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v trim=start=60:end=100:end_type=dur_ts
fate-ffmpeg-trim-bsf-video-pkt: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v trim=start=5:start_type=pkt_index:end=15:end_type=pkt_index
fate-ffmpeg-trim-bsf-video-samples: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v trim=start=30:end=150
fate-ffmpeg-trim-bsf-video-untrimmed: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v trim=start=30:end=150:trim_packets=0

# A pts past the end with a dts before it drops its packet without ending the
# stream, and three in-range packets follow.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-reordered
fate-ffmpeg-trim-bsf-video-reordered: CMD = framecrc -i $(TARGET_SAMPLES)/h264/h264_3bf_nopyramid_nobsrestriction.mp4 -map 0:v:0 -c:v copy -bsf:v trim=end=1600

# The held packets carry the discard flag. B-frames placed before the bound after
# it was crossed are held the same way.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-preroll fate-ffmpeg-trim-bsf-video-preroll-overflow
fate-ffmpeg-trim-bsf-video-preroll: CMD = framecrc -i $(TARGET_SAMPLES)/h264/h264_3bf_nopyramid_nobsrestriction.mp4 -map 0:v:0 -c:v copy -bsf:v trim=start=4096:preroll=1

# A group that does not fit is dropped whole, leaving the output the one an
# unset preroll gives.
fate-ffmpeg-trim-bsf-video-preroll-overflow: CMD = framecrc -i $(TARGET_SAMPLES)/h264/h264_3bf_nopyramid_nobsrestriction.mp4 -map 0:v:0 -c:v copy -bsf:v trim=start=4096:preroll=1:preroll_size=3

# Decoding the held packets leaves the frames in range as the untrimmed stream
# decodes them.
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MOV, H264, TRIM_BSF) += fate-ffmpeg-trim-bsf-video-preroll-decoded
fate-ffmpeg-trim-bsf-video-preroll-decoded: CMD = framecrc -bsf:v trim=start=4096:preroll=1 -i $(TARGET_SAMPLES)/h264/h264_3bf_nopyramid_nobsrestriction.mp4 -map 0:v:0

# Only the group the bound falls in is held, the keyframe at packet 11 starting
# the window over.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MPEGPS, FRAMECRC, MPEG2VIDEO_DECODER MPEGVIDEO_DEMUXER MPEGVIDEO_PARSER EXTRACT_EXTRADATA_BSF TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-preroll-keyframe fate-ffmpeg-trim-bsf-video-preroll-on-keyframe
fate-ffmpeg-trim-bsf-video-preroll-keyframe: CMD = framecrc -i $(TARGET_SAMPLES)/mpeg2/matrixbench_mpeg2.lq1.mpg -map 0:v:0 -c:v copy -bsf:v trim=start=15:start_type=pkt_index:preroll=1
fate-ffmpeg-trim-bsf-video-preroll-on-keyframe: CMD = framecrc -i $(TARGET_SAMPLES)/mpeg2/matrixbench_mpeg2.lq1.mpg -map 0:v:0 -c:v copy -bsf:v trim=start=11:start_type=pkt_index:preroll=1

# Input bsfs are flushed between loops, so each pass drops its own first packet.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-flush fate-ffmpeg-trim-bsf-video-flush-rel
fate-ffmpeg-trim-bsf-video-flush: CMD = framecrc -stream_loop 1 -bsf:v trim=start=1:start_type=pkt_index -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy
fate-ffmpeg-trim-bsf-video-flush-rel: CMD = framecrc -stream_loop 1 -bsf:v trim=start=120:start_rel=1 -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy

FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-mixed-axes fate-ffmpeg-trim-bsf-video-mixed-axes-empty
fate-ffmpeg-trim-bsf-video-mixed-axes: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v setts=pts=PTS+100,trim=start=10:start_type=dts:end=140:end_type=pts
fate-ffmpeg-trim-bsf-video-mixed-axes-empty: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v setts=pts=PTS+100,trim=start=30:start_type=dts:end=120:end_type=pts

# The first packet has no pts to be placed by, so both bounds are measured from
# the second one.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-nopts-duration fate-ffmpeg-trim-bsf-video-nopts-rel fate-ffmpeg-trim-bsf-video-nopts-empty
fate-ffmpeg-trim-bsf-video-nopts-duration: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v "setts=pts=if(eq(N\,0)\,NOPTS\,PTS),trim=end=100:end_type=dur_ts"
fate-ffmpeg-trim-bsf-video-nopts-rel: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v "setts=pts=if(eq(N\,0)\,NOPTS\,PTS),trim=start=120:start_rel=1:end=600"
fate-ffmpeg-trim-bsf-video-nopts-empty: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v "setts=pts=NOPTS,trim=end=100:end_type=dur_ts"

# The dts start falls inside the first packet, and the duration runs from the
# presentation time it is trimmed to.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-partial-dts-duration
fate-ffmpeg-trim-bsf-video-partial-dts-duration: CMD = framecrc -i $(TARGET_SAMPLES)/qtrle/aletrek-rle.mov -map 0:v:0 -c:v copy -bsf:v setts=pts=PTS+100,trim=start=30:start_type=dts:end=100:end_type=dur_ts

# Without a dts, nothing proves a later pts cannot come back into range, so an
# out of range pts only drops its packet.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF SETTS_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-reordered-nodts
fate-ffmpeg-trim-bsf-video-reordered-nodts: CMD = framecrc -i $(TARGET_SAMPLES)/h264/h264_3bf_nopyramid_nobsrestriction.mp4 -map 0:v:0 -c:v copy -bsf:v "setts=pts=PTS:dts=NOPTS,trim=end=1600"

# A relative packet count is measured on the exported packets, so a packet the
# pts start drops does not count against it.
FATE_SAMPLES_FFMPEG-$(call DEMMUX, MOV, FRAMECRC, TRIM_BSF PIPE_PROTOCOL) += fate-ffmpeg-trim-bsf-video-reordered-count
fate-ffmpeg-trim-bsf-video-reordered-count: CMD = framecrc -i $(TARGET_SAMPLES)/h264/h264_3bf_nopyramid_nobsrestriction.mp4 -map 0:v:0 -c:v copy -bsf:v trim=start=1100:end=3:end_type=pkt_index:end_rel=1

FATE_TIME_BASE-$(call PARSERDEMDEC, MPEGVIDEO, MPEGPS, MPEG2VIDEO, MPEGVIDEO_DEMUXER MXF_MUXER) += fate-time_base
fate-time_base: CMD = md5 -i $(TARGET_SAMPLES)/mpeg2/dvd_single_frame.vob -an -sn -c:v copy -r 25 -fflags +bitexact -f mxf

FATE_SAMPLES_FFMPEG-yes += $(FATE_TIME_BASE-yes)

# test -r used as an input option
fate-ffmpeg-input-r: CMD = framecrc -r 27 -idct simple -bitexact -i $(TARGET_SAMPLES)/mpeg2/sony-ct3.bs
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MPEGVIDEO, MPEG2VIDEO) += fate-ffmpeg-input-r

# file with completely undecodable TTA audio stream
# by default should exit with error code 69
fate-ffmpeg-error-rate-fail: CMD = ffmpeg -i $(TARGET_SAMPLES)/mkv/h264_tta_undecodable.mkv -c:v copy -f null -; test $$? -eq 69
fate-ffmpeg-error-rate-pass: CMD = ffmpeg -i $(TARGET_SAMPLES)/mkv/h264_tta_undecodable.mkv -c:v copy -f null - -max_error_rate 1
FATE_SAMPLES_FFMPEG-$(call ENCDEC, PCM_S16LE TTA, NULL MATROSKA) += fate-ffmpeg-error-rate-fail fate-ffmpeg-error-rate-pass

fate-ffmpeg-no-overwrite: CMP = null
fate-ffmpeg-no-overwrite: CMD = out=tests/data/fate/no-overwrite.wav; touch $$out; ffmpeg -f lavfi -i anullsrc -t 0.01 -c:a pcm_u8 -f wav -n $$out; ret=$$?; rm -f $$out; test $$ret -ne 0
FATE_FFMPEG-$(call ALLYES, LAVFI_INDEV ANULLSRC_FILTER PCM_U8_DECODER PCM_U8_ENCODER WAV_MUXER FILE_PROTOCOL) += fate-ffmpeg-no-overwrite

# all encoder-* tags must be removed from the output
fate-ffmpeg-strip-encoder-tags: CMD = ffmetadata -f lavfi -i anullsrc -t 0.1 \
    -metadata encoder-a=1 -metadata title=x -metadata encoder-b=2 -metadata encoder-c=3
FATE_FFMPEG-$(call ALLYES, LAVFI_INDEV ANULLSRC_FILTER FFMETADATA_MUXER PIPE_PROTOCOL) += fate-ffmpeg-strip-encoder-tags

# test input -bsf
# use -stream_loop, because it tests flushing bsfs
fate-ffmpeg-bsf-input: CMD = framecrc -stream_loop 2 -bsf setts=PTS*2 -i $(TARGET_SAMPLES)/hevc/extradata-reload-multi-stsd.mov -c copy
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MOV, HEVC, SETTS_BSF) += fate-ffmpeg-bsf-input

# Test behaviour when a complex filtergraph returns EOF on one of its inputs,
# but other inputs are still active.
# cf. #10803
fate-ffmpeg-filter-in-eof: tests/data/vsynth1.yuv
fate-ffmpeg-filter-in-eof: CMD = framecrc                                                  \
    -f rawvideo -s 352x288 -pix_fmt yuv420p -t 1 -i $(TARGET_PATH)/tests/data/vsynth1.yuv  \
    -f rawvideo -s 352x288 -pix_fmt yuv420p -t 1 -i $(TARGET_PATH)/tests/data/vsynth1.yuv  \
    -filter_complex "[0][1]concat" -c:v rawvideo
FATE_FFMPEG-$(call FRAMECRC, RAWVIDEO, RAWVIDEO, CONCAT_FILTER) += fate-ffmpeg-filter-in-eof

# Test that the CLI does not deadlock when a filtergraph closes one of its
# looped inputs (here via trim returning EOF) while other inputs are still
# active; the closed input must no longer be chosen for receiving frames.
# cf. #25548
fate-ffmpeg-filter-closed-input: tests/data/vsynth1.yuv
fate-ffmpeg-filter-closed-input: CMD = framecrc -auto_conversion_filters -filter_complex_threads 1 \
    -stream_loop -1 -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
    -stream_loop -1 -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
    -stream_loop -1 -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
    -stream_loop -1 -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
    -filter_complex "[2:v][1:v]scale2ref=w=iw:h=ih[m][s1];[3:v][s1]scale2ref=w=iw:h=ih[f][s2];[f][m]alphamerge[k];[s2]vflip[bg];[bg][k]overlay=format=yuv420,null,null,null,null,null,null,null,null,trim=duration=1.64,setpts=PTS-STARTPTS[l];[0:v][l]overlay=format=yuv420:eof_action=pass[v]" \
    -map "[v]" -t 3 -c:v rawvideo
FATE_FFMPEG-$(call FRAMECRC, RAWVIDEO, RAWVIDEO, SCALE_FILTER SCALE2REF_FILTER \
    ALPHAMERGE_FILTER VFLIP_FILTER OVERLAY_FILTER NULL_FILTER TRIM_FILTER      \
    SETPTS_FILTER) += fate-ffmpeg-filter-closed-input

# Test termination on streamcopy with -t as an output option.
fate-ffmpeg-streamcopy-t: tests/data/vsynth1.yuv
fate-ffmpeg-streamcopy-t: CMP = null
fate-ffmpeg-streamcopy-t: CMD = ffmpeg                                                                \
    -stream_loop -1 -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv  \
    -c copy -f null -t 1 -
FATE_FFMPEG-$(call REMUX, RAWVIDEO, NULL_MUXER) += fate-ffmpeg-streamcopy-t

fate-ffmpeg-negative-t: tests/data/vsynth1.yuv
fate-ffmpeg-negative-t: CMP = null
fate-ffmpeg-negative-t: CMD = ffmpeg                                                               \
    -stream_loop -1 -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
    -c copy -f null -t -1 -; test $$? -ne 0
FATE_FFMPEG-$(call REMUX, RAWVIDEO, NULL_MUXER) += fate-ffmpeg-negative-t

fate-ffmpeg-negative-input-t: tests/data/vsynth1.yuv
fate-ffmpeg-negative-input-t: CMP = null
fate-ffmpeg-negative-input-t: CMD = ffmpeg                                                        \
    -stream_loop -1 -f rawvideo -s 352x288 -pix_fmt yuv420p -t -1 -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
    -c copy -f null -; test $$? -ne 0
FATE_FFMPEG-$(call REMUX, RAWVIDEO, NULL_MUXER) += fate-ffmpeg-negative-input-t

# Test loopback decoding and passing the output to a complex graph.
fate-ffmpeg-loopback-decoding: tests/data/vsynth1.yuv
fate-ffmpeg-loopback-decoding: CMD = transcode \
    "rawvideo -s 352x288 -pix_fmt yuv420p" $(TARGET_PATH)/tests/data/vsynth1.yuv nut \
    "-map 0:v:0 -c:v mpeg2video -f null - -flags +bitexact -idct simple -threads $$threads -dec 0:0 -filter_complex '[0:v][dec:0]hstack[stack]' -map '[stack]' -c:v ffv1" ""
FATE_FFMPEG-$(call ENCDEC2, MPEG2VIDEO, FFV1, NUT, HSTACK_FILTER PIPE_PROTOCOL FRAMECRC_MUXER) += fate-ffmpeg-loopback-decoding

# Test sequence end with a partial B-frame chain and with queued B-frames.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, TESTSRC2_FILTER FILE_PROTOCOL) += fate-mpeg2-seq-end-short fate-mpeg2-seq-end-bframes
fate-mpeg2-seq-end-short: CMD = md5 -filter_complex testsrc2=s=64x64:r=25:d=0.08 -c:v mpeg2video -flags +bitexact -dct fastint -q:v 2 -bf 2 -seq_end 1 -f mpeg2video
fate-mpeg2-seq-end-bframes: CMD = md5 -filter_complex testsrc2=s=64x64:r=25:d=0.12 -c:v mpeg2video -flags +bitexact -dct fastint -q:v 2 -bf 1 -seq_end 1 -f mpeg2video

FATE_FFMPEG-$(call ENCMUX, MJPEG, MJPEG, TESTSRC2_FILTER FORMAT_FILTER FILE_PROTOCOL) += fate-mjpeg-vbv-qmax
fate-mjpeg-vbv-qmax: CMD = md5 -filter_complex testsrc2=s=352x288:r=25,format=yuvj420p -frames:v 1 -c:v mjpeg -threads 1 -dct int -flags +bitexact -q:v 32 -qmin 35 -qmax 69 -maxrate 300k -bufsize 37k -f mjpeg

# Linear quantization derives automatic picture lambda limits from qmin and qmax.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, NULL, TESTSRC2_FILTER) += fate-mpeg2-linear-lambda-limits
fate-mpeg2-linear-lambda-limits: CMP = grep
fate-mpeg2-linear-lambda-limits: REF = I qp:118<[^<]*<354 0
fate-mpeg2-linear-lambda-limits: CMD = ffmpeg -loglevel debug -debug rc -filter_complex testsrc2=s=64x64:r=25 -frames:v 1 -c:v mpeg2video -qmin 1 -qmax 3 -i_qfactor 1 -i_qoffset 0 -b:v 200k -threads 1 -f null -

FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, TESTSRC2_FILTER FILE_PROTOCOL) += fate-mpeg2-linear-qmax
fate-mpeg2-linear-qmax: CMD = md5 -filter_complex testsrc2=s=352x288:r=25 -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -i_qfactor -1 -i_qoffset 0 -b:v 1000 -rc_eq 0 -qmax 64 -qdiff 100 -threads 1 -f mpeg2video

# Lifting qmax can fit the buffer without raising lambda at lmax.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, TESTSRC2_FILTER FILE_PROTOCOL) += fate-mpeg2-nonlinear-vbv
fate-mpeg2-nonlinear-vbv: CMD = md5 -filter_complex testsrc2=s=352x288:r=25 -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -q:v 56 -qmin 1 -qmax 2 -maxrate 300k -bufsize 50k -non_linear_quant 1 -threads 1 -f mpeg2video

# The first coarser nonlinear code satisfies VBV on a fractional initial quality.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, TESTSRC2_FILTER FILE_PROTOCOL) += fate-mpeg2-nonlinear-vbv-adjacent
fate-mpeg2-nonlinear-vbv-adjacent: CMD = md5 -filter_complex testsrc2=s=352x288:r=25 -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -q:v 0.72 -qmin 1 -qmax 28 -maxrate 300k -bufsize 300k -non_linear_quant 1 -threads 1 -f mpeg2video

FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, TESTSRC2_FILTER FILE_PROTOCOL) += fate-mpeg2-nonlinear-vbv-lmax
fate-mpeg2-nonlinear-vbv-lmax: CMD = md5 -filter_complex testsrc2=s=352x288:r=25 -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -q:v 1 -qmin 28 -qmax 28 -lmin 0 -lmax 120 -maxrate 300k -bufsize 37000 -non_linear_quant 1 -threads 1 -f mpeg2video

# A large retry limit must not wrap the squared lambda used by trellis.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, FRAMECRC, TESTSRC2_FILTER PIPE_PROTOCOL) += fate-mpeg2-nonlinear-vbv-large-lmax
fate-mpeg2-nonlinear-vbv-large-lmax: CMD = framecrc -filter_complex testsrc2=s=352x288:r=25 -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -threads 1 -q:v 32 -qmin 1 -qmax 28 -non_linear_quant 1 -trellis 2 -maxrate 300k -bufsize 12k -lmax 65536

# Let the initial packet fit, so a retry cannot hide an unclipped input lambda.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, FRAMECRC, TESTSRC2_FILTER PIPE_PROTOCOL) += fate-mpeg2-nonlinear-vbv-input-quality
fate-mpeg2-nonlinear-vbv-input-quality: CMD = framecrc -filter_complex testsrc2=s=352x288:r=25 -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -threads 1 -q:v 555.39 -qmin 1 -qmax 28 -non_linear_quant 1 -trellis 2 -maxrate 300k -bufsize 50k -lmax 65536

FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, COLOR_FILTER FORMAT_FILTER GEQ_FILTER FILE_PROTOCOL) += fate-mpeg2-nonlinear-vbv-bframe
fate-mpeg2-nonlinear-vbv-bframe: CMD = md5 -filter_complex_threads 1 -filter_complex "color=s=176x144:r=25,format=yuv420p,geq=lum=random(0)*255:cb=128:cr=128" -frames:v 3 -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -bf 1 -b:v 100k -qmin 1 -qmax 28 -maxrate 400k -bufsize 20000 -non_linear_quant 1 -trellis 2 -threads 1 -f mpeg2video

# A bright last macroblock reaches the limit before the others.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, FRAMECRC, TESTSRC2_FILTER DRAWBOX_FILTER PIPE_PROTOCOL) += fate-mpeg2-nonlinear-vbv-adaptive
fate-mpeg2-nonlinear-vbv-adaptive: CMD = framecrc -filter_complex testsrc2=s=352x288:r=25,drawbox=x=336:y=272:w=16:h=16:color=white:t=fill -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -b:v 200k -lumi_mask 5 -i_qfactor 1 -i_qoffset 0 -qmin 1 -qmax 28 -maxrate 300k -bufsize 50000 -non_linear_quant 1 -threads 1

FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, NULL, TESTSRC2_FILTER) += fate-mpeg2-nonlinear-vbv-no-change fate-mpeg2-nonlinear-vbv-next-code
fate-mpeg2-nonlinear-vbv-no-change fate-mpeg2-nonlinear-vbv-next-code: CMP = oneline
fate-mpeg2-nonlinear-vbv-no-change: REF = 0
fate-mpeg2-nonlinear-vbv-no-change: VBV_OPTS = -lmin 0 -lmax 1000 -bufsize 12k
fate-mpeg2-nonlinear-vbv-next-code: REF = 1
fate-mpeg2-nonlinear-vbv-next-code: VBV_OPTS = -bufsize 37000
fate-mpeg2-nonlinear-vbv-no-change fate-mpeg2-nonlinear-vbv-next-code: CMD = log=$$(ffmpeg -loglevel repeat+verbose -filter_complex testsrc2=s=352x288:r=25 -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -threads 1 -non_linear_quant 1 -lumi_mask 0.1 -qmin 28 -qmax 28 -mblmin 118 -mblmax 118 -i_qfactor 1 -i_qoffset 0 -maxrate 300k $(VBV_OPTS) -f null - 2>&1) && printf "%s\n" "$$log" | awk "/reencoding frame due to VBV/ { n++ } END { print n+0 }"

# Frame skipping uses the lambda left by the preceding picture, even at the same code.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, TESTSRC2_FILTER LOOP_FILTER SETPTS_FILTER FILE_PROTOCOL) += fate-mpeg2-nonlinear-vbv-skip-factor
fate-mpeg2-nonlinear-vbv-skip-factor: CMD = md5 -filter_complex testsrc2=s=352x288:r=25:d=0.04,loop=loop=3:size=1,setpts=N/25/TB \
    -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -threads 1 -g 1 -skip_factor 500 -non_linear_quant 1 \
    -lumi_mask 0.1 -qmin 28 -qmax 28 -mblmin 118 -mblmax 118 -i_qfactor 1 -i_qoffset 0 \
    -maxrate 300k -lmin 0 -lmax 1000 -bufsize 38k -f mpeg2video

# Releasing qmax preserves picture lambda in Quality Stats.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, FRAMECRC, TESTSRC2_FILTER PIPE_PROTOCOL) += fate-mpeg2-nonlinear-adaptive-vbv
fate-mpeg2-nonlinear-adaptive-vbv: CMD = framecrc -filter_complex testsrc2=s=352x288:r=25 -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -b:v 200k -lumi_mask 0.1 -qmin 1 -qmax 2 -maxrate 300k -bufsize 250k -non_linear_quant 1 -threads 1

FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, TESTSRC2_FILTER FILE_PROTOCOL) += fate-mpeg2-nonlinear-vbv-qp-rd
fate-mpeg2-nonlinear-vbv-qp-rd: CMD = md5 -filter_complex testsrc2=s=352x288:r=25 -frames:v 1 -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -threads 1 -b:v 200k -mbd rd -mpv_flags +qp_rd -i_qfactor 1 -i_qoffset 0 -qmin 1 -qmax 2 -non_linear_quant 1 -lmin 2500 -lmax 2500 -maxrate 300k -bufsize 50k -f mpeg2video

# Large RD scores must not overflow.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, COLOR_FILTER FORMAT_FILTER GEQ_FILTER FILE_PROTOCOL) += fate-mpeg2-rd-score-overflow
fate-mpeg2-rd-score-overflow: CMD = md5 -filter_complex "color=s=64x64:r=25:d=0.08,format=yuv422p,geq=lum=if(eq(N\,0)\,16\,195+40*mod(X+Y\,2)):cb=if(eq(N\,0)\,16\,200+40*mod(X+Y\,2)):cr=if(eq(N\,0)\,16\,200+40*mod(X+Y\,2))" -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -q:v 25 -qmin 25 -qmax 28 -g 12 -bf 0 -sc_threshold 1000000000 -mbd rd -intra_penalty 1 -mpv_flags +qp_rd+skip_rd -threads 1 -f mpeg2video

# A large B-frame motion score must saturate each macroblock variance.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, NULL, COLOR_FILTER FORMAT_FILTER GEQ_FILTER) += fate-mpeg2-b-frame-variance
fate-mpeg2-b-frame-variance: CLEANFILES = tests/data/fate/mpeg2-b-frame-variance-0.log
fate-mpeg2-b-frame-variance: CMD = ffmpeg -filter_complex "color=s=32x32:r=25,format=yuv420p,geq=lum=if(eq(N\,1)\,175\,16):cb=128:cr=128" \
                                          -frames:v 3 -c:v mpeg2video -flags +bitexact -dct fastint -idct simple -threads 1 \
                                          -bf 1 -cmp sse -subcmp sse -mbcmp sse -sc_threshold 1000000000 \
                                          -pass 1 -passlogfile $(TARGET_PATH)/tests/data/fate/mpeg2-b-frame-variance -f null - && \
                                   sed -n "s/.*type:3 .*\(mc-var:[0-9]*\) .*/\1/p" tests/data/fate/mpeg2-b-frame-variance-0.log

# Account for the end code before calculating CBR stuffing and vbv_delay.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, COLOR_FILTER FILE_PROTOCOL) += fate-mpeg2-seq-end-cbr
fate-mpeg2-seq-end-cbr: CMD = md5 -filter_complex color=s=64x64:r=25:d=0.08 -c:v mpeg2video -flags +bitexact -dct fastint -b:v 90000 -minrate 90000 -maxrate 90000 -bufsize 65536 -rc_init_occupancy 65536 -seq_end 1 -f mpeg2video

# Skipping the last queued picture would leave no packet for the end code.
FATE_FFMPEG-$(call ENCMUX, MPEG2VIDEO, MPEG2VIDEO, COLOR_FILTER PIPE_PROTOCOL) += fate-mpeg2-seq-end-skip-threshold fate-mpeg2-seq-end-skip-factor
fate-mpeg2-seq-end-skip-threshold: SKIP_OPT = skip_threshold
fate-mpeg2-seq-end-skip-factor: SKIP_OPT = skip_factor
fate-mpeg2-seq-end-skip-threshold fate-mpeg2-seq-end-skip-factor: CMP = grep
fate-mpeg2-seq-end-skip-threshold fate-mpeg2-seq-end-skip-factor: REF = Sequence end code is not supported with frame skipping
fate-mpeg2-seq-end-skip-threshold fate-mpeg2-seq-end-skip-factor: CMD = ffmpeg -filter_complex color=s=64x64:r=25:d=0.08 -c:v mpeg2video -$(SKIP_OPT) 1 -seq_end 1 -f mpeg2video -; test $$? -ne 0

# test matching by stream disposition
fate-ffmpeg-spec-disposition: CMD = framecrc -i $(TARGET_SAMPLES)/mpegts/pmtchange.ts -map '0:disp:visual_impaired+descriptions:1' -c copy
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MPEGTS,,) += fate-ffmpeg-spec-disposition

# test heif image merging using internally defined filtegraphs
# picking the stream group if not mapping any specific stream
fate-ffmpeg-heif-merge: CMD = framecrc -i $(TARGET_SAMPLES)/heif-conformance/C007.heic
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER) += fate-ffmpeg-heif-merge

# mapping the stream group
fate-ffmpeg-heif-merge-mapped: CMD = framecrc -i $(TARGET_SAMPLES)/heif-conformance/C007.heic -map '[0:g:0]'
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER) += fate-ffmpeg-heif-merge-mapped

# binding the internal filtegraph with a caller defined filtergraph
fate-ffmpeg-heif-merge-filtergraph: CMD = framecrc -i $(TARGET_SAMPLES)/heif-conformance/C007.heic -filter_complex "sws_flags=+accurate_rnd+bitexact\;[0:g:0]scale=w=1280:h=720[out]" -map "[out]"
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER SCALE_FILTER) += fate-ffmpeg-heif-merge-filtergraph

# Exercise noise-shaping weights for all twelve 4:4:4 blocks.
FATE_FFMPEG-$(call ALLYES, TESTSRC2_FILTER FORMAT_FILTER NOISE_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER MJPEG_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-ffmpeg-mjpeg-444-qns
fate-ffmpeg-mjpeg-444-qns: CMD = framecrc -cpuflags 0 -f lavfi -i "testsrc2=s=32x32,format=yuvj444p,noise=alls=100:allf=t+u" -flags +bitexact -dct fastint -idct simple -threads 1 -c:v mjpeg -huffman default -q:v 3 -quantizer_noise_shaping 1 -frames:v 2

# alpha merging
fate-ffmpeg-heif-merge-alpha: CMD = framecrc -auto_conversion_filters -i $(TARGET_SAMPLES)/heif/alpha.heic
FATE_SAMPLES_FFMPEG-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER SCALE_FILTER) += fate-ffmpeg-heif-merge-alpha

# Quality Stats side data includes the encoder's reconstruction error.
# Use scalar reconstruction to keep rounding consistent across architectures.
FATE_FFMPEG-$(call ALLYES, TESTSRC2_FILTER FORMAT_FILTER NOISE_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER MJPEG_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-ffmpeg-mjpeg-444-psnr
fate-ffmpeg-mjpeg-444-psnr: CMD = framecrc -cpuflags 0 -f lavfi -i "testsrc2=s=128x120,format=yuvj444p,noise=alls=100:allf=t+u" -flags +bitexact+psnr -dct fastint -idct simple -threads 1 -c:v mjpeg -huffman default -q:v 3 -frames:v 1

# Cover restart intervals and partial MCU rows/columns with two slices.
FATE_FFMPEG-$(call ALLYES, TESTSRC2_FILTER FORMAT_FILTER NOISE_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER MJPEG_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-ffmpeg-mjpeg-422-slice fate-ffmpeg-mjpeg-444-slice
fate-ffmpeg-mjpeg-422-slice: PIXFMT = yuvj422p
fate-ffmpeg-mjpeg-444-slice: PIXFMT = yuvj444p
fate-ffmpeg-mjpeg-422-slice fate-ffmpeg-mjpeg-444-slice: CMD = framecrc -cpuflags 0 -f lavfi -i "testsrc2=s=34x50,format=$(PIXFMT),noise=alls=100:allf=t+u" -flags +bitexact -dct fastint -idct simple -threads 2 -thread_type slice -slices 2 -c:v mjpeg -huffman default -q:v 3 -frames:v 2

# Padding in an empty bottom pass must not affect denoising of the next frame.
FATE_FFMPEG-$(call ALLYES, TESTSRC2_FILTER FORMAT_FILTER NOISE_FILTER LAVFI_INDEV WRAPPED_AVFRAME_DECODER MJPEG_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-ffmpeg-mjpeg-empty-pass
fate-ffmpeg-mjpeg-empty-pass: CMD = framecrc -cpuflags 0 -f lavfi -i "testsrc2=s=352x120,format=yuvj422p,noise=alls=100:allf=t+u" -flags +bitexact -dct fastint -idct simple -threads 1 -c:v mjpeg -huffman default -q:v 6 -mbd rd -noise_reduction 2000 -frames:v 2

# Preserve an exclusive sub-microsecond cutoff after filtergraph reinit.
FATE_FFMPEG-$(call FILTERFRAMECRC, TESTSRC2 SCALE SETTB SETPTS TRIM, LAVFI_INDEV WRAPPED_AVFRAME_DECODER) += fate-ffmpeg-input-t-reinit
fate-ffmpeg-input-t-reinit: CMD = framecrc -copyts -t 0.2 -f lavfi -i "testsrc2=s=64x64:r=10:d=1,scale=eval=frame:w=if(lt(n\,1)\,64\,32):h=-2:flags=neighbor+bitexact,settb=1/1000000000,setpts=PTS+600" -sws_flags neighbor+bitexact -enc_time_base filter -fps_mode passthrough

# An auto-inserted resampler can change the sample rate before input trim.
FATE_FFMPEG-$(call FILTERFRAMECRC, SINE AFORMAT ARESAMPLE ATRIM, LAVFI_INDEV PCM_S16$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER) += fate-ffmpeg-input-t-reinit-aresample
fate-ffmpeg-input-t-reinit-aresample: CMD = framecrc -auto_conversion_filters -copyts -t 0.6 -f lavfi -i "sine=f=0:r=8000:d=1:samples_per_frame=800" -af aformat=sample_rates=16000 -reinit_opts:a "pts=200000|force_reinit=1"

FATE_FFMPEG-$(call TRANSCODE, MPEG2VIDEO, MPEG1SYSTEM MPEGPS, LAVFI_INDEV TESTSRC2_FILTER SCALE_FILTER) += fate-ffmpeg-reinit-opts
fate-ffmpeg-reinit-opts: CMD = transcode lavfi "testsrc2=s=128x128:r=25:d=2,format=yuv420p" mpeg "-c:v mpeg2video -g 50 -b:v 200k -reinit_opts:v pts=960000|b=400k" "-c:v copy"

# Do not drain unrequested filtergraph inputs while fps is duplicating across a gap.
FATE_FFMPEG-$(call FILTERFRAMECRC, TESTSRC2 SETPTS FPS SCALE FORMAT, LAVFI_INDEV WRAPPED_AVFRAME_DECODER) += fate-ffmpeg-fps-gap-buffered
fate-ffmpeg-fps-gap-buffered: CMD = framecrc -t 2 -f lavfi -i testsrc2=s=64x64:r=15 -r 4 -filter_buffered_frames:v 16 -vf "setpts=PTS+if(gte(N\,15)\,10/TB\,0),fps=4,scale=48:48:flags=neighbor+bitexact,format=yuv420p" -sws_flags neighbor+bitexact

FATE_FFMPEG-$(call FILTERFRAMECRC, TESTSRC2 COLOR SETPTS FPS SCALE FORMAT, LAVFI_INDEV WRAPPED_AVFRAME_DECODER) += fate-ffmpeg-fps-gap-choked
fate-ffmpeg-fps-gap-choked: CMD = framecrc -f lavfi -i testsrc2=s=64x64:r=15:d=2 -f lavfi -i color=s=16x16:r=2:d=2 -filter_buffered_frames:v 16 -filter_complex "[0:v]setpts=PTS+if(gte(N\,15)\,15/TB\,0),fps=2,scale=48:48:flags=neighbor+bitexact,format=yuv420p[v0]" -map "[v0]" -map 1:v -sws_flags neighbor+bitexact

FATE_FFMPEG-$(call FILTERFRAMECRC, TESTSRC2 SPLIT SETPTS FPS SCALE FORMAT, LAVFI_INDEV WRAPPED_AVFRAME_DECODER) += fate-ffmpeg-fps-gap-chained
fate-ffmpeg-fps-gap-chained: CMD = framecrc -f lavfi -i testsrc2=s=64x64:r=15:d=2 -filter_buffered_frames:v 16 -filter_complex "[0:v]split[a][b]" -filter_complex "[b]setpts=PTS+if(gte(N\,15)\,15/TB\,0),fps=2,scale=48:48:flags=neighbor+bitexact,format=yuv420p[v0]" -map "[a]" -map "[v0]" -sws_flags neighbor+bitexact -max_interleave_delta 0
