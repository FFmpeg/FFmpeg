
# Check the profile rate independently of the raw DV timestamp clock.
FATE_DVVIDEO-$(call ALLYES, FFMPEG MOV_DEMUXER RAWVIDEO_MUXER DV_DEMUXER FILE_PROTOCOL) += fate-dvvideo-raw-720p50-rate
fate-dvvideo-raw-720p50-rate: $(APITESTSDIR)/api-dv-rate-test$(EXESUF)
fate-dvvideo-raw-720p50-rate: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_SAMPLES)/dv/dvcprohd_720p50.mov -map 0:v -c copy -f rawvideo -y" \
    "$(APITESTSDIR)/api-dv-rate-test$(EXESUF)" dv

fate-bsf-dv-error-marker: CMD = md5 -i $(TARGET_SAMPLES)/dv/dvcprohd_720p50.mov -flags +bitexact -fflags +bitexact -c:v copy -bsf noise=100,dv_error_marker=color=blue -f avi
fate-bsf-dv-error-marker: CMP = oneline
fate-bsf-dv-error-marker: REF = 3190a334b1ceef2d9fd050a1590da7c6
FATE_DVVIDEO-$(call ALLYES, MOV_DEMUXER DV_ERROR_MARKER_BSF NOISE_BSF AVI_MUXER) += fate-bsf-dv-error-marker

# 1080-line progressive frames are only signaled by the container; lowres
# also checks that the profile height is used, not the scaled one.
FATE_DVVIDEO_FFPROBE-$(call DEMDEC, MOV, DVVIDEO, FFPROBE) += fate-dvvideo-1080p-field-order
fate-dvvideo-1080p-field-order: CMD = probeframes -lowres 1 -show_entries frame=interlaced_frame,top_field_first $(TARGET_SAMPLES)/dv/dvcprohd_1080p25.mov

FATE_SAMPLES_FFMPEG += $(FATE_DVVIDEO-yes)
FATE_SAMPLES_FFPROBE += $(FATE_DVVIDEO_FFPROBE-yes)

# Three workers give an odd-sized task ring; seven frames cross its wraparound.
FATE_DVVIDEO_SYNTH-$(call ALLYES, LAVFI_INDEV TESTSRC2_FILTER FORMAT_FILTER WRAPPED_AVFRAME_DECODER DVVIDEO_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL FRAME_THREAD_ENCODER) += fate-dvvideo-720p50-frame-threads fate-dvvideo-720p60-frame-threads
fate-dvvideo-720p50-frame-threads: RATE = 50
fate-dvvideo-720p60-frame-threads: RATE = 60000/1001
fate-dvvideo-720p50-frame-threads fate-dvvideo-720p60-frame-threads: CMD = framecrc -f lavfi -i testsrc2=size=960x720:rate=$(RATE),format=yuv422p -frames:v 7 -c:v dvvideo -dct int -threads 3 -thread_type frame

# AAN scaled 8x8 and 2-4-8 DCT.
FATE_DVVIDEO_SYNTH-$(call ALLYES, LAVFI_INDEV TESTSRC2_FILTER WEAVE_FILTER FORMAT_FILTER WRAPPED_AVFRAME_DECODER DVVIDEO_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-dvvideo-fastint-ildct
fate-dvvideo-fastint-ildct: CMD = framecrc -f lavfi -i testsrc2=size=720x288:rate=50,weave,format=yuv420p -frames:v 2 -c:v dvvideo -dct fastint -flags +ildct -threads 1

# 720p50 coded profile selection, audio shuffling and a cleared second picture.
FATE_DVVIDEO_SYNTH-$(call ALLYES, FFMPEG TESTSRC2_FILTER SINE_FILTER ARESAMPLE_FILTER FORMAT_FILTER \
                                  DVVIDEO_ENCODER DVVIDEO_DECODER PCM_S16LE_ENCODER DV_MUXER DV_DEMUXER FRAMECRC_MUXER \
                                  FILE_PROTOCOL PIPE_PROTOCOL) += fate-dv-720p50-audio
fate-dv-720p50-audio: CMD = dv_720p_sparse_audio

FATE_FFMPEG += $(FATE_DVVIDEO_SYNTH-yes)
fate-dvvideo: $(FATE_DVVIDEO_FFPROBE-yes) $(if $(CONFIG_FFMPEG),$(FATE_DVVIDEO-yes) $(FATE_DVVIDEO_SYNTH-yes))
