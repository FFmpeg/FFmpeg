fate-xvid-custom-matrix: CMD = framemd5 -flags +bitexact -idct simple  -i $(TARGET_SAMPLES)/mpeg4/xvid_vlc_trac7411.h263
fate-xvid-idct:          CMD = framemd5 -flags +bitexact -cpuflags all -i $(TARGET_SAMPLES)/mpeg4/xvid_vlc_trac7411.h263

FATE_XVID-$(call FRAMEMD5, M4V, MPEG4, MPEG4VIDEO_PARSER) += fate-xvid-custom-matrix fate-xvid-idct

# Move the XviD user data (0x0059-0x0064) after the first picture
# (0x0065-0x33d5) to verify that, on late XviD detection, the IDCT switch
# propagates to other frame threads.
fate-xvid-late-idct: SAMPLE = $(TARGET_SAMPLES)/mpeg4/xvid_vlc_trac7411.h263
fate-xvid-late-idct: INPUT = \
subfile,,start,0x0000,end,0x0059,,:$(SAMPLE)|$\
subfile,,start,0x0065,end,0x33d6,,:$(SAMPLE)|$\
subfile,,start,0x0059,end,0x0065,,:$(SAMPLE)|$\
subfile,,start,0x33d6,end,0x0000,,:$(SAMPLE)
fate-xvid-late-idct: CMD = framemd5 -flags +bitexact -cpuflags 0 -i "concat:$(INPUT)"
fate-xvid-late-idct: THREADS = 2
fate-xvid-late-idct: THREAD_TYPE = frame
FATE_XVID-$(call FRAMEMD5, M4V, MPEG4, MPEG4VIDEO_PARSER CONCAT_PROTOCOL SUBFILE_PROTOCOL) += fate-xvid-late-idct

FATE_SAMPLES_AVCONV += $(FATE_XVID-yes)

fate-xvid: $(FATE_XVID-yes)
