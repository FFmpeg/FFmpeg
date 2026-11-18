FATE_ILBC-$(call DEMDEC, MOV, ILBC, PCM_S16LE_ENCODER FRAMECRC_MUXER FILE_PROTOCOL) += fate-ilbc-mov fate-ilbc-lost
fate-ilbc-mov: CMD = md5 -i $(TARGET_SAMPLES)/mov/ilbc.mov -bitexact -f framecrc
fate-ilbc-lost: CMD = md5 -i $(TARGET_SAMPLES)/mov/ilbc-lost.mov -bitexact -f framecrc

FATE_SAMPLES_FFMPEG += $(FATE_ILBC-yes)
fate-ilbc: $(FATE_ILBC-yes)
