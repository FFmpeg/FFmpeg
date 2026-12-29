FATE_API_AAC-$(CONFIG_AAC_DECODER)       += fate-api-aac
FATE_API_AAC-$(CONFIG_AAC_FIXED_DECODER) += fate-api-aac_fixed
FATE_API_AAC-$(CONFIG_AAC_LATM_DECODER)  += fate-api-aac_latm
FATE_API-yes += $(FATE_API_AAC-yes)
$(FATE_API_AAC-yes): $(APITESTSDIR)/api-aac-test$(EXESUF)
$(FATE_API_AAC-yes): CMD = run $(APITESTSDIR)/api-aac-test$(EXESUF) $(@:fate-api-%=%)
$(FATE_API_AAC-yes): CMP = null

FATE_API_PARSER-$(CONFIG_AMR_PARSER) += fate-api-amr-parser
FATE_API_PARSER-$(CONFIG_DRA_PARSER) += fate-api-dra-parser
FATE_API_PARSER-$(CONFIG_VC1_PARSER) += fate-api-vc1-parser
FATE_API-yes += $(FATE_API_PARSER-yes)
$(FATE_API_PARSER-yes): $(APITESTSDIR)/api-parser-test$(EXESUF)
$(FATE_API_PARSER-yes): CMD = run $(APITESTSDIR)/api-parser-test$(EXESUF) $(@:fate-api-%-parser=%)
fate-api-dra-parser: CMP = null

FATE_API-$(CONFIG_MPEG4_DECODER) += fate-api-mpeg4-vop-clock
fate-api-mpeg4-vop-clock: $(APITESTSDIR)/api-mpeg4-vop-clock-test$(EXESUF)
fate-api-mpeg4-vop-clock: CMD = run $(APITESTSDIR)/api-mpeg4-vop-clock-test$(EXESUF)
fate-api-mpeg4-vop-clock: CMP = null

FATE_API-$(call ALLYES, AC3_ENCODER AC3_DECODER EAC3_DECODER AC3_FIXED_DECODER) += fate-api-ac3-flush
fate-api-ac3-flush: $(APITESTSDIR)/api-ac3-flush-test$(EXESUF)
fate-api-ac3-flush: CMD = run $(APITESTSDIR)/api-ac3-flush-test$(EXESUF)
fate-api-ac3-flush: CMP = null

FATE_API-$(call ALLYES, LIBASTCENC_ENCODER LIBASTCENC_DECODER) += fate-api-astc-profile
fate-api-astc-profile: $(APITESTSDIR)/api-astc-profile-test$(EXESUF)
fate-api-astc-profile: CMD = run $(APITESTSDIR)/api-astc-profile-test$(EXESUF)

FATE_API-$(call ENCDEC, FLAC, FLAC) += fate-api-flac
fate-api-flac: $(APITESTSDIR)/api-flac-test$(EXESUF)
fate-api-flac: CMD = run $(APITESTSDIR)/api-flac-test$(EXESUF)
fate-api-flac: CMP = null

FATE_API-$(CONFIG_PCM_S16LE_DECODER) += fate-api-skip-samples
fate-api-skip-samples: $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
fate-api-skip-samples: CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF)

FATE_API-$(if $(HAVE_THREADS),$(CONFIG_FLAC_DECODER)) += fate-api-flac-skip-manual
fate-api-flac-skip-manual: $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
fate-api-flac-skip-manual: CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF) flac

FATE_API-$(CONFIG_QTRLE_DECODER) += fate-api-qtrle-palette
fate-api-qtrle-palette: $(APITESTSDIR)/api-qtrle-palette-test$(EXESUF)
fate-api-qtrle-palette: CMD = run $(APITESTSDIR)/api-qtrle-palette-test$(EXESUF)
fate-api-qtrle-palette: CMP = null

FATE_API-$(CONFIG_ILBC_DECODER) += fate-api-ilbc
fate-api-ilbc: $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
fate-api-ilbc: CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF) ilbc

