FATE_SUBTITLES_ASS-$(call ALLYES, AQTITLE_DEMUXER TEXT_DECODER ICONV) += fate-sub-aqtitle
fate-sub-aqtitle: CMD = fmtstdout ass -sub_charenc windows-1250 -i $(TARGET_SAMPLES)/sub/AQTitle_capability_tester.aqt

FATE_SUBTITLES_ASS-$(call ALLYES, AVDEVICE LAVFI_INDEV CCAPTION_DECODER MOVIE_FILTER MPEGTS_DEMUXER) += fate-sub-cc
fate-sub-cc: CMD = fmtstdout ass -f lavfi -i "movie=$(TARGET_SAMPLES)/sub/Closedcaption_rollup.m2v[out0+subcc]"

FATE_SUBTITLES_ASS-$(call ALLYES, AVDEVICE LAVFI_INDEV CCAPTION_DECODER MOVIE_FILTER MPEGTS_DEMUXER) += fate-sub-cc-realtime
fate-sub-cc-realtime: CMD = fmtstdout ass -real_time 1 -f lavfi -i "movie=$(TARGET_SAMPLES)/sub/Closedcaption_rollup.m2v[out0+subcc]"

FATE_SUBTITLES_ASS-$(call ALLYES, AVDEVICE LAVFI_INDEV CCAPTION_DECODER MOVIE_FILTER MPEGTS_DEMUXER) += fate-sub-cc-scte20
fate-sub-cc-scte20: CMD = fmtstdout ass -f lavfi -i "movie=$(TARGET_SAMPLES)/sub/scte20.ts[out0+subcc]"

FATE_SUBTITLES_ASS-$(call DEMDEC, ASS, ASS) += fate-sub-ass-to-ass-transcode
fate-sub-ass-to-ass-transcode: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/1ededcbd7b.ass

FATE_SUBTITLES_ASS-$(CONFIG_ASS_DEMUXER) += fate-sub-ssa-to-ass-remux
fate-sub-ssa-to-ass-remux: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/a9-misc.ssa -c copy

FATE_SUBTITLES-$(call ALLYES, ASS_DEMUXER MATROSKA_MUXER) += fate-binsub-mksenc
fate-binsub-mksenc: CMD = md5pipe -i $(TARGET_SAMPLES)/sub/1ededcbd7b.ass -c copy -f matroska -flags +bitexact -fflags +bitexact

FATE_SUBTITLES_ASS-$(call DEMDEC, JACOSUB, JACOSUB) += fate-sub-jacosub
fate-sub-jacosub: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/JACOsub_capability_tester.jss

FATE_SUBTITLES-$(call REMUX, JACOSUB) += fate-sub-jacosub-remux
fate-sub-jacosub-remux: CMD = transcode jacosub $(TARGET_SAMPLES)/sub/JACOsub_capability_tester.jss jacosub "-map 0 -c copy" "-map 0 -c copy"
fate-sub-jacosub-remux: CMP = diff

FATE_SUBTITLES-$(call DEMMUX, LRC, LRC) += fate-sub-lrc-remux
fate-sub-lrc-remux: CMD = fmtstdout lrc -i $(TARGET_SAMPLES)/sub/test-lrc.lrc

FATE_SUBTITLES-$(call DEMMUX, LRC, LRC) += fate-sub-lrc-ms-remux
fate-sub-lrc-ms-remux: CMD = fmtstdout lrc -i $(TARGET_SAMPLES)/sub/test-lrc-ms.lrc

FATE_SUBTITLES-$(call DEMMUX, LRC, LRC) += fate-sub-lrc-ms-ms-remux
fate-sub-lrc-ms-ms-remux: CMD = fmtstdout lrc -i $(TARGET_SAMPLES)/sub/test-lrc-ms.lrc -precision 3

FATE_SUBTITLES_ASS-$(call DEMDEC, MICRODVD, MICRODVD) += fate-sub-microdvd
fate-sub-microdvd: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/MicroDVD_capability_tester.sub

FATE_SUBTITLES-$(call ALLYES, MICRODVD_DEMUXER MICRODVD_MUXER) += fate-sub-microdvd-remux
fate-sub-microdvd-remux: CMD = fmtstdout microdvd -i $(TARGET_SAMPLES)/sub/MicroDVD_capability_tester.sub -c:s copy

FATE_SUBTITLES_ASS-$(call DEMDEC, MOV, MOVTEXT) += fate-sub-movtext
fate-sub-movtext: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/MovText_capability_tester.mp4

