API_PARSER_OBJS-$(CONFIG_AMR_PARSER) += api-parser-amr.o
API_PARSER_OBJS-$(CONFIG_DRA_PARSER) += api-parser-dra.o
API_PARSER_OBJS-$(CONFIG_VC1_PARSER) += api-parser-vc1.o
API_PARSER_OBJS := $(addprefix $(APITESTSDIR)/,$(API_PARSER_OBJS-yes))

ifneq ($(API_PARSER_OBJS),)
API_AVCODEC-yes += api-parser
$(APITESTSDIR)/api-parser-test$(EXESUF): $(API_PARSER_OBJS)
endif

API_AVUTIL-$(HAVE_THREADS)            += api-threadmessage

API_AVCODEC-$(or $(CONFIG_AAC_DECODER),$(CONFIG_AAC_FIXED_DECODER)) += api-aac
API_AVCODEC-$(call ALLYES, AC3_ENCODER AC3_DECODER EAC3_DECODER AC3_FIXED_DECODER) += api-ac3-flush
API_AVCODEC-$(call ALLYES, LIBASTCENC_ENCODER LIBASTCENC_DECODER) += api-astc-profile
API_AVCODEC-$(CONFIG_AVCODEC)         += api-enc-info
API_AVCODEC-$(call ALLYES, H261_ENCODER H261_PARSER) += api-enc-parser
API_AVCODEC-$(call ENCDEC, FLAC, FLAC) += api-flac
API_AVCODEC-$(call DEMDEC, H264, H264) += api-h264-slice
API_AVCODEC-$(call ALLYES, HEVC_MP4TOANNEXB_BSF HEVC_DECODER) += api-hevc-mp4toannexb
API_AVCODEC-$(CONFIG_MOVTEXT_ENCODER) += api-movtext
API_AVCODEC-$(CONFIG_MPEG4_DECODER)   += api-mpeg4-vop-clock
API_AVCODEC-$(CONFIG_QTRLE_DECODER)   += api-qtrle-palette

API_AVFORMAT-$(call DEMDEC, H263, H263) += api-band
API_AVFORMAT-$(CONFIG_DV_DEMUXER)     += api-dv-rate
API_AVFORMAT-$(CONFIG_AVFORMAT)       += api-get-format api-seek api-dump-stream-meta
API_AVFORMAT-yes                      += api-h264
API_AVFORMAT-$(call DEMDEC, H264, H264, H264_PARSER) += api-h264-flush
API_AVFORMAT-$(CONFIG_MOV_MUXER)      += api-movenc
API_AVFORMAT-$(CONFIG_MPEGTS_MUXER)   += api-mpegts-dra

API_AVFILTER-$(CONFIG_AVFILTER)       += api-filter-buffers
API_AVFILTER-$(CONFIG_AMIX_FILTER)    += api-filter-amix
API_AVFILTER-$(CONFIG_TMEDIAN_FILTER) += api-filter-tmedian

ifdef CONFIG_AVFORMAT
API_AVFORMAT-$(CONFIG_AVCODEC) += api-skip-samples
else
API_AVCODEC-$(CONFIG_AVCODEC) += api-skip-samples
endif

API_AVUTIL   := $(API_AVUTIL-yes:%=$(APITESTSDIR)/%-test$(EXESUF))
API_AVCODEC  := $(API_AVCODEC-yes:%=$(APITESTSDIR)/%-test$(EXESUF))
API_AVFORMAT := $(API_AVFORMAT-yes:%=$(APITESTSDIR)/%-test$(EXESUF))
API_AVFILTER := $(API_AVFILTER-yes:%=$(APITESTSDIR)/%-test$(EXESUF))

APITESTPROGS := $(API_AVUTIL) $(API_AVCODEC) $(API_AVFORMAT) $(API_AVFILTER)
APITESTOBJS  := $(APITESTPROGS:%$(EXESUF)=%.o)
APITESTOBJS  += $(API_PARSER_OBJS)
-include $(wildcard $(APITESTOBJS:.o=.d))

$(APITESTOBJS): | $(sort $(dir $(APITESTOBJS)))
$(APITESTOBJS) $(APITESTOBJS:.o=.i): CPPFLAGS += -DTEST
$(APITESTPROGS): %$(EXESUF): %.o

API_DEPS = $(call PATH_LIBNAME,$(1) $($(1)_FFLIBS),$(CONFIG_SHARED:yes=S))
API_LINK = $(call LINK,$(LDFLAGS) $(LDEXEFLAGS) $(LD_O) $(filter %.o,$^) \
                  $(patsubst %,$(LD_LIB),$(1)$(BUILDSUF)) $($(1)LINK_EXTRA) $(ELIBS))

$(API_AVUTIL): $(call API_DEPS,avutil)
	$(call API_LINK,avutil)

$(API_AVCODEC): $(call API_DEPS,avcodec)
	$(call API_LINK,avcodec)

$(API_AVFORMAT): $(call API_DEPS,avformat)
	$(call API_LINK,avformat)

$(API_AVFILTER): $(call API_DEPS,avfilter)
	$(call API_LINK,avfilter)

testclean::
	$(RM) $(addprefix $(APITESTSDIR)/,$(CLEANSUFFIXES) *-test$(EXESUF))