FATE_API-$(CONFIG_LIBILBC_DECODER) += fate-api-libilbc
fate-api-libilbc: $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
fate-api-libilbc: CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF) libilbc
fate-api-libilbc: REF = $(SRC_PATH)/tests/ref/fate/api-ilbc

FATE_API-$(CONFIG_G729_DECODER) += fate-api-g729-blocks
FATE_API-$(CONFIG_GSM_MS_DECODER) += fate-api-gsm-ms-blocks
FATE_API-$(CONFIG_ADPCM_MS_DECODER) += fate-api-adpcm-ms-blocks
FATE_API-$(CONFIG_ADPCM_IMA_WAV_DECODER) += fate-api-adpcm-ima-wav-blocks
FATE_API-$(CONFIG_ADPCM_IMA_QT_DECODER) += fate-api-adpcm-ima-qt-blocks
FATE_API_BLOCKS = fate-api-g729-blocks fate-api-gsm-ms-blocks fate-api-adpcm-ms-blocks \
                  fate-api-adpcm-ima-wav-blocks fate-api-adpcm-ima-qt-blocks
$(FATE_API_BLOCKS): $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
$(FATE_API_BLOCKS): CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF) $(subst -,_,$(@:fate-api-%-blocks=%))

FATE_API-$(CONFIG_MOVTEXT_ENCODER) += fate-api-movtext
fate-api-movtext: $(APITESTSDIR)/api-movtext-test$(EXESUF)
fate-api-movtext: CMD = run $(APITESTSDIR)/api-movtext-test$(EXESUF)

FATE_API-$(call ALLYES, HEVC_MP4TOANNEXB_BSF HEVC_DECODER) += fate-api-hevc-mp4toannexb
fate-api-hevc-mp4toannexb: $(APITESTSDIR)/api-hevc-mp4toannexb-test$(EXESUF)
fate-api-hevc-mp4toannexb: CMD = run $(APITESTSDIR)/api-hevc-mp4toannexb-test$(EXESUF)

FATE_API-$(call ALLYES, H261_ENCODER H261_PARSER) += fate-api-enc-parser fate-api-enc-parser-cif
fate-api-enc-parser: $(APITESTSDIR)/api-enc-parser-test$(EXESUF)
fate-api-enc-parser: CMD = run $(APITESTSDIR)/api-enc-parser-test$(EXESUF) h261 176 144
fate-api-enc-parser-cif: $(APITESTSDIR)/api-enc-parser-test$(EXESUF)
fate-api-enc-parser-cif: CMD = run $(APITESTSDIR)/api-enc-parser-test$(EXESUF) h261 352 288

FATE_API_SAMPLES-$(call DEMDEC, FLV, FLV) += fate-api-band
fate-api-band: $(APITESTSDIR)/api-band-test$(EXESUF)
fate-api-band: CMD = run $(APITESTSDIR)/api-band-test$(EXESUF) $(TARGET_SAMPLES)/mpeg4/resize_down-up.h263
fate-api-band: CMP = null

FATE_API_NEGATIVE_STRIDE-$(call DEMDEC, VC1, VC1, VC1_PARSER EXTRACT_EXTRADATA_BSF) += fate-api-negative-stride-vc1
FATE_API_NEGATIVE_STRIDE-$(call DEMDEC, RM, RV30, RV34_PARSER) += fate-api-negative-stride-rv30
FATE_API_NEGATIVE_STRIDE-$(call DEMDEC, H264, H264, H264_PARSER) += fate-api-negative-stride-h264
FATE_API_NEGATIVE_STRIDE-$(call DEMDEC, MOV, H264) += fate-api-negative-stride-h264-444
FATE_API_NEGATIVE_STRIDE-$(call DEMDEC, MOV, SVQ3, ZLIB) += fate-api-negative-stride-svq3