FATE_SUBTITLES-$(call ENCDEC, MOVTEXT, MP4 MOV) += fate-binsub-movtextenc
fate-binsub-movtextenc: CMD = md5 -i $(TARGET_SAMPLES)/sub/MovText_capability_tester.mp4 -map 0 -scodec mov_text -f mp4 -flags +bitexact -fflags +bitexact -movflags +frag_keyframe+empty_moov

FATE_SUBTITLES_ASS-$(call DEMDEC, MPL2, MPL2) += fate-sub-mpl2
fate-sub-mpl2: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/MPL2_capability_tester.txt

FATE_SUBTITLES_ASS-$(call DEMDEC, MPSUB, TEXT) += fate-sub-mpsub
fate-sub-mpsub: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/MPSub_capability_tester.sub

FATE_SUBTITLES_ASS-$(call DEMDEC, MPSUB, TEXT) += fate-sub-mpsub-frames
fate-sub-mpsub-frames: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/MPSub_capability_tester_frames.sub

# FIXME?: The dts in the input file are not monotonous and so the
# timestamps of the remuxed file have been fixed up.
FATE_SUBTITLES-$(call REMUX, SUP) += fate-sub-pgs-remux
fate-sub-pgs-remux: CMD = transcode sup $(TARGET_SAMPLES)/sub/pgs_sub.sup sup "-copyts -c:s copy" "-copyts -c:s copy"

FATE_SUBTITLES_ASS-$(call DEMDEC, PJS, PJS) += fate-sub-pjs
fate-sub-pjs: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/PJS_capability_tester.pjs

FATE_SUBTITLES_ASS-$(call DEMDEC, REALTEXT, REALTEXT) += fate-sub-realtext
fate-sub-realtext: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/RealText_capability_tester.rt

FATE_SUBTITLES_ASS-$(call DEMDEC, SAMI, SAMI) += fate-sub-sami
fate-sub-sami: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/SAMI_capability_tester.smi

FATE_SUBTITLES_ASS-$(call DEMDEC, SAMI, SAMI) += fate-sub-sami2
fate-sub-sami2: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/SAMI_multilang_tweak_tester.smi

FATE_SUBTITLES_ASS-$(call DEMDEC, SRT, SUBRIP) += fate-sub-srt
fate-sub-srt: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/SubRip_capability_tester.srt

FATE_SUBTITLES_ASS-$(call DEMDEC, SRT, SUBRIP) += fate-sub-srt-badsyntax
fate-sub-srt-badsyntax: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/badsyntax.srt

FATE_SUBTITLES-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER SRT_MUXER) += fate-sub-srt-rrn-remux
fate-sub-srt-rrn-remux: CMD = fmtstdout srt -i $(TARGET_SAMPLES)/sub/ticket5032-rrn.srt -c:s copy

FATE_SUBTITLES-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER SRT_MUXER) += fate-sub-srt-madness-timeshift
fate-sub-srt-madness-timeshift: CMD = fmtstdout srt -itsoffset 3.14 -i $(TARGET_SAMPLES)/sub/madness.srt -c:s copy

FATE_SUBTITLES-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER SRT_MUXER) += fate-sub-srt-empty-events
fate-sub-srt-empty-events: CMD = fmtstdout srt -i $(TARGET_SAMPLES)/sub/empty-events-2167.srt -c:s copy

FATE_SUBTITLES_ASS-$(call DEMDEC, STL, STL) += fate-sub-stl
fate-sub-stl: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/STL_capability_tester.stl

FATE_SUBTITLES-$(call ALLYES, MOV_DEMUXER MOVTEXT_DECODER SUBRIP_ENCODER SRT_MUXER) += fate-sub-subripenc
fate-sub-subripenc: CMD = fmtstdout srt -i $(TARGET_SAMPLES)/sub/MovText_capability_tester.mp4 -scodec subrip

FATE_SUBTITLES_ASS-$(call ALLYES, SUBVIEWER1_DEMUXER SUBVIEWER1_DECODER ICONV) += fate-sub-subviewer1
fate-sub-subviewer1: CMD = fmtstdout ass -sub_charenc windows-1250 -i $(TARGET_SAMPLES)/sub/SubViewer1_capability_tester.sub

FATE_SUBTITLES_ASS-$(call DEMDEC, SUBVIEWER, SUBVIEWER) += fate-sub-subviewer
fate-sub-subviewer: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/SubViewer_capability_tester.sub

FATE_SUBTITLES_ASS-$(call DEMDEC, VPLAYER, VPLAYER) += fate-sub-vplayer
fate-sub-vplayer: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/VPlayer_capability_tester.txt

