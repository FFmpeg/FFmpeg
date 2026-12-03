FATE_RTSP_FFPROBE-$(call ALLYES, SDP_DEMUXER PIPE_PROTOCOL) \
                               += fate-rtsp-sdp-range-mixed \
                                  fate-rtsp-sdp-sample-rate \
                                  fate-rtsp-sdp-sample-rate-leading-zero \
                                  fate-rtsp-sdp-sample-rate-negative \
                                  fate-rtsp-sdp-sample-rate-zero \
                                  fate-rtsp-sdp-sample-rate-int-max \
                                  fate-rtsp-sdp-sample-rate-above-int-max \
                                  fate-rtsp-sdp-sample-rate-overflow

SDP_AUDIO_HEAD = v=0\no=- 0 0 IN IP4 127.0.0.1\ns=test\nc=IN IP4 127.0.0.1\nt=0 0\nm=audio 5004 RTP/AVP 97\na=rtpmap:97 L16/44100/1\n
# custom_io keeps these probes offline.
SDP_PROBE = run ffprobe$(PROGSSUF)$(EXESUF) -v error \
    -f sdp -sdp_flags custom_io -protocol_whitelist pipe \
    -analyzeduration 0 -probesize 32 -print_format compact

# The RealNetworks SampleRate attribute overrides the rate from rtpmap.
# Keep the latter at 44100 so the probed rate shows whether the override took effect.
define FATE_SDP_SAMPLE_RATE_CMD
    printf "$(SDP_AUDIO_HEAD)a=SampleRate:integer;$(1)\n" | $(SDP_PROBE) -show_entries stream=sample_rate pipe:
endef

# A valid attribute must be applied, otherwise the tests below would pass
# without the attribute ever being parsed.
fate-rtsp-sdp-sample-rate: CMD = $(call FATE_SDP_SAMPLE_RATE_CMD,48000)

# A leading zero is part of a decimal rate, not an octal prefix.
fate-rtsp-sdp-sample-rate-leading-zero: CMD = $(call FATE_SDP_SAMPLE_RATE_CMD,048000)

# An invalid rate must leave the rtpmap rate in place.
fate-rtsp-sdp-sample-rate-negative: CMD = $(call FATE_SDP_SAMPLE_RATE_CMD,-1)
fate-rtsp-sdp-sample-rate-zero: CMD = $(call FATE_SDP_SAMPLE_RATE_CMD,0)
fate-rtsp-sdp-sample-rate-overflow: CMD = $(call FATE_SDP_SAMPLE_RATE_CMD,99999999999999999999)

# The two sides of the upper bound. Where long is wider than int, neither value
# sets ERANGE, so only the bound itself separates them.
fate-rtsp-sdp-sample-rate-int-max: CMD = $(call FATE_SDP_SAMPLE_RATE_CMD,2147483647)
fate-rtsp-sdp-sample-rate-above-int-max: CMD = $(call FATE_SDP_SAMPLE_RATE_CMD,2147483648)

# A second time format for the same interval must preserve the NPT timing.
fate-rtsp-sdp-range-mixed: CMD = printf "$(SDP_AUDIO_HEAD)a=range:npt=10-20\na=range:clock=19971113T211503Z-19971113T211513Z\n" | \
    $(SDP_PROBE) -show_entries format=start_time,duration pipe:

FATE_FFPROBE += $(FATE_RTSP_FFPROBE-yes)

fate-rtsp: $(FATE_RTSP_FFPROBE-yes)