fate-api-negative-stride-vc1: SRC = vc1/SA00040.vc1
fate-api-negative-stride-rv30: SRC = real/rv30.rm
fate-api-negative-stride-h264: SRC = h264-conformance/CAPAMA3_Sand_F.264
fate-api-negative-stride-h264-444: SRC = mov/test_iibbibb.mp4
fate-api-negative-stride-svq3: SRC = svq3/svq3_watermark.mov
$(FATE_API_NEGATIVE_STRIDE-yes): $(APITESTSDIR)/api-h264-test$(EXESUF)
$(FATE_API_NEGATIVE_STRIDE-yes): CMD = run $(APITESTSDIR)/api-h264-test$(EXESUF) $(TARGET_SAMPLES)/$(SRC) bottom_up
FATE_API_SAMPLES-yes += $(FATE_API_NEGATIVE_STRIDE-yes)

FATE_API_SAMPLES-$(call DEMDEC, H264, H264, H264_PARSER) += fate-api-h264
fate-api-h264: $(APITESTSDIR)/api-h264-test$(EXESUF)
fate-api-h264: CMD = run $(APITESTSDIR)/api-h264-test$(EXESUF) $(TARGET_SAMPLES)/h264-conformance/SVA_NL2_E.264

FATE_API_SAMPLES-$(call DEMDEC, H264, H264, H264_PARSER) += fate-api-h264-flush
fate-api-h264-flush: $(APITESTSDIR)/api-h264-flush-test$(EXESUF)
fate-api-h264-flush: CMD = run $(APITESTSDIR)/api-h264-flush-test$(EXESUF) $(if $(HAVE_THREADS),4,1) \
                              $(TARGET_SAMPLES)/h264-conformance/CAMACI3_Sony_C.jsv \
                              $(TARGET_SAMPLES)/h264-conformance/BA1_Sony_D.jsv \
                              $(TARGET_SAMPLES)/h264/reference-b-reorder.h264 \
                              $(TARGET_SAMPLES)/h264-conformance/MR7_BT_B.h264

FATE_API_SAMPLES-$(call DEMDEC, ASF, WMAV2) += fate-api-skip-samples-wmav2 fate-api-wmav2-skip-drain
fate-api-wmav2-skip-drain: $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
fate-api-wmav2-skip-drain: CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF) skip-drain $(TARGET_SAMPLES)/wmav2/wma2-22050-stereo.wma
fate-api-wmav2-skip-drain: CMP = oneline
fate-api-wmav2-skip-drain: REF = held 1024+412 manual held 1024+512 skip 100

FATE_API_SAMPLES-$(call DEMDEC, XWMA, WMAV2) += fate-api-wmav2-skip-next
fate-api-wmav2-skip-next: $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
fate-api-wmav2-skip-next: CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF) skip-next $(TARGET_SAMPLES)/xwma/ergon.xwma
fate-api-wmav2-skip-next: CMP = oneline
fate-api-wmav2-skip-next: REF = held 3008+5596 manual held 3008+5696 skip 100 batched 3008 skip 0 5596 skip 0 batched manual 3008 skip 0 5696 skip 100

fate-api-skip-samples-wmav2: $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
fate-api-skip-samples-wmav2: CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF) empty $(TARGET_SAMPLES)/wmav2/wma2-8000-mono.wma
fate-api-skip-samples-wmav2: CMP = oneline
fate-api-skip-samples-wmav2: REF = first 2560 empty 0 after flush 0 recovery 1536 flagged resumed 128 trimmed 1500 tail 512+448 manual 1664 trim 388 coded 1536+448 overlap 2560+64 drain 128 damaged drain 128

FATE_API_SAMPLES-$(call DEMDEC, ASF, WMAPRO) += fate-api-wmapro-recovery-pts
fate-api-wmapro-recovery-pts: $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
fate-api-wmapro-recovery-pts: CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF) recovery-pts $(TARGET_SAMPLES)/wmapro/Classical_96_24_6_Q75_2_13_cut.wma
fate-api-wmapro-recovery-pts: CMP = oneline
fate-api-wmapro-recovery-pts: REF = seek pts 256 resumed pts 426