FATE_SUBTITLES_ASS-$(call DEMDEC, WEBVTT, WEBVTT) += fate-sub-webvtt
fate-sub-webvtt: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/WebVTT_capability_tester.vtt

FATE_SUBTITLES_ASS-$(call DEMDEC, WEBVTT, WEBVTT) += fate-sub-webvtt2
fate-sub-webvtt2: CMD = fmtstdout ass -i $(TARGET_SAMPLES)/sub/WebVTT_extended_tester.vtt

FATE_SUBTITLES-$(call ALLYES, WEBVTT_DEMUXER FRAMECRC_MUXER) += fate-sub-webvtt-timestamp-map
fate-sub-webvtt-timestamp-map: CMD = framecrc -copyts -timestamp_map 1 -i $(TARGET_SAMPLES)/sub/WebVTT_timestamp_map.vtt -timestamp_map 1 -i $(TARGET_SAMPLES)/sub/WebVTT_timestamp_map_block.vtt -timestamp_map 1 -i $(TARGET_SAMPLES)/sub/WebVTT_timestamp_map_invalid.vtt -timestamp_map 1 -i $(TARGET_SAMPLES)/sub/WebVTT_timestamp_map_nolocal.vtt -timestamp_map 1 -i $(TARGET_SAMPLES)/sub/WebVTT_timestamp_map_range.vtt -i $(TARGET_SAMPLES)/sub/WebVTT_timestamp_map.vtt -map 0 -map 1 -map 2 -map 3 -map 4 -map 5 -c copy

FATE_SUBTITLES-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER WEBVTT_ENCODER WEBVTT_MUXER) += fate-sub-webvttenc
fate-sub-webvttenc: CMD = fmtstdout webvtt -i $(TARGET_SAMPLES)/sub/SubRip_capability_tester.srt

FATE_SUB_KARAOKE-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL ASS_DEMUXER ASS_DECODER WEBVTT_ENCODER WEBVTT_MUXER) += fate-sub-karaoke-webvttenc
fate-sub-karaoke-webvttenc: CMD = fmtstdout webvtt -i $(SRC_PATH)/tests/sub-karaoke.ass

FATE_SUB_KARAOKE-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL ASS_DEMUXER ASS_DECODER WEBVTT_ENCODER WEBVTT_MUXER) += fate-sub-karaoke-webvttenc-ss
fate-sub-karaoke-webvttenc-ss: CMD = fmtstdout webvtt -i $(SRC_PATH)/tests/sub-karaoke.ass -ss 12

FATE_SUBTITLES-$(call ALLYES, SRT_DEMUXER SUBRIP_DECODER TEXT_ENCODER SRT_MUXER) += fate-sub-textenc
fate-sub-textenc: CMD = fmtstdout srt -i $(TARGET_SAMPLES)/sub/SubRip_capability_tester.srt -c:s text

FATE_SUBTITLES_ASS-$(call ALLYES, MICRODVD_DEMUXER MICRODVD_DECODER ICONV) += fate-sub-charenc
fate-sub-charenc: CMD = fmtstdout ass -sub_charenc cp1251 -i $(TARGET_SAMPLES)/sub/cp1251-subtitles.sub

FATE_SUBTITLES-$(call DEMDEC, SCC, CCAPTION) += fate-sub-scc
fate-sub-scc: CMD = fmtstdout ass -ss 57 -i $(TARGET_SAMPLES)/sub/witch.scc
fate-sub-scc: CMP = diff

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-extended
fate-sub-scc-extended: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-extended.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-channel
fate-sub-scc-channel: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-channel.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-channel2
fate-sub-scc-channel2: CMD = fmtstdout ass -data_channel 2 -i $(SRC_PATH)/tests/sub-scc-channel.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-redundant
fate-sub-scc-redundant: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-redundant.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER) += fate-sub-scc-redundant-badparity
fate-sub-scc-redundant-badparity: CMD = fmtstdout srt -i $(SRC_PATH)/tests/sub-scc-redundant-badparity.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rows
fate-sub-scc-rows: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rows.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER) += fate-sub-scc-rows-srt
fate-sub-scc-rows-srt: CMD = fmtstdout srt -i $(SRC_PATH)/tests/sub-scc-rows.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-painton-start
fate-sub-scc-painton-start: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-painton-start.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-position
fate-sub-scc-position: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-position.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-indent-align
fate-sub-scc-indent-align: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-indent-align.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-margin-extended
fate-sub-scc-margin-extended: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-margin-extended.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER) += fate-sub-scc-margin-otherchan
fate-sub-scc-margin-otherchan: CMD = fmtstdout srt -i $(SRC_PATH)/tests/sub-scc-margin-otherchan.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-textmode
fate-sub-scc-textmode: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-textmode.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-textmode-restart
fate-sub-scc-textmode-restart: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-textmode-restart.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-textmode-eoc
fate-sub-scc-textmode-eoc: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-textmode-eoc.scc


FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-realtime-final
fate-sub-scc-realtime-final: CMD = fmtstdout ass -real_time 1 -real_time_latency_msec 0 -i $(SRC_PATH)/tests/sub-scc-realtime-final.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-realtime-drain
fate-sub-scc-realtime-drain: CMD = fmtstdout ass -real_time 1 -real_time_latency_msec 200 -i $(SRC_PATH)/tests/sub-scc-realtime-drain.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-realtime-eoc
fate-sub-scc-realtime-eoc: CMD = fmtstdout ass -real_time 1 -i $(SRC_PATH)/tests/sub-scc-realtime-eoc.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-realtime-empty-eoc
fate-sub-scc-realtime-empty-eoc: CMD = fmtstdout ass -real_time 1 -i $(SRC_PATH)/tests/sub-scc-realtime-empty-eoc.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-realtime-empty-eoc-undoubled
fate-sub-scc-realtime-empty-eoc-undoubled: CMD = fmtstdout ass -real_time 1 -i $(SRC_PATH)/tests/sub-scc-realtime-empty-eoc-undoubled.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER SETTS_BSF) += fate-sub-scc-untimed-realtime
fate-sub-scc-untimed-realtime: CMD = fmtstdout ass -real_time 1 -bsf:s "setts=pts=if(eq(N\,2)+eq(N\,4)\,NOPTS\,PTS):dts=if(eq(N\,2)+eq(N\,4)\,NOPTS\,DTS)" -i $(SRC_PATH)/tests/sub-scc-untimed-realtime.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-start-drain
fate-sub-scc-rollup-start-drain: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-start-drain.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-margin-bgattr
fate-sub-scc-margin-bgattr: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-margin-bgattr.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-backspace
fate-sub-scc-backspace: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-backspace.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-redundant-backspace
fate-sub-scc-redundant-backspace: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-redundant-backspace.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-enm
fate-sub-scc-enm: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-enm.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-cr-text-pac
fate-sub-scc-rollup-cr-text-pac: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-cr-text-pac.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-pacs2
fate-sub-scc-rollup-pacs2: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-pacs2.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-cr-depth
fate-sub-scc-rollup-cr-depth: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-cr-depth.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-from-popon
fate-sub-scc-rollup-from-popon: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-from-popon.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-base-depth
fate-sub-scc-rollup-base-depth: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-base-depth.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-transparent-row
fate-sub-scc-rollup-transparent-row: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-transparent-row.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup
fate-sub-scc-rollup: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-realtime
fate-sub-scc-rollup-realtime: CMD = fmtstdout ass -real_time 1 -real_time_latency_msec 0 -i $(SRC_PATH)/tests/sub-scc-rollup.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-erased
fate-sub-scc-rollup-erased: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-erased.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-deepen
fate-sub-scc-rollup-deepen: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-deepen.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-relocate
fate-sub-scc-rollup-relocate: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-relocate.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-pacs
fate-sub-scc-rollup-pacs: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-pacs.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-der
fate-sub-scc-rollup-der: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-der.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-lossofdata-recover
fate-sub-scc-lossofdata-recover: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-lossofdata-recover.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-lossofdata-flash
fate-sub-scc-lossofdata-flash: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-lossofdata-flash.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-lossofdata-null
fate-sub-scc-lossofdata-null: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-lossofdata-null.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-lossofdata-interrupted
fate-sub-scc-lossofdata-interrupted: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-lossofdata-interrupted.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-lossofdata-drain
fate-sub-scc-lossofdata-drain: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-lossofdata-drain.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-lossofdata
fate-sub-scc-lossofdata: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-lossofdata.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-glyphs
fate-sub-scc-glyphs: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-glyphs.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-flash-reset
fate-sub-scc-flash-reset: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-flash-reset.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-realtime-attrcell
fate-sub-scc-realtime-attrcell: CMD = fmtstdout ass -real_time 1 -real_time_latency_msec 200 -i $(SRC_PATH)/tests/sub-scc-realtime-attrcell.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-flash-char
fate-sub-scc-flash-char: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-flash-char.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-flash-eoc
fate-sub-scc-flash-eoc: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-flash-eoc.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-flash-run
fate-sub-scc-flash-run: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-flash-run.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes
fate-sub-scc-attributes: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-painton
fate-sub-scc-painton: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-painton.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-flash
fate-sub-scc-attributes-flash: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-flash.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-flash-phase
fate-sub-scc-flash-phase: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-flash-phase.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-eof-duration
fate-sub-scc-eof-duration: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-eof-duration.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-run-overwrite
fate-sub-scc-attributes-run-overwrite: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-run-overwrite.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-der-pac
fate-sub-scc-attributes-der-pac: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-der-pac.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-der-erased
fate-sub-scc-attributes-der-erased: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-der-erased.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-der-stale-left-used
fate-sub-scc-der-stale-left-used: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-der-stale-left-used.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-inherit
fate-sub-scc-inherit: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-inherit.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-bs
fate-sub-scc-attributes-bs: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-bs.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-bs-pac
fate-sub-scc-attributes-bs-pac: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-bs-pac.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-der-midrow
fate-sub-scc-attributes-der-midrow: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-der-midrow.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-stale-inherit
fate-sub-scc-attributes-stale-inherit: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-stale-inherit.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-der-stale
fate-sub-scc-der-stale: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-der-stale.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-overwrite
fate-sub-scc-attributes-overwrite: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-overwrite.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-attributes-der
fate-sub-scc-attributes-der: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-attributes-der.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-gap-bs
fate-sub-scc-gap-bs: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-gap-bs.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-gap
fate-sub-scc-gap: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-gap.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-gap-underline
fate-sub-scc-gap-underline: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-gap-underline.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-gap-recolor
fate-sub-scc-gap-recolor: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-gap-recolor.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-gap-overwrite-run
fate-sub-scc-gap-overwrite-run: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-gap-overwrite-run.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER) += fate-sub-scc-gap-srt
fate-sub-scc-gap-srt: CMD = fmtstdout srt -i $(SRC_PATH)/tests/sub-scc-gap.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER) += fate-sub-scc-gap-paint-on-rollup
fate-sub-scc-gap-paint-on-rollup: CMD = fmtstdout srt -i $(SRC_PATH)/tests/sub-scc-gap-paint-on-rollup.scc


FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-erase-noop
fate-sub-scc-erase-noop: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-erase-noop.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-erase-noop-gap
fate-sub-scc-erase-noop-gap: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-erase-noop-gap.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-textmode-enm
fate-sub-scc-textmode-enm: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-textmode-enm.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-textmode-rollup
fate-sub-scc-textmode-rollup: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-textmode-rollup.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-textmode-return
fate-sub-scc-textmode-return: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-textmode-return.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-realtime-rollup-erase
fate-sub-scc-realtime-rollup-erase: CMD = fmtstdout ass -real_time 1 -i $(SRC_PATH)/tests/sub-scc-realtime-rollup-erase.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-realtime-rollup-der
fate-sub-scc-realtime-rollup-der: CMD = fmtstdout ass -real_time 1 -i $(SRC_PATH)/tests/sub-scc-realtime-rollup-der.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-roll-switch-already-empty
fate-sub-scc-roll-switch-already-empty: CMD = fmtstdout ass -real_time 1 -i $(SRC_PATH)/tests/sub-scc-roll-switch-already-empty.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-resume-attrs
fate-sub-scc-rollup-resume-attrs: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-resume-attrs.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-rcl-eoc-ru
fate-sub-scc-rollup-rcl-eoc-ru: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-rcl-eoc-ru.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-rcl-pac-ru
fate-sub-scc-rollup-rcl-pac-ru: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-rcl-pac-ru.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-rcl-edm-ru
fate-sub-scc-rollup-rcl-edm-ru: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-rcl-edm-ru.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER) += fate-sub-scc-rollup-default-resume
fate-sub-scc-rollup-default-resume: CMD = fmtstdout srt -i $(SRC_PATH)/tests/sub-scc-rollup-default-resume.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-lossofdata-packet-realtime
fate-sub-scc-lossofdata-packet-realtime: CMD = fmtstdout ass -real_time 1 -i $(SRC_PATH)/tests/sub-scc-lossofdata-packet.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER SETTS_BSF) += fate-sub-scc-untimed-reenable
fate-sub-scc-untimed-reenable: CMD = fmtstdout srt -bsf:s "setts=pts=if(eq(N\,3)\,NOPTS\,PTS):dts=if(eq(N\,3)\,NOPTS\,DTS)" -i $(SRC_PATH)/tests/sub-scc-untimed-reenable.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL MCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER) += fate-sub-cc-padding
fate-sub-cc-padding: CMD = fmtstdout srt -eia608_extract 1 -f mcc -i $(SRC_PATH)/tests/sub-cc-padding.mcc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-pac-background-detour
fate-sub-scc-pac-background-detour: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-pac-background-detour.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-shown-attrcell
fate-sub-scc-rollup-shown-attrcell: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-shown-attrcell.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-eoc-bg-alpha
fate-sub-scc-eoc-bg-alpha: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-eoc-bg-alpha.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-edm-bg-alpha
fate-sub-scc-edm-bg-alpha: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-edm-bg-alpha.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER SETTS_BSF) += fate-sub-scc-untimed-flash
fate-sub-scc-untimed-flash: CMD = fmtstdout ass -bsf:s "setts=pts=if(eq(N\,1)\,NOPTS\,PTS):dts=if(eq(N\,1)\,NOPTS\,DTS)" -i $(SRC_PATH)/tests/sub-scc-untimed-flash.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-pac-background-edm
fate-sub-scc-pac-background-edm: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-pac-background-edm.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER SETTS_BSF) += fate-sub-scc-untimed-load-flash
fate-sub-scc-untimed-load-flash: CMD = fmtstdout ass -bsf:s "setts=pts=if(eq(N\,0)\,NOPTS\,PTS):dts=if(eq(N\,0)\,NOPTS\,DTS)" -i $(SRC_PATH)/tests/sub-scc-untimed-load-flash.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-resume-alpha
fate-sub-scc-rollup-resume-alpha: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-resume-alpha.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-bs-midrow-write
fate-sub-scc-bs-midrow-write: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-bs-midrow-write.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-bs-runstart-write
fate-sub-scc-bs-runstart-write: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-bs-runstart-write.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-eoc-rollup
fate-sub-scc-eoc-rollup: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-eoc-rollup.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-midrow-first
fate-sub-scc-rollup-midrow-first: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-midrow-first.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-after-edm
fate-sub-scc-rollup-after-edm: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-after-edm.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-start
fate-sub-scc-rollup-start: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-start.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-new-row
fate-sub-scc-rollup-new-row: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-new-row.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-later-row-edm
fate-sub-scc-later-row-edm: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-later-row-edm.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER SETTS_BSF) += fate-sub-scc-untimed
fate-sub-scc-untimed: CMD = fmtstdout ass -bsf:s "setts=pts=if(eq(N\,2)\,NOPTS\,PTS):dts=if(eq(N\,2)\,NOPTS\,DTS)" -i $(SRC_PATH)/tests/sub-scc-untimed.scc



FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-first-write
fate-sub-scc-first-write: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-first-write.scc


FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER SETTS_BSF) += fate-sub-scc-untimed-start
fate-sub-scc-untimed-start: CMD = fmtstdout srt -bsf:s "setts=pts=if(lt(N\,2)\,NOPTS\,PTS):dts=if(lt(N\,2)\,NOPTS\,DTS)" -i $(SRC_PATH)/tests/sub-scc-untimed-start.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER SETTS_BSF) += fate-sub-scc-untimed-eof
fate-sub-scc-untimed-eof: CMD = fmtstdout srt -bsf:s "setts=pts=if(lt(N\,2)\,NOPTS\,PTS):dts=if(lt(N\,2)\,NOPTS\,DTS)" -i $(SRC_PATH)/tests/sub-scc-untimed-eof.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER) += fate-sub-scc-rollup-gap-erase
fate-sub-scc-rollup-gap-erase: CMD = fmtstdout srt -i $(SRC_PATH)/tests/sub-scc-rollup-gap-erase.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER SETTS_BSF) += fate-sub-scc-long-event
fate-sub-scc-long-event: CMD = fmtstdout srt -bsf:s "setts=pts=if(eq(N\,1)\,PTS+5000000000\,PTS):dts=if(eq(N\,1)\,DTS+5000000000\,DTS)" -i $(SRC_PATH)/tests/sub-scc-long-event.scc

FATE_SUBTITLES-$(call DEMMUX, SCC, SCC) += fate-sub-scc-remux
fate-sub-scc-remux: CMD = fmtstdout scc -i $(TARGET_SAMPLES)/sub/witch.scc -ss 4:00 -map 0 -c copy

FATE_SUBTITLES-$(call DEMMUX, SCC, RCWT) += fate-sub-rcwt
fate-sub-rcwt: CMD = md5 -i $(TARGET_SAMPLES)/sub/witch.scc -map 0 -c copy -f rcwt
fate-sub-rcwt: CMP = oneline
fate-sub-rcwt: REF = d86f179094a5752d68aa97d82cf887b0

