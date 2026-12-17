clean::
	$(RM) $(CLEANSUFFIXES:%=libavformat/dsf/%)

OBJS-$(CONFIG_DSF_DEMUXER) += dsf/demuxer.o
OBJS-$(CONFIG_DSF_MUXER)   += dsf/muxer.o id3v2/writer.o