FATE_API_SAMPLES-$(call DEMDEC, ASF, WMALOSSLESS) += fate-api-skip-samples-wmalossless
fate-api-skip-samples-wmalossless: $(APITESTSDIR)/api-skip-samples-test$(EXESUF)
fate-api-skip-samples-wmalossless: CMD = run $(APITESTSDIR)/api-skip-samples-test$(EXESUF) wmalossless $(TARGET_SAMPLES)/lossless-audio/g2_24bit.wma

FATE_API_SAMPLES-$(call DEMDEC, H264, H264) += fate-api-h264-slice
fate-api-h264-slice: $(APITESTSDIR)/api-h264-slice-test$(EXESUF)
fate-api-h264-slice: CMD = run $(APITESTSDIR)/api-h264-slice-test$(EXESUF) 2 $(TARGET_SAMPLES)/h264/crew_cif.nal

FATE_API_SAMPLES-$(call DEMDEC, MATROSKA, VP8) += fate-api-get-format-vp8
fate-api-get-format-vp8: $(APITESTSDIR)/api-get-format-test$(EXESUF)
fate-api-get-format-vp8: CMD = run $(APITESTSDIR)/api-get-format-test$(EXESUF) $(TARGET_SAMPLES)/vp8/frame_size_change.webm 30

FATE_API_SAMPLES-$(call DEMDEC, IVF, VP9) += fate-api-get-format-vp9
fate-api-get-format-vp9: $(APITESTSDIR)/api-get-format-test$(EXESUF)
fate-api-get-format-vp9: CMD = run $(APITESTSDIR)/api-get-format-test$(EXESUF) $(TARGET_SAMPLES)/vp9-test-vectors/vp90-2-05-resize.ivf 10

FATE_API-yes += $(if $(findstring fate-lavf-flv,$(FATE_LAVF_CONTAINER)),fate-api-seek)
fate-api-seek: $(APITESTSDIR)/api-seek-test$(EXESUF) fate-lavf-flv
fate-lavf-flv: KEEP_FILES ?= 1
fate-lavf-flv: CMP =
fate-api-seek: CMD = run $(APITESTSDIR)/api-seek-test$(EXESUF) $(TARGET_PATH)/tests/data/lavf/lavf.flv 0 720
fate-api-seek: CMP = null

FATE_API-$(CONFIG_MPEGTS_MUXER) += fate-api-mpegts-dra
fate-api-mpegts-dra: $(APITESTSDIR)/api-mpegts-dra-test$(EXESUF)
fate-api-mpegts-dra: CMD = run $(APITESTSDIR)/api-mpegts-dra-test$(EXESUF)

FATE_API-$(call ALLYES, MP4_MUXER ISMV_MUXER) += fate-api-movenc
fate-api-movenc: $(APITESTSDIR)/api-movenc-test$(EXESUF)
fate-api-movenc: CMD = run $(APITESTSDIR)/api-movenc-test$(EXESUF)