FATE_SUBTITLES-$(call ALLYES, AVDEVICE LAVFI_INDEV MOVIE_FILTER MPEGTS_DEMUXER MCC_MUXER EIA608_TO_SMPTE436M_BSF) += fate-sub-mcc
fate-sub-mcc: CMD = md5 -f lavfi -i "movie=$(TARGET_SAMPLES)/sub/scte20.ts[out0+subcc]" -map 0:s -c copy -override_time_code_rate ntsc -creation_time "1970-01-02T00:00:00" -bitexact -f mcc
fate-sub-mcc: CMP = oneline
fate-sub-mcc: REF = 73982c4db86f3a809c1e8262d3701fc2

FATE_SUBTITLES-$(call DEMMUX, MCC, MCC, SMPTE436M_TO_EIA608_BSF EIA608_TO_SMPTE436M_BSF) += fate-sub-mcc-remux-eia608-bsf
fate-sub-mcc-remux-eia608-bsf: CMD = fmtstdout mcc -f mcc -i $(SRC_PATH)/tests/ref/fate/sub-mcc-remux -map 0:s -c copy -bsf "eia608_to_smpte436m=cdp_frame_rate=60000/1001:initial_cdp_sequence_cntr=65535:line_number=11" -override_time_code_rate ntsc -creation_time "1970-01-02T00:00:00"
fate-sub-mcc-remux-eia608-bsf: CMP = rawdiff

FATE_SUBTITLES-$(call DEMMUX, MCC, MCC, SMPTE436M_TO_EIA608_BSF EIA608_TO_SMPTE436M_BSF) += fate-sub-mcc-remux-eia608
fate-sub-mcc-remux-eia608: CMD = fmtstdout mcc -f mcc -i $(SRC_PATH)/tests/ref/fate/sub-mcc-remux -map 0:s -c copy -override_time_code_rate ntsc -creation_time "1970-01-02T00:00:00"
fate-sub-mcc-remux-eia608: CMP = rawdiff

FATE_SUBTITLES-$(call DEMMUX, MCC, MCC, SMPTE436M_TO_EIA608_BSF EIA608_TO_SMPTE436M_BSF) += fate-sub-mcc-remux-eia608-recode
fate-sub-mcc-remux-eia608-recode: CMD = fmtstdout mcc -eia608_extract 0 -f mcc -i $(SRC_PATH)/tests/ref/fate/sub-mcc-remux -map 0:d -c copy -bsf smpte436m_to_eia608 -override_time_code_rate ntsc -creation_time "1970-01-02T00:00:00"
fate-sub-mcc-remux-eia608-recode: CMP = rawdiff

FATE_SUBTITLES-$(call DEMMUX, MCC, MCC) += fate-sub-mcc-remux
fate-sub-mcc-remux: CMD = fmtstdout mcc -eia608_extract 0 -f mcc -i $(SRC_PATH)/tests/ref/fate/sub-mcc-remux -map 0:d -c copy -override_time_code_rate ntsc -creation_time "1970-01-02T00:00:00"
fate-sub-mcc-remux: CMP = rawdiff

FATE_SUBTITLES-$(call FRAMECRC, MPEGTS, DVBSUB, DVBSUB_ENCODER) += fate-sub-dvb
fate-sub-dvb: CMD = framecrc -i $(TARGET_SAMPLES)/sub/dvbsubtest_filter.ts -map s:0 -c dvbsub

FATE_SUBTITLES-$(call ALLYES, PIPE_PROTOCOL SRT_DEMUXER SUBRIP_DECODER TTML_ENCODER TTML_MUXER) += fate-sub-ttmlenc
fate-sub-ttmlenc: CMD = fmtstdout ttml -i $(TARGET_SAMPLES)/sub/SubRip_capability_tester.srt

# visible caption -> TIME-only statement -> CS-only statement; in bitmap mode
# only the explicit clear screen (CS) must emit an empty (num_rects=0) event.
FATE_SUBTITLES_PROBE-$(call DEMDEC, MPEGTS, LIBARIBCAPTION) += fate-sub-aribcaption-clear
fate-sub-aribcaption-clear: CMD = probeframes -sub_type bitmap $(TARGET_SAMPLES)/sub/aribcaption_clear.ts
fate-sub-aribcaption-clear: CMP = diff

# same sample in text and ass mode: only CS must emit a clear event, which
# the ass dialogue shows as an empty text
FATE_SUBTITLES_PROBE-$(call DEMDEC, MPEGTS, LIBARIBCAPTION) += fate-sub-aribcaption-clear-text
fate-sub-aribcaption-clear-text: CMD = probeframes -sub_type text $(TARGET_SAMPLES)/sub/aribcaption_clear.ts
FATE_SUBTITLES_ASS-$(call DEMDEC, MPEGTS, LIBARIBCAPTION) += fate-sub-aribcaption-clear-ass
fate-sub-aribcaption-clear-ass: CMD = fmtstdout ass -sub_type ass -font sans-serif -i $(TARGET_SAMPLES)/sub/aribcaption_clear.ts
fate-sub-aribcaption-clear-text fate-sub-aribcaption-clear-ass: CMP = diff

# caption, CS + ruby only, CS + ruby above a caption, ruby only without CS;
# with ignore_ruby only CS must clear, and skipped ruby must not be drawn
FATE_SUBTITLES_PROBE-$(call DEMDEC, MPEGTS, LIBARIBCAPTION) += fate-sub-aribcaption-ruby-bitmap
fate-sub-aribcaption-ruby-bitmap: CMD = probeframes -sub_type bitmap -ignore_ruby 1 $(TARGET_SAMPLES)/sub/aribcaption_ruby.ts
FATE_SUBTITLES_ASS-$(call DEMDEC, MPEGTS, LIBARIBCAPTION) += fate-sub-aribcaption-ruby-ass
fate-sub-aribcaption-ruby-ass: CMD = fmtstdout ass -sub_type ass -font sans-serif -ass_single_rect 0 -ignore_ruby 1 -i $(TARGET_SAMPLES)/sub/aribcaption_ruby.ts
FATE_SUBTITLES_ASS-$(call DEMDEC, MPEGTS, LIBARIBCAPTION) += fate-sub-aribcaption-ruby-ass-single
fate-sub-aribcaption-ruby-ass-single: CMD = fmtstdout ass -sub_type ass -font sans-serif -ass_single_rect 1 -ignore_ruby 1 -i $(TARGET_SAMPLES)/sub/aribcaption_ruby.ts
fate-sub-aribcaption-ruby-bitmap fate-sub-aribcaption-ruby-ass fate-sub-aribcaption-ruby-ass-single: CMP = diff

# text mode never holds ruby: only CS may turn a ruby only caption into a clear
FATE_SUBTITLES_PROBE-$(call DEMDEC, MPEGTS, LIBARIBCAPTION) += fate-sub-aribcaption-ruby-text
fate-sub-aribcaption-ruby-text: CMD = probeframes -sub_type text $(TARGET_SAMPLES)/sub/aribcaption_ruby.ts
fate-sub-aribcaption-ruby-text: CMP = diff

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-rollup-after-rcl-rdc
fate-sub-scc-rollup-after-rcl-rdc: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-rollup-after-rcl-rdc.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-cr-outside-rollup
fate-sub-scc-cr-outside-rollup: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-cr-outside-rollup.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-pac-background
fate-sub-scc-pac-background: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-pac-background.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER ASS_ENCODER ASS_MUXER) += fate-sub-scc-italics-colour
fate-sub-scc-italics-colour: CMD = fmtstdout ass -i $(SRC_PATH)/tests/sub-scc-italics-colour.scc

FATE_SUB_SCC-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL SCC_DEMUXER CCAPTION_DECODER SRT_ENCODER SRT_MUXER) += fate-sub-scc-space-srt
fate-sub-scc-space-srt: CMD = fmtstdout srt -i $(SRC_PATH)/tests/sub-scc-space-srt.scc

FATE_SUBTITLES-$(call ENCMUX, ASS, ASS) += $(FATE_SUBTITLES_ASS-yes)
FATE_SUBTITLES += $(FATE_SUBTITLES-yes)
FATE_SUBTITLES := $(if $(CONFIG_PIPE_PROTOCOL), $(FATE_SUBTITLES))

fate-sub-%: CMP = rawdiff

FATE_SAMPLES_FFMPEG += $(FATE_SUBTITLES)
FATE_SAMPLES_FFPROBE += $(FATE_SUBTITLES_PROBE-yes)
fate-subtitles: $(FATE_SUBTITLES) $(FATE_SUB_KARAOKE-yes) $(FATE_SUB_SCC-yes) $(FATE_SUBTITLES_PROBE-yes)
FATE_FFMPEG-yes += $(FATE_SUB_KARAOKE-yes)
FATE_FFMPEG-yes += $(FATE_SUB_SCC-yes)