FATE_API-$(call ALLYES, MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-api-movenc-global-sidx
fate-api-movenc-global-sidx: $(APITESTSDIR)/api-movenc-test$(EXESUF)
fate-api-movenc-global-sidx: CMD = run $(APITESTSDIR)/api-movenc-test$(EXESUF) -s $(TARGET_PATH)/tests/data/fate/api-movenc-global-sidx.mp4

FATE_API-$(call ALLYES, MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-api-mov-subtitle-fragment
fate-api-mov-subtitle-fragment: $(APITESTSDIR)/api-movenc-test$(EXESUF)
fate-api-mov-subtitle-fragment: CMD = run $(APITESTSDIR)/api-movenc-test$(EXESUF) -t $(TARGET_PATH)/tests/data/fate/api-mov-subtitle-fragment.mp4
fate-api-mov-subtitle-fragment: CMP = null

FATE_API-$(call ALLYES, MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-api-mov-unused-aac-stsd
fate-api-mov-unused-aac-stsd: $(APITESTSDIR)/api-movenc-test$(EXESUF)
fate-api-mov-unused-aac-stsd: CMD = run $(APITESTSDIR)/api-movenc-test$(EXESUF) -a $(TARGET_PATH)/tests/data/fate/api-mov-unused-aac-stsd.mp4

FATE_API_BUFFERS-yes                        += frame-props frame-size full-queue params-audio \
                                               params-invalid params-video refs requests \
                                               samples unknown-layout
FATE_API_BUFFERS-$(CONFIG_ARESAMPLE_FILTER) += sink-audio
FATE_API_BUFFERS-$(CONFIG_EBUR128_FILTER)   += ebur128-push-eof
FATE_API_BUFFERS-$(CONFIG_FPS_FILTER)       += eof-pts
FATE_API_BUFFERS-$(CONFIG_NULL_FILTER)      += push
FATE_API_BUFFERS-$(CONFIG_SCALE_FILTER)     += sink-video
FATE_API_BUFFERS-$(CONFIG_TRIM_FILTER)      += status
FATE_API_BUFFERS-$(CONFIG_DRAWBOX_FILTER)   += writable
FATE_API_BUFFERS-$(call ALLYES, FPS_FILTER VFLIP_FILTER) += rejected
FATE_API_BUFFERS = $(FATE_API_BUFFERS-yes:%=fate-api-filter-buffers-%)
FATE_API-$(CONFIG_AVFILTER) += $(FATE_API_BUFFERS)
$(FATE_API_BUFFERS): $(APITESTSDIR)/api-filter-buffers-test$(EXESUF)
$(FATE_API_BUFFERS): CMD = run $(APITESTSDIR)/api-filter-buffers-test$(EXESUF) $(@:fate-api-filter-buffers-%=%)

FATE_API-$(call ALLYES, MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-api-movenc-saiz-limit
fate-api-movenc-saiz-limit: $(APITESTSDIR)/api-movenc-test$(EXESUF)
fate-api-movenc-saiz-limit: CMD = run $(APITESTSDIR)/api-movenc-test$(EXESUF) -e $(TARGET_PATH)/tests/data/fate/api-movenc-saiz-limit.mp4
fate-api-movenc-saiz-limit: CMP = null

FATE_API-$(call ALLYES, MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-api-movenc-use-saiz-versions
fate-api-movenc-use-saiz-versions: $(APITESTSDIR)/api-movenc-test$(EXESUF)
fate-api-movenc-use-saiz-versions: CMD = run $(APITESTSDIR)/api-movenc-test$(EXESUF) -v $(TARGET_PATH)/tests/data/fate/api-movenc-use-saiz-versions.mp4
fate-api-movenc-use-saiz-versions: CMP = null

FATE_API-$(call ALLYES, MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-api-movenc-h264-tail
fate-api-movenc-h264-tail: $(APITESTSDIR)/api-movenc-test$(EXESUF)
fate-api-movenc-h264-tail: CMD = run $(APITESTSDIR)/api-movenc-test$(EXESUF) -n $(TARGET_PATH)/tests/data/fate/api-movenc-h264-tail.mp4
fate-api-movenc-h264-tail: CMP = null

FATE_API-$(HAVE_THREADS) += fate-api-threadmessage
fate-api-threadmessage: $(APITESTSDIR)/api-threadmessage-test$(EXESUF)
fate-api-threadmessage: CMD = run $(APITESTSDIR)/api-threadmessage-test$(EXESUF) 3 10 30 50 2 20 40
fate-api-threadmessage: CMP = null

ifdef SAMPLES
    FATE_API_SAMPLES += $(FATE_API_SAMPLES-yes)
endif

FATE_API = $(FATE_API-yes)

FATE-yes += $(FATE_API) $(FATE_API_SAMPLES)

fate-api: $(FATE_API) $(FATE_API_SAMPLES)
