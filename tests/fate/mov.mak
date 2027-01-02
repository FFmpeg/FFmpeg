FATE_MOV-$(call FRAMEMD5, MOV, H264) += fate-mov-3elist \
           fate-mov-3elist-1ctts \
           fate-mov-1elist-1ctts \
           fate-mov-1elist-noctts \
           fate-mov-elist-starts-ctts-2ndsample \
           fate-mov-1elist-ends-last-bframe \
           fate-mov-2elist-elist1-ends-bframe \
           fate-mov-3elist-encrypted \
           fate-mov-frag-encrypted \
           fate-mov-tenc-only-encrypted \
           fate-mov-3elist-encrypted-kid \
           fate-mov-frag-encrypted-kid \
           fate-mov-tenc-only-encrypted-kid \
           fate-mov-frag-overlap \
           fate-mov-neg-firstpts-discard-frames \

FATE_MOV-$(call FRAMEMD5, MOV, H264, FPS_FILTER) += fate-mov-stream-shorter-than-movie \

FATE_MOV-$(call FRAMEMD5, MOV, MPEG4) += fate-mov-invalid-elst-entry-count \

FATE_MOV-$(call FRAMEMD5, MOV, HEVC) += fate-mov-ibi-elst-starts-b \
           fate-mov-elst-ends-betn-b-and-i \

FATE_MOV_REMUX-$(call REMUX, MP4 MOV) += fate-mov-gpmf-remux \

FATE_MOV_REMUX-$(call REMUX, MP4 WAV) += fate-mov-pcm-remux \

FATE_MOV_FFPROBE-$(call FRAMEMD5, MOV, H264, H264_PARSER) += fate-mov-neg-firstpts-discard \
                   fate-mov-neg-firstpts-discard-vorbis \
                   fate-mov-aac-2048-priming \
                   fate-mov-zombie \
                   fate-mov-init-nonkeyframe \
                   fate-mov-displaymatrix \
                   fate-mov-read-amve \
                   fate-mov-spherical-mono \
                   fate-mov-guess-delay-1 \
                   fate-mov-guess-delay-2 \
                   fate-mov-guess-delay-3 \
                   fate-mov-mp4-with-mov-in24-ver \
                   fate-mov-mime-codecstring \
                   fate-mov-t35-cdsc-track \
                   fate-mov-t35-rndr-track \

FATE_MOV_FFPROBE-$(call FRAMEMD5, MOV, MPEG4, H264_PARSER) += fate-mov-mp4-extended-atom \

FATE_MOV_FFPROBE-$(call DEMDEC, MOV, HEVC) += fate-mov-dovi-hvce-mp4-read

FATE_MOV_FFPROBE-$(call DEMDEC, MOV, H264) += fate-mov-vfr-bframes-duration

# vpcC set to 3/3/3, with no colr box
FATE_MOV_FFPROBE-$(call DEMDEC, MOV, VP9) += fate-mov-vpcc-reserved-color-tags
fate-mov-vpcc-reserved-color-tags: CMD = probe -v error \
    -show_entries stream=color_primaries,color_transfer,color_space -of default=nw=1 \
    $(TARGET_SAMPLES)/mov/vpcc-reserved-color-tags.mp4

FATE_MOV-$(call DEMDEC, MOV, RAWVIDEO) += fate-mov-uncv-rgb24 \
                                         fate-mov-uncv-gray8
fate-mov-uncv-rgb24: CMD = framecrc -i $(TARGET_SAMPLES)/mov/uncv-rgb24.mp4
fate-mov-uncv-gray8: CMD = framecrc -i $(TARGET_SAMPLES)/mov/uncv-gray8.mp4

# A 3GPP AMR sample holding several frames is split into 160-sample frames.
FATE_MOV-$(call DEMMUX, MOV, FRAMECRC, AMR_PARSER PIPE_PROTOCOL) += fate-mov-amr-multiframe
fate-mov-amr-multiframe: CMD = framecrc -i $(TARGET_SAMPLES)/mov/amr-multiframe.3gp -c copy

# End the first edit halfway through the sixth parsed frame. The second
# edit starts on the next 3GPP sample, at media time 2400.
FATE_MOV_FFPROBE-$(call DEMDEC, MOV, AMRNB, AMR_PARSER) += fate-mov-amr-edits
fate-mov-amr-edits: CMD = src="$(SAMPLES)/mov/amr-multiframe.3gp" && \
    tmp="$$outfile.3gp" && cleanfiles="$$cleanfiles $$tmp" && \
    { dd if="$$src" bs=1 count=697 2>/dev/null && \
      printf "\000\001\000\000\000\000\003\040\000\000\011\140" && \
      dd if="$$src" bs=1 skip=697 2>/dev/null; } > "$$tmp" && \
    patch_bytes "$$tmp" 452 "\113" && patch_bytes "$$tmp" 483 "\006\220" && \
    patch_bytes "$$tmp" 568 "\327" && patch_bytes "$$tmp" 603 "\006\220" && \
    patch_bytes "$$tmp" 668 "\060" && patch_bytes "$$tmp" 676 "\050" && \
    patch_bytes "$$tmp" 688 "\002\000\000\003\160" && \
    probe -v error -show_entries frame=pts,nb_samples -of csv=p=0 "$$(target_path "$$tmp")"

# Qclp with a version 0 sound description, no frame size stored;
# 30 packets cross the first 25-packet chunk
FATE_MOV-$(call DEMMUX, MOV, FRAMECRC, PIPE_PROTOCOL) += fate-mov-qclp-stsd-v0
fate-mov-qclp-stsd-v0: CMD = framecrc -i $(TARGET_SAMPLES)/mov/clip43qt3-hi.mov -map 0:a -c copy -frames:a 30

FATE_MOV_FFPROBE-$(CONFIG_MOV_DEMUXER) += fate-ffprobe-stream-entries-tmcd \
                                       fate-ffprobe-group-stream-entries-tmcd \
                                       fate-ffprobe-show-groups-tmcd

fate-ffprobe-stream-entries-tmcd: CMD = probe -v error -select_streams v:0 \
    -show_entries stream=index -of compact $(TARGET_SAMPLES)/mov/fcp_export8-236.mov
fate-ffprobe-group-stream-entries-tmcd: CMD = probe -v error -select_streams v:0 \
    -show_entries stream_group_stream=index -of compact $(TARGET_SAMPLES)/mov/fcp_export8-236.mov
fate-ffprobe-show-groups-tmcd: CMD = probe -v error -select_streams v:0 -show_stream_groups \
    -show_entries stream_group=:stream_group_disposition=:stream_group_tags=:stream_group_components=:stream_group_stream_disposition=:stream_group_stream_tags=:stream_group_stream_side_data=:stream=index \
    -of compact $(TARGET_SAMPLES)/mov/fcp_export8-236.mov

# Start the first tmcd edit 275 ticks (2.75 frames) into its sample.
FATE_MOV_FFPROBE-$(call ALLYES, MOV_DEMUXER FILE_PROTOCOL) += fate-mov-tmcd-edit
fate-mov-tmcd-edit: CMD = tmp="$$outfile.mov" && cleanfiles="$$cleanfiles $$tmp" && \
    cp "$(SAMPLES)/mov/fcp_export8-236.mov" "$$tmp" && patch_bytes "$$tmp" 2047 "\001\023" && \
    probe -v error -nofind_stream_info -select_streams v:0 -show_entries stream_tags=timecode -of compact "$$(target_path "$$tmp")"

# The two-channel sample entry alone says nothing about the decoded layout.
FATE_MOV_FFPROBE-$(call ALLYES, MOV_DEMUXER FILE_PROTOCOL) += fate-mov-aac-probe-free-channels
fate-mov-aac-probe-free-channels: CMD = \
    probe -v error -nofind_stream_info -select_streams a:0 -show_entries stream=channels -of compact $(TARGET_SAMPLES)/mov/440hz-10ms.m4a && \
    probe -v error -nofind_stream_info -select_streams a:0 -show_entries stream=channels -of compact $(TARGET_SAMPLES)/aac/CT_DecoderCheck/sbr_bc-ps_bc.mp4 && \
    probe -v error -nofind_stream_info -select_streams a:0 -show_entries stream=channels -of compact $(TARGET_SAMPLES)/aac/al22_chCfg0PCE_44.mp4

FATE_MOV_FASTSTART = fate-mov-faststart-4gb-overflow \

# Read a later fragment before inserting the earlier fragment's sample index,
# then seek back across both. All timestamps and sample durations are valid.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, COLOR_FILTER SETPTS_FILTER MPEG4_ENCODER \
                                      MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-frag-index-seek
fate-mov-frag-index-seek: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex color=c=black:s=2x2:r=1,setpts=N*N \
    -frames:v 15 -fps_mode vfr -c:v mpeg4 -g 5 -bf 0 -q:v 2 -threads 1 \
    -flags +bitexact -fflags +bitexact \
    -movflags empty_moov+frag_keyframe+default_base_moof+global_sidx -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -select_streams v \
    -read_intervals 110%+\#1,30%+\#3,0%+\#15 \
    -show_entries packet=pts,dts,duration,size,pos -of compact" mp4

FATE_SAMPLES_FFMPEG += $(FATE_MOV-yes) $(FATE_MOV_REMUX-yes)
FATE_SAMPLES_FFPROBE += $(FATE_MOV_FFPROBE-yes)
FATE_SAMPLES_FASTSTART += $(FATE_MOV_FASTSTART)

# Make sure we handle edit lists correctly in normal cases.
fate-mov-1elist-noctts: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/mov-1elist-noctts.mov
fate-mov-1elist-1ctts: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/mov-1elist-1ctts.mov
fate-mov-3elist: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/mov-3elist.mov
fate-mov-3elist-1ctts: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/mov-3elist-1ctts.mov

# Edit list with encryption
fate-mov-3elist-encrypted: CMD = framemd5 -decryption_key 12345678901234567890123456789012 -i $(TARGET_SAMPLES)/mov/mov-3elist-encrypted.mov

# Fragmented encryption with senc boxes in movie fragments.
fate-mov-frag-encrypted: CMD = framemd5 -decryption_key 12345678901234567890123456789012 -i $(TARGET_SAMPLES)/mov/mov-frag-encrypted.mp4

# Full-sample encryption and constant IV using only tenc atom (no senc/saio/saiz).
fate-mov-tenc-only-encrypted: CMD = framemd5 -decryption_key 12345678901234567890123456789012 -i $(TARGET_SAMPLES)/mov/mov-tenc-only-encrypted.mp4

# Edit list with encryption, using the decryption_keys option.
fate-mov-3elist-encrypted-kid: CMD = framemd5 -decryption_keys 12345678901234567890123456789012=12345678901234567890123456789012 -i $(TARGET_SAMPLES)/mov/mov-3elist-encrypted.mov

# Fragmented encryption with senc boxes in movie fragments, using the decryption_keys option.
fate-mov-frag-encrypted-kid: CMD = framemd5 -decryption_keys abba271e8bcf552bbd2e86a434a9a5d9=12345678901234567890123456789012 -i $(TARGET_SAMPLES)/mov/mov-frag-encrypted.mp4

# Full-sample encryption and constant IV using only tenc atom (no senc/saio/saiz), using the decryption_keys option.
fate-mov-tenc-only-encrypted-kid: CMD = framemd5 -decryption_keys abba271e8bcf552bbd2e86a434a9a5d9=12345678901234567890123456789012 -i $(TARGET_SAMPLES)/mov/mov-tenc-only-encrypted.mp4

# Makes sure that the CTTS is also modified when we fix avindex in mov.c while parsing edit lists.
fate-mov-elist-starts-ctts-2ndsample: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/mov-elist-starts-ctts-2ndsample.mov

# Makes sure that we handle edit lists ending on a B-frame correctly.
# The last frame in decoding order which is B-frame should be output, but the last but-one P-frame shouldn't be
# output.
fate-mov-1elist-ends-last-bframe: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/mov-1elist-ends-last-bframe.mov

# Makes sure that we handle timestamps of packets in case of multiple edit lists with one of them ending on a B-frame correctly.
fate-mov-2elist-elist1-ends-bframe: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/mov-2elist-elist1-ends-bframe.mov

# Makes sure that if edit list ends on a B-frame but before the I-frame, then we output the B-frame but discard the I-frame.
fate-mov-elst-ends-betn-b-and-i: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/elst_ends_betn_b_and_i.mp4

# Makes sure that we handle edit lists and start padding correctly.
FATE_MOV_FFMPEG_SAMPLES-$(call FRAMEMD5, MOV, AAC, ARESAMPLE_FILTER) \
                            += fate-mov-440hz-10ms
fate-mov-440hz-10ms: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/440hz-10ms.m4a -af aresample

# Makes sure that we handle invalid edit list entry count correctly.
fate-mov-invalid-elst-entry-count: CMD = framemd5 -idct simple -flags +bitexact -i $(TARGET_SAMPLES)/mov/invalid_elst_entry_count.mov

# Makes sure that 1st key-frame is picked when,
#    i) One B-frame between 2 key-frames
#   ii) Edit list starts on B-frame.
#  iii) Both key-frames have their DTS < edit list start
# i.e.  Pts Order: I-B-I
fate-mov-ibi-elst-starts-b: CMD = framemd5 -flags +bitexact -i $(TARGET_SAMPLES)/mov/mov_ibi_elst_starts_b.mov

# Makes sure that we handle overlapping framgments
fate-mov-frag-overlap: CMD = framemd5 -i $(TARGET_SAMPLES)/mov/frag_overlap.mp4

fate-mov-mp4-frag-flush: CMD = md5 -f lavfi -i color=blue,format=rgb24,trim=duration=0.04 -f lavfi -i anullsrc,aformat=s16,atrim=duration=2 -c:v png -c:a pcm_s16le -movflags +empty_moov+hybrid_fragmented -frag_duration 1000000 -frag_interleave 1 -bitexact -f mp4
fate-mov-mp4-frag-flush: CMP = oneline
fate-mov-mp4-frag-flush: REF = 23006f7699c8ec31c680b7d40b09b7b5
FATE_MOV_FFMPEG-$(call ALLYES, LAVFI_INDEV COLOR_FILTER FORMAT_FILTER TRIM_FILTER \
                               ANULLSRC_FILTER AFORMAT_FILTER ATRIM_FILTER        \
                               WRAPPED_AVFRAME_DECODER PCM_S16LE_DECODER PCM_S16BE_DECODER \
                               PNG_ENCODER PCM_S16LE_ENCODER MP4_MUXER) += fate-mov-mp4-frag-flush

# Makes sure that we pick the right frames according to edit list when there is no keyframe with PTS < edit list start.
# For example, when video starts on a B-frame, and edit list starts on that B-frame too.
# GOP structure : B B I in presentation order.
FATE_MOV_FFMPEG_SAMPLES-$(call FRAMEMD5, MOV, AAC_FIXED H264, ARESAMPLE_FILTER) \
                            += fate-mov-bbi-elst-starts-b
fate-mov-bbi-elst-starts-b: CMD = framemd5 -flags +bitexact -acodec aac_fixed -i $(TARGET_SAMPLES)/h264/twofields_packet.mp4 -af aresample

# Makes sure that the stream start_time is not negative when the first packet is a DISCARD packet with negative timestamp.
fate-mov-neg-firstpts-discard: CMD = probe -show_entries stream=start_time $(TARGET_SAMPLES)/mov/mov_neg_first_pts_discard.mov

# Makes sure that the VORBIS audio stream start_time is not negative when the first few packets are DISCARD packets
# with negative timestamps (skip_samples is not set for Vorbis, so ffmpeg computes start_time as negative if not specified by demuxer).
fate-mov-neg-firstpts-discard-vorbis: CMD = probe -show_entries stream=start_time $(TARGET_SAMPLES)/mov/mov_neg_first_pts_discard_vorbis.mp4

# Makes sure that expected frames are generated for mov_neg_first_pts_discard.mov with -fps_mode cfr
fate-mov-neg-firstpts-discard-frames: CMD = framemd5 -flags +bitexact -i $(TARGET_SAMPLES)/mov/mov_neg_first_pts_discard.mov -fps_mode cfr

# Makes sure that no frame is dropped/duplicated with fps filter due to start_time / duration miscalculations.
fate-mov-stream-shorter-than-movie: CMD = framemd5 -flags +bitexact -i $(TARGET_SAMPLES)/mov/mov_stream_shorter_than_movie.mov -vf fps=fps=24 -an

fate-mov-aac-2048-priming: CMD = probe -show_packets -print_format compact $(TARGET_SAMPLES)/mov/aac-2048-priming.mov

# stts leaves the 43 padding samples out of the last packet, or splits them with
# the packet before it. The disc subtitle makes room for one or two iTunSMPB atoms.
MOV_AAC_ITUNSMPB = $(addprefix fate-mov-aac-itunsmpb-,short split timescale duplicate replace namespace)
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, ANULLSRC_FILTER ATRIM_FILTER ARESAMPLE_FILTER ASETPTS_FILTER AAC_ENCODER \
                                      AAC_DECODER MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += $(MOV_AAC_ITUNSMPB)
$(MOV_AAC_ITUNSMPB): SMPB_SAMPLES = 2005
fate-mov-aac-itunsmpb-split: SMPB_SAMPLES = 2024
fate-mov-aac-itunsmpb-split: SMPB_SHIFT = ,asetpts=PTS-19*N/1024
$(addprefix fate-mov-aac-itunsmpb-,timescale duplicate namespace): SMPB_SAMPLES = 2048
# Double the mdhd timescale, duration and stts delta, leaving the sample counts unchanged.
fate-mov-aac-itunsmpb-timescale: SMPB_CLOCK = patch_bytes "$$tmp" $$((size - 574)) "\000\001\167\000\000\000\030\000" && \
    patch_bytes "$$tmp" $$((size - 303)) "\000\000\010\000" &&
fate-mov-aac-itunsmpb-timescale: SMPB_SHOW = :stream=time_base
SMPB_ATOM = \000\000\000\164----\000\000\000\034mean\000\000\000\000com.apple.iTunes\000\000\000\024name\000\000\000\000iTunSMPB\000\000\000\074data\000\000\000\001\000\000\000\000 00000000
SMPB_TAG = $(SMPB_ATOM) 00000400 0000002B 00000000000007D5
fate-mov-aac-itunsmpb-duplicate: SMPB_DUP = $(SMPB_ATOM) 00000400 00000056 00000000000007AA
fate-mov-aac-itunsmpb-replace: SMPB_SAMPLES = 1024
fate-mov-aac-itunsmpb-replace: SMPB_TAG = $(SMPB_ATOM) 00000400 00000056 0000000000000000
fate-mov-aac-itunsmpb-replace: SMPB_DUP = $(SMPB_ATOM) 00000000 0000002B 00000000000007D5
fate-mov-aac-itunsmpb-namespace: SMPB_TAG = $(subst com.apple.iTunes,org.example.smpb,$(SMPB_ATOM)) 00000400 00000056 00000000000007AA
fate-mov-aac-itunsmpb-namespace: SMPB_DUP = $(SMPB_ATOM) 00000400 0000002B 00000000000007D5
$(MOV_AAC_ITUNSMPB): REF = $(SRC_PATH)/tests/ref/fate/mov-aac-itunsmpb
fate-mov-aac-itunsmpb-replace fate-mov-aac-itunsmpb-timescale: REF = $(SRC_PATH)/tests/ref/fate/mov-$(@:fate-mov-%=%)
$(MOV_AAC_ITUNSMPB): CMD = tmp="$$outfile.mp4" && cleanfiles="$$cleanfiles $$tmp" && \
    ffmpeg -filter_complex anullsrc=r=48000:cl=mono,atrim=end_sample=$(SMPB_SAMPLES),aresample$(SMPB_SHIFT) \
        -c:a aac -bitexact -use_editlist 0 -metadata disc_subtitle=$$(printf %0$(if $(SMPB_DUP),156,40)d 0) -y "$$(target_path "$$tmp")" && \
    size=$$(wc -c < "$$tmp") && $(SMPB_CLOCK) \
    patch_bytes "$$tmp" $$((size - $(if $(SMPB_DUP),232,116))) "$(SMPB_TAG)$(SMPB_DUP)" && \
    probe -v error -show_entries frame=nb_samples:format_tags=iTunSMPB$(SMPB_SHOW) -of csv=p=0 "$$(target_path "$$tmp")"

# The container's priming and the pre-roll a seek needs are different things.
FATE_MOV_FFPROBE-$(call DEMDEC, MOV, AAC) += fate-mov-aac-2048-priming-preroll
fate-mov-aac-2048-priming-preroll: CMD = probe -show_entries stream=initial_padding,seek_preroll -print_format compact $(TARGET_SAMPLES)/mov/aac-2048-priming.mov

# Where a seek lands.
FATE_MOV_FFPROBE-$(call DEMDEC, MOV, AAC) += fate-mov-aac-2048-priming-seek-landing
fate-mov-aac-2048-priming-seek-landing: CMD = probe -seek_flags preroll -read_intervals 2.3%+\#3 -show_entries packet=pts,dts,duration -print_format compact $(TARGET_SAMPLES)/mov/aac-2048-priming.mov

# HE-AAC whose track clock is the core rate, half the output rate.
FATE_MOV_FFPROBE-$(call DEMDEC, MOV, AAC) += fate-mov-aac-he-core-rate-priming
fate-mov-aac-he-core-rate-priming: CMD = probe -show_entries stream=sample_rate,time_base,initial_padding -print_format compact $(TARGET_SAMPLES)/audiomatch/tones_fdkaac_44100_stereo_aac_he.m4a

# The edit starts 64 core ticks into the third packet.
FATE_MOV_FFPROBE-$(call DEMDEC, MOV, AAC) += fate-mov-aac-he-core-rate-mid-packet
fate-mov-aac-he-core-rate-mid-packet: CMD = probe -read_intervals %+\#3 -show_entries frame=pts,nb_samples -print_format compact $(TARGET_SAMPLES)/aac/sbr_edit_end.mp4

# Seeking into the stream must not drop samples to the container's priming.
FATE_MOV-$(call FRAMECRC, MOV, AAC, PCM_S16LE_ENCODER ARESAMPLE_FILTER VOLUME_FILTER) += fate-mov-aac-2048-priming-seek
fate-mov-aac-2048-priming-seek: CMD = framecrc -ss 2.3 -t 0.15 -i $(TARGET_SAMPLES)/mov/aac-2048-priming.mov -af volume=0,aresample -c:a pcm_s16le

# Dual-rate low-delay SBR ELD: check the output rate independently of edit-list trimming.
FATE_MOV-$(call DEMMUX, MOV, FRAMECRC, PIPE_PROTOCOL) += fate-mov-aac-eld-dual-rate
fate-mov-aac-eld-dual-rate: CMD = framecrc -nofind_stream_info -ignore_editlist 1 -i $(TARGET_SAMPLES)/mov/aac-eld-dual-rate.mp4 -c:a copy

# We need to disable threading for this test because of the packet and frame
# interleaving is threading dependent.
fate-mov-zombie: override THREADS = 1
fate-mov-zombie: CMD = probe -show_streams -show_packets -show_frames -print_format compact $(TARGET_SAMPLES)/mov/white_zombie_scrunch-part.mov

fate-mov-init-nonkeyframe: CMD = probe -show_packets -print_format compact -select_streams v $(TARGET_SAMPLES)/mov/mp4-init-nonkeyframe.mp4

fate-mov-displaymatrix: CMD = probe -show_entries stream=display_aspect_ratio,sample_aspect_ratio:stream_side_data_list -select_streams v -v 0 $(TARGET_SAMPLES)/mov/displaymatrix.mov

fate-mov-read-amve: CMD = probe -show_entries stream_side_data_list -select_streams v -v 0 $(TARGET_SAMPLES)/mov/amve.mov

fate-mov-spherical-mono: CMD = probe -show_entries stream_side_data_list -select_streams v -v 0 $(TARGET_SAMPLES)/mov/spherical.mov

fate-mov-dovi-hvce-mp4-read: CMD = probe -show_entries stream_side_data_list -select_streams v -v 0 $(TARGET_SAMPLES)/mov/dovi-p7-hvce.mp4

fate-mov-vfr-bframes-duration: CMD = probe -show_packets -show_entries packet=pts,dts,duration -print_format compact -select_streams v -v 0 $(TARGET_SAMPLES)/mov/vfr-7-12-1-sequence.mp4

fate-mov-gpmf-remux: CMD = md5 -i $(TARGET_SAMPLES)/mov/fake-gp-media-with-real-gpmf.mp4 -map 0 -c copy -fflags +bitexact -f mp4
fate-mov-gpmf-remux: CMP = oneline
fate-mov-gpmf-remux: REF = 79393b0ea470997c2a33984188b0b415

fate-mov-guess-delay-1: CMD = probe -show_entries stream=has_b_frames -select_streams v $(TARGET_SAMPLES)/h264/h264_3bf_nopyramid_nobsrestriction.mp4
fate-mov-guess-delay-2: CMD = probe -show_entries stream=has_b_frames -select_streams v $(TARGET_SAMPLES)/h264/h264_3bf_pyramid_nobsrestriction.mp4
fate-mov-guess-delay-3: CMD = probe -show_entries stream=has_b_frames -select_streams v $(TARGET_SAMPLES)/h264/h264_4bf_pyramid_nobsrestriction.mp4

fate-mov-faststart-4gb-overflow: CMD = run tools/qt-faststart$(EXESUF) $(TARGET_SAMPLES)/mov/faststart-4gb-overflow.mov $(TARGET_PATH)/faststart-4gb-overflow-output.mov > /dev/null ; do_md5sum faststart-4gb-overflow-output.mov | cut -d " " -f1 ; rm faststart-4gb-overflow-output.mov
fate-mov-faststart-4gb-overflow: CMP = oneline
fate-mov-faststart-4gb-overflow: REF = bc875921f151871e787c4b4023269b29

fate-mov-mp4-with-mov-in24-ver: CMD = probe -show_entries stream=codec_name -select_streams 1 $(TARGET_SAMPLES)/mov/mp4-with-mov-in24-ver.mp4

fate-mov-mp4-extended-atom: CMD = probe -show_packets -print_format compact -select_streams v $(TARGET_SAMPLES)/mov/extended_atom_size_probe

fate-mov-mime-codecstring: CMD = probe -show_entries stream=mime_codec_string -v 0 $(TARGET_SAMPLES)/mov/mov_stream_shorter_than_movie.mov

fate-mov-t35-cdsc-track: CMD = probe -show_entries stream_group=index,id,nb_streams,type:stream_group_stream=index,id,codec_name,codec_type,codec_tag_string,extradata_size $(TARGET_SAMPLES)/mov/mov-t35-cdsc-track.mp4

fate-mov-t35-rndr-track: CMD = probe -show_entries stream_group=index,id,nb_streams,type:stream_group_stream=index,id,codec_name,codec_type,codec_tag_string,extradata_size $(TARGET_SAMPLES)/mov/mov-t35-rndr-track.mp4

# QuickTime FLAC uses a version 1 or 2 sound description and dfLa inside wave.
FATE_MOV_FFMPEG_FFPROBE-$(call ENCDEC, FLAC, MOV, LAVFI_INDEV AEVALSRC_FILTER ARESAMPLE_FILTER PCM_F64$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER PCM_S16LE_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-mov-flac-stereo fate-mov-flac-multichannel fate-mov-flac-7.1
fate-mov-flac-stereo: FLAC_SRC = 0.1*sin(440*2*PI*t)|0.2*sin(660*2*PI*t):s=48000
fate-mov-flac-multichannel: FLAC_SRC = 0.1|0.2|0.3|0.4|0.5|0.6:c=FL+FR+FC+LFE+TFL+TFR:s=96000
fate-mov-flac-7.1: FLAC_SRC = 0.1|0.2|0.3|0.4|0.5|0.6|0.7|0.8:c=7.1:s=48000
fate-mov-flac-stereo fate-mov-flac-multichannel fate-mov-flac-7.1: CMD = transcode lavfi "aevalsrc=$(FLAC_SRC):d=0.1" mov \
    "-auto_conversion_filters -c:a flac -sample_fmt s16" "-c:a pcm_s16le" \
    "-show_entries stream=codec_name,codec_tag_string,sample_rate,channels,channel_layout,bits_per_raw_sample"

FATE_MOV_FFMPEG_FFPROBE-$(call ENCDEC, FLAC, MP4 MOV, LAVFI_INDEV AEVALSRC_FILTER ARESAMPLE_FILTER PCM_F64$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER PCM_S16LE_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-mov-mp4-flac
fate-mov-mp4-flac: CMD = transcode lavfi "aevalsrc=0.1|0.2:s=48000:d=0.1" mp4 \
    "-auto_conversion_filters -c:a flac -sample_fmt s16" "-c:a pcm_s16le" \
    "-show_entries stream=codec_name,codec_tag_string,sample_rate,channels,channel_layout,bits_per_raw_sample"

FATE_MOV_FFMPEG-$(call ENCDEC, FLAC, MOV, LAVFI_INDEV AEVALSRC_FILTER ARESAMPLE_FILTER PCM_F64$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER PCM_S16LE_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-mov-flac-fragmented
fate-mov-flac-fragmented: CMD = transcode lavfi "aevalsrc=0.1|0.2:s=96000:d=0.055" mov \
    "-auto_conversion_filters -c:a flac -sample_fmt s16 -frame_size 1024 -frag_duration 12500" "-c:a pcm_s16le"

# Without an edit list, the end of an Opus stream is trimmed by shortening the
# last sample, here from 960 to 168.
FATE_MOV_FFMPEG-$(call REMUX, MP4 MOV, OPUS_ENCODER LAVFI_INDEV PCM_U8_DECODER ANULLSRC_FILTER ARESAMPLE_FILTER) += fate-mov-mp4-opus-trim
fate-mov-mp4-opus-trim: CMD = transcode lavfi "anullsrc=r=48000:cl=stereo:d=0.021" mp4 "-auto_conversion_filters -c:a opus -strict -2 -use_editlist 0" "-c copy"

# Each fragment has a roll group, that counts the packets of the one before.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, MPEGTS_DEMUXER OPUS_PARSER) += fate-mov-mp4-opus-frag-roll
fate-mov-mp4-opus-frag-roll: CMD = transcode mpegts $(TARGET_SAMPLES)/opus/test-8-7.1.opus-small.ts mp4 \
    "-map 0:a -c copy -frames:a 10 -frag_duration 100000 -movflags +delay_moov" "-c copy"

# MOV uses a Core Audio cookie in wave instead of the MP4 dOps box.
FATE_MOV_FFMPEG_FFPROBE-$(call REMUX, MOV MOV, OPUS_ENCODER LAVFI_INDEV PCM_U8_DECODER ANULLSRC_FILTER ARESAMPLE_FILTER) += fate-mov-opus-wave
fate-mov-opus-wave: CMD = transcode lavfi "anullsrc=r=48000:cl=stereo:d=0.021" mov "-auto_conversion_filters -c:a opus -strict -2 -use_editlist 0" "-c copy" \
  "-show_entries stream=codec_tag_string,extradata_size:packet=duration:packet_side_data=side_data_type,discard_padding -of compact"

# Decrypt and check the trim, then probe without a key and check that
# ciphertext does not produce discard padding.
FATE_MOV_FFMPEG_FFPROBE-$(call REMUX, MP4 MOV, OPUS_ENCODER LAVFI_INDEV PCM_U8_DECODER ANULLSRC_FILTER ARESAMPLE_FILTER) += fate-mov-mp4-opus-cenc-trim
fate-mov-mp4-opus-cenc-trim: CMD = transcode lavfi "anullsrc=r=48000:cl=stereo:d=0.021" mp4 "-auto_conversion_filters -c:a opus -strict -2 -use_editlist 0 -encryption_scheme cenc-aes-ctr -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff" "-c copy" \
  "-nofind_stream_info -show_entries packet=duration:packet_side_data=side_data_type,discard_padding -of compact" "" "-decryption_key 00112233445566778899aabbccddeeff"

# Same trim for DTS, whose 512-sample last frame is shortened to 496.
FATE_MOV_FFMPEG-$(call REMUX, MP4 MOV, DCA_ENCODER LAVFI_INDEV PCM_U8_DECODER ANULLSRC_FILTER ARESAMPLE_FILTER) += fate-mov-mp4-dts-trim
fate-mov-mp4-dts-trim: CMD = transcode lavfi "anullsrc=r=48000:cl=mono:d=0.021" mp4 "-auto_conversion_filters -c:a dca -strict -2 -use_editlist 0" "-c copy"

# Same trim for IMA ADPCM, whose 64-sample last frame is shortened to 48.
FATE_MOV_FFMPEG-$(call REMUX, MOV, ADPCM_IMA_QT_ENCODER LAVFI_INDEV PCM_U8_DECODER ANULLSRC_FILTER ARESAMPLE_FILTER) += fate-mov-adpcm-ima-qt-trim
fate-mov-adpcm-ima-qt-trim: CMD = transcode lavfi "anullsrc=r=48000:cl=mono:d=0.021" mov "-auto_conversion_filters -c:a adpcm_ima_qt -use_editlist 0" "-c copy"

# Same trim for G.723.1, whose 240-sample frame is shortened to 168.
FATE_MOV_FFMPEG-$(call REMUX, MOV, G723_1_ENCODER LAVFI_INDEV PCM_U8_DECODER ANULLSRC_FILTER ARESAMPLE_FILTER) += fate-mov-g723_1-trim
fate-mov-g723_1-trim: CMD = transcode lavfi "anullsrc=r=8000:cl=mono:d=0.021" mov "-auto_conversion_filters -c:a g723_1 -use_editlist 0" "-c copy"

# The last E-AC-3 frame is only complete at the end of the stream. The parser
# gives it the duration its trim needs, also when it is the only frame.
FATE_MOV_FFMPEG-$(call REMUX, MOV, EAC3_ENCODER AC3_PARSER LAVFI_INDEV PCM_U8_DECODER ANULLSRC_FILTER ARESAMPLE_FILTER) += fate-mov-eac3-last-frame-trim
fate-mov-eac3-last-frame-trim: CMD = transcode lavfi "anullsrc=r=48000:cl=mono:d=0.021" mov "-auto_conversion_filters -c:a eac3" "-c copy"

# Remux a dec3 with the wrong service type and missing JOC signaling.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, EAC3_DEMUXER AC3_PARSER MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-eac3-dec3
fate-mov-eac3-dec3: CLEANFILES = tests/data/mov-eac3-dec3.mp4
fate-mov-eac3-dec3: CMD = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_SAMPLES)/eac3/coupling_aht.ec3 -c:a copy -frames:a 1 -fflags +bitexact -y" \
    "$(FFMPEG) -nostdin -v error -c:a copy -y $(TARGET_PATH)/tests/data/mov-eac3-dec3.mp4 -i" mp4 2052 "\\057\\000\\000\\000" && \
    probe -v error -show_data -show_entries stream=extradata -of compact "$$target_tmpfile" && \
    probe -v error -show_data -show_entries stream=extradata -of compact $(TARGET_PATH)/tests/data/mov-eac3-dec3.mp4

# Same trim for Vorbis, whose last 1024-sample packet is shortened to 1008.
FATE_MOV_FFMPEG-$(call REMUX, MP4 MOV, VORBIS_ENCODER LAVFI_INDEV PCM_U8_DECODER ANULLSRC_FILTER ARESAMPLE_FILTER) += fate-mov-mp4-vorbis-trim
fate-mov-mp4-vorbis-trim: CMD = transcode lavfi "anullsrc=r=48000:cl=stereo:d=0.021" mp4 "-auto_conversion_filters -c:a vorbis -strict -2 -use_editlist 0" "-c copy"

# The 16-bit sample-entry rate is halved. Trim at the Vorbis header rate
# even before probing can recover it from the decoder.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, ANULLSRC_FILTER ARESAMPLE_FILTER LAVFI_INDEV PCM_U8_DECODER \
    VORBIS_ENCODER MP4_MUXER MOV_DEMUXER VORBIS_DECODER FILE_PROTOCOL) += fate-mov-vorbis-high-rate-trim
fate-mov-vorbis-high-rate-trim: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -f lavfi -i anullsrc=r=96000:cl=stereo:d=0.021 \
    -c:a vorbis -strict -2 -movie_timescale 96000 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info -show_entries stream=sample_rate:frame=nb_samples -of compact" mp4

# The second Vorbis description starts with a short block followed by a long
# block. Keep 476 of the resulting 576 samples.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, OGG_DEMUXER SETTS_BSF MP4_MUXER MOV_DEMUXER VORBIS_DECODER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-vorbis-stsd-trim
fate-mov-vorbis-stsd-trim: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_SAMPLES)/ogg-vorbis/chained-meta.ogg -c:a copy -frames:a 5 \
    -bsf:a setts=duration=DURATION-100*eq(N\\,4) -movie_timescale 44100 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -show_entries frame=pts,nb_samples -of compact" mp4

# Opus on a 1 kHz track clock: a full 120-sample last packet rounds to 2 ticks
# and must not be trimmed, a last packet shortened to 1 tick must be.
# On a 32 kHz clock, a full 960-sample last packet shortened from 640 ticks to
# 639 must be trimmed.
# Three full 64-sample IMA ADPCM blocks at 48 kHz on a 1 kHz clock, with
# durations rounded to 1, 2 and 1 ticks, must not be trimmed.
FATE_MOV_FFMPEG_SAMPLES-$(call DEMMUX, MOV, FRAMECRC, PIPE_PROTOCOL) += fate-mov-opus-timescale1000-full \
                                                                      fate-mov-opus-timescale1000-trim \
                                                                      fate-mov-opus-timescale32000-trim \
                                                                      fate-mov-ima-timescale1000-full
fate-mov-opus-timescale1000-full: CMD = framecrc -i $(TARGET_SAMPLES)/mov/opus-timescale1000-full.mp4 -c copy
fate-mov-opus-timescale1000-trim: CMD = framecrc -i $(TARGET_SAMPLES)/mov/opus-timescale1000-trim.mp4 -c copy
fate-mov-opus-timescale32000-trim: CMD = framecrc -i $(TARGET_SAMPLES)/mov/opus-timescale32000-trim.mp4 -c copy
fate-mov-ima-timescale1000-full: CMD = framecrc -i $(TARGET_SAMPLES)/mov/ima-timescale1000-full.mov -c copy

# Seek with the pre-roll in H.264 with intra refresh: the key sample before
# the target is a recovery point, the pictures decoded from it are whole 21
# reference pictures later, after the target. A seek that lands on the
# recovery point before it starts the output at the target.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, H264_DEMUXER H264_PARSER H264_DECODER EXTRACT_EXTRADATA_BSF RAWVIDEO_ENCODER) \
                          += fate-mov-mp4-h264-intra-refresh-seek
fate-mov-mp4-h264-intra-refresh-seek: CMD = transcode h264 $(TARGET_SAMPLES)/h264/intra_refresh.h264 mp4 "-c copy" "-frames:v 5" "" "" "-seek_flags preroll -ss 4.5"

# The same seek with a recovery point SEI over 4096 bytes.
FATE_MOV_SEI_USER_DATA := 0123456789abcdef
$(foreach n,1 2 3 4 5 6 7 8,$(eval FATE_MOV_SEI_USER_DATA := $(FATE_MOV_SEI_USER_DATA)$(FATE_MOV_SEI_USER_DATA)))
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, H264_DEMUXER H264_PARSER H264_DECODER EXTRACT_EXTRADATA_BSF H264_METADATA_BSF RAWVIDEO_ENCODER) \
                          += fate-mov-mp4-h264-intra-refresh-seek-large-sei
fate-mov-mp4-h264-intra-refresh-seek-large-sei: CMD = transcode h264 $(TARGET_SAMPLES)/h264/intra_refresh.h264 mp4 "-c copy -bsf:v h264_metadata=sei_user_data=dc45e9bde2d19e43dc45e9bde2d19e43+$(FATE_MOV_SEI_USER_DATA)" "-frames:v 2" "" "" "-seek_flags preroll -ss 4.5"

# Dropping non-key packets must retain each key packet's composition offset.
FATE_MOV_FFMPEG-$(call REMUX, MP4 MOV, MPEG4_ENCODER MPEG4_DECODER LAVFI_INDEV TESTSRC2_FILTER WRAPPED_AVFRAME_DECODER) \
                += fate-mov-mp4-discard-nonkey-timing
fate-mov-mp4-discard-nonkey-timing: CMD = transcode lavfi "testsrc2=s=64x64:r=25:d=0.48" mp4 \
    "-c:v mpeg4 -g 4 -bf 2" "-map 0:v -c copy" "" "" "-copyts -nofind_stream_info -discard:v nokey"

# The same seek with two copies of the video track, to check that the second
# track lands on the same key sample as the first one.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, H264_DEMUXER H264_PARSER H264_DECODER EXTRACT_EXTRADATA_BSF RAWVIDEO_ENCODER) \
                          += fate-mov-mp4-h264-intra-refresh-seek-two-tracks
fate-mov-mp4-h264-intra-refresh-seek-two-tracks: CMD = transcode h264 $(TARGET_SAMPLES)/h264/intra_refresh.h264 mp4 "-map 0:v -map 0:v -c copy" "-map 0:v:1 -frames:v 2" "-seek_flags preroll -read_intervals 4.5%+\#4 -show_entries packet=stream_index,pts,flags -print_format compact" "" "-seek_flags preroll -ss 4.5"

# The same with B-frames: both tracks land on the 4.2 s key sample.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV) \
                          += fate-mov-mp4-h264-bframes-seek-two-tracks
fate-mov-mp4-h264-bframes-seek-two-tracks: CMD = transcode mov $(TARGET_SAMPLES)/mov/buck480p30_na.mp4 mp4 "-t 5 -map 0:v -map 0:v -c copy" "-map 0:v:1 -c copy -frames:v 1" "-seek_flags preroll -read_intervals 4.5%+\#4 -show_entries packet=stream_index,pts,flags -print_format compact"

# A backward seek just before 0.24 s must not round up to the secondary key.
FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MPEG4, MP4 MOV, LAVFI_INDEV TESTSRC2_FILTER WRAPPED_AVFRAME_DECODER) \
                        += fate-mov-mp4-seek-mixed-timescales
fate-mov-mp4-seek-mixed-timescales: CMD = transcode lavfi "testsrc2=s=64x64:r=25:d=0.48" mp4 \
    "-map 0:v -map 0:v -c:v mpeg4 -g:v:0 4 -bf:v:0 1 -g:v:1 6 -bf:v:1 2 -enc_time_base:v:0 1/64000 -enc_time_base:v:1 1/16000" \
    "-map 0:v:1 -c copy -frames:v 1" \
    "-read_intervals 0.239999%+\#4 -show_entries packet=stream_index,pts,dts,flags -print_format compact"

# The key at 4.48 s still falls in the subtitle ending at 4.5 s.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call DEMMUX, MOV, MP4, LAVFI_INDEV COLOR_FILTER WRAPPED_AVFRAME_DECODER \
    MPEG4_ENCODER SRT_DEMUXER SUBRIP_DECODER MOVTEXT_ENCODER) += fate-mov-seek-subtitle-rounding
fate-mov-seek-subtitle-rounding: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -f lavfi -i color=s=16x16:r=25:d=5 -i $(TARGET_SAMPLES)/sub/SubRip_capability_tester.srt \
    -t 5 -map 0:v -map 1:s -c:v mpeg4 -threads:v 1 -g 4 -bf 1 -c:s mov_text -time_base:s 1/10 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info -read_intervals 4.48%+\#1 \
    -show_entries packet=stream_index,pts,duration -of compact" mp4

# The video time base rounds 0.1596 s to a key at 0.160 s. The audio starts
# at the DTS of that key for both requests.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call TRANSCODE, MPEG4, MP4 MOV, LAVFI_INDEV TESTSRC2_FILTER WRAPPED_AVFRAME_DECODER AAC_DECODER) \
                        += fate-mov-seek-audio-rounding
fate-mov-seek-audio-rounding: CMD = transcode lavfi "testsrc2=s=64x64:r=25:d=1" mp4 \
    "-t 1 -map 0:v -map 1:a -c:v mpeg4 -bf:v 1 -g:v 4 -video_track_timescale 1000 -c:a copy" \
    "-map 0:v -c copy -frames:v 1" \
    "-read_intervals 0.159600%+\#3,0.160000%+\#3 -show_entries packet=stream_index,pts,dts -print_format compact" \
    "-i $(TARGET_SAMPLES)/h264/twofields_packet.mp4"

# The secondary key is in an intervening fragment that has not been read.
FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MPEG4, MP4 MOV, LAVFI_INDEV TESTSRC2_FILTER WRAPPED_AVFRAME_DECODER) \
                        += fate-mov-frag-seek-secondary-key
fate-mov-frag-seek-secondary-key: CMD = transcode lavfi "testsrc2=s=48x32:r=25:d=2" mp4 \
    "-map 0:v -map 0:v -c:v mpeg4 -threads:v 1 -g:v:0 4 -bf:v:0 2 -g:v:1 11 -bf:v:1 1 -movflags empty_moov+frag_keyframe" \
    "-map 0:v:1 -frames:v 5 -fps_mode passthrough" \
    "-nofind_stream_info -use_mfra_for dts -read_intervals 0.64%+\#4 -show_entries packet=stream_index,pts,dts,flags -of compact" \
    "" "-analyzeduration 1 -fpsprobesize 0 -probesize 32 -copyts -use_mfra_for dts -seek_timestamp 1 -ss 0.64"

# Both truns reference the first black frame (data_offset = -12 in the
# second trun). Replace the second mdat with free so the last moof reaches
# EOF without a following mdat. Both timestamps must still be returned.
FATE_MOV_FFMPEG_FFPROBE-$(call DEMMUX, MOV, MOV, COLOR_FILTER RAWVIDEO_ENCODER) += fate-mov-seek-final-moof
fate-mov-seek-final-moof: CMD = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex color=s=2x2:r=1:d=2 -pix_fmt rgb24 \
    -c:v rawvideo -threads:v 1 -fflags +bitexact -video_track_timescale 1 \
    -movflags empty_moov+frag_every_frame+default_base_moof -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info -use_mfra_for dts \
    -read_intervals 0% -show_entries packet=pts,pos -of csv=p=0" mov \
    893 "\0377\0377\0377\0364" 905 "free"

# Keep only the first and third primary tfra entries, filling the rest with
# a free box. Both seeks must read the middle fragment after the cached key.
FATE_MOV_FFMPEG_FFPROBE-$(call DEMMUX, MOV, MP4, COLOR_FILTER SPLIT_FILTER MPEG4_ENCODER) += fate-mov-seek-sparse-secondary
fate-mov-seek-sparse-secondary: CMD = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex color=s=2x2:r=25:d=0.4,split=2 \
    -c:v mpeg4 -threads:v 1 -g:v:0 4 -bf:v:0 2 -g:v:1 11 -bf:v:1 1 -flags +bitexact -fflags +bitexact \
    -movflags empty_moov+frag_keyframe+default_base_moof -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info -use_mfra_for pts -read_intervals 0.4%,0.4% \
    -show_entries packet=stream_index,pts,dts,pos,flags -of csv=p=0" mp4 \
    2274 "\\0076" 2294 "\\0002" 2320 "\\0024" 2328 "\\0007\\0275" 2336 "\\0144free"

# The audio starts at the DTS of the video key, two ticks of the video clock
# before its PTS.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call TRANSCODE, MPEG4, MP4 MOV, LAVFI_INDEV TESTSRC2_FILTER WRAPPED_AVFRAME_DECODER AAC_DECODER) \
                        += fate-mov-seek-aac-coarse-video-clock
fate-mov-seek-aac-coarse-video-clock: CMD = transcode lavfi "testsrc2=s=48x32:r=10:d=1" mp4 \
    "-t 1 -map 0:v -map 1:a -c:v mpeg4 -g:v 4 -bf:v 1 -video_track_timescale 10 -c:a copy" \
    "-map 0:v -c copy -frames:v 1" \
    "-read_intervals 0.8%+\#4 -show_entries packet=stream_index,pts,dts -of compact" \
    "-i $(TARGET_SAMPLES)/h264/twofields_packet.mp4"

# Seek both tracks to the same key sample despite the composition offsets.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, MOV_DEMUXER MP4_MUXER FILE_PROTOCOL) += fate-mov-mp4-ctts-seek-two-tracks
fate-mov-mp4-ctts-seek-two-tracks: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_SAMPLES)/h264/thezerotheorem-cut.mp4 -map 0:v -map 0:v -c copy -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -read_intervals 0.51%+\#2 -show_entries packet=stream_index,pts,flags -of compact" mp4

# The video picture starts decoding before its clipped presentation time.
# Use the presentation time to choose the companion audio edit.
# Frame threading can change the order in which the two decoders return frames.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, TESTSRC2_FILTER SINE_FILTER ARESAMPLE_FILTER \
                                      MPEG4_ENCODER MPEG4_DECODER ALAC_ENCODER ALAC_DECODER SETTS_BSF MP4_MUXER MOV_DEMUXER \
                                      FILE_PROTOCOL) += fate-mov-video-edit-seek-audio
# With two workers the first and last audio packets go to the same worker.
# The second video edit takes the place of the timecode reference.
fate-mov-video-edit-seek-audio: THREADS = 2
fate-mov-video-edit-seek-audio: CMD = cleanfiles="$$cleanfiles $$outfile.frames" && run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex testsrc2=s=32x32:r=2:d=3[v];sine=r=48000:d=3[a] -map [v] -map [a] \
    -c:v mpeg4 -bf 0 -g 1 -c:a alac -ar 48000 -threads 1 -flags +bitexact -fflags +bitexact \
    -movie_timescale 1000 -video_track_timescale 1000 -bsf:a setts=ts=TS+48000 -timecode 00:00:00:00 -write_tmcd 1 \
    -movflags +faststart -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -bitexact -threads $$threads -v error -read_intervals 0.1% -show_entries frame=media_type,pts,nb_samples -of csv=p=0" mp4 \
    247 "\\060" 255 "\\050" 267 "\\002" \
    268 "\\000\\000\\000\\144\\000\\000\\000\\000\\000\\001\\000\\000\\000\\000\\000\\144\\000\\000\\003\\266\\000\\001\\000\\000\\000\\000\\000\\010free" \
    938 "\\000\\000\\000\\144\\000\\000\\000\\000\\000\\001\\000\\000\\000\\000\\000\\144\\000\\000\\273\\200\\000\\001\\000\\000" > "$$outfile.frames" && \
    grep -v "^audio," "$$outfile.frames" && grep "^audio," "$$outfile.frames"

# A reordered video track without an edit can land on PTS after an audio cut.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, TESTSRC2_FILTER SINE_FILTER ARESAMPLE_FILTER \
                                      MPEG2VIDEO_ENCODER MPEG2VIDEO_DECODER ALAC_ENCODER ALAC_DECODER SETTS_BSF MP4_MUXER MOV_DEMUXER \
                                      FILE_PROTOCOL) += fate-mov-video-unedited-seek-audio
fate-mov-video-unedited-seek-audio: CMD = cleanfiles="$$cleanfiles $$outfile.frames" && run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex testsrc2=s=64x64:r=10:d=3[v];sine=r=48000:d=3[a] -map [v] -map [a] \
    -c:v mpeg2video -bf 2 -g 6 -c:a alac -ar 48000 -threads 1 -flags +bitexact -fflags +bitexact \
    -movie_timescale 1000 -video_track_timescale 1000 -bsf:a setts=ts=TS+48000 -movflags +faststart -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -bitexact -threads $$threads -v error -read_intervals 0.7% -show_entries frame=media_type,pts,nb_samples -of csv=p=0" mp4 \
    256 "free" \
    1273 "\\000\\000\\002\\212\\000\\000\\000\\000\\000\\001\\000\\000\\000\\000\\003\\350\\000\\000\\273\\200\\000\\001\\000\\000" > "$$outfile.frames" && \
    awk -F, "!seen[\$$1]++" "$$outfile.frames"

# Like QuickTime, samples sharing a presentation time last until the next one.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, TESTSRC2_FILTER SETPTS_FILTER MPEG2VIDEO_ENCODER SETTS_BSF MOV_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-same-pts-duration
fate-mov-same-pts-duration: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex testsrc2=s=32x32:r=25:d=0.4,setpts=N*2+gt(N\\,4) \
    -fps_mode vfr -enc_time_base 1/50 -c:v mpeg2video -bf 1 -g 10 -threads 1 -flags +bitexact -fflags +bitexact \
    -bsf:v setts=pts=PTS+4*eq(N\\,4):dts=DTS \
    -video_track_timescale 50 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -show_entries packet=pts,dts,duration -of compact" mov

# The edit ends inside the media of the moov. Like QuickTime, the fragments
# extend it.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, TESTSRC2_FILTER MPEG4_ENCODER MPEG4_DECODER MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-frag-after-moov-edit
fate-mov-frag-after-moov-edit: CMD = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex testsrc2=s=32x32:r=25:d=2 -c:v mpeg4 -bf 2 -g 10 -threads 1 \
    -flags +bitexact -fflags +bitexact -video_track_timescale 12800 -movie_timescale 1000 -use_editlist 1 -movflags +frag_keyframe -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -count_frames -show_entries stream=nb_read_frames,duration -of csv=p=0" mp4 \
    272 "\\000\\000\\000\\310"

# A dwell (rate 0) edit presents no media, like an empty edit.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ASPLIT_FILTER PCM_S16LE_ENCODER SETTS_BSF MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-mp4-dwell-edit
fate-mov-mp4-dwell-edit: CMD = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex sine=r=4000:samples_per_frame=1000:d=1,asplit \
    -c:a pcm_s16le -bsf:a:1 setts=ts=TS+4000 -flags +bitexact -fflags +bitexact -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -select_streams a:1 -show_entries packet=pts,duration,flags -of compact" mp4 \
    16755 "\\0000\\0000\\0000\\0000\\0000\\0000"

# Seek with the pre-roll in VVC with gradual decoding refresh: the GDR key
# sample before the target recovers 51 pictures later, after the target. A
# seek that lands on the GDR picture before it starts the output at the
# target.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, VVC_DEMUXER VVC_PARSER VVC_DECODER SETTS_BSF SCALE_FILTER RAWVIDEO_ENCODER) \
                          += fate-mov-mp4-vvc-gdr-seek
fate-mov-mp4-vvc-gdr-seek: CMD = transcode vvc $(TARGET_SAMPLES)/vvc-conformance/GDR_B_2.bit mp4 "-c copy -bsf:v setts=ts=N/30/TB -video_track_timescale 30" "-pix_fmt yuv420p10le -vf scale -frames:v 2" "" "" "-seek_flags preroll -ss 3.3"

# A sample table whose durations are the packet length rounded up to the
# container's clock, 1024 samples stored as 1025 ticks, ending with a short
# packet. With best_fit_ts the demuxer counts the packets' samples instead.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, AAC_DEMUXER AAC_PARSER AAC_DECODER AAC_ADTSTOASC_BSF SETTS_BSF) += fate-mov-mp4-aac-best-fit-ts
fate-mov-mp4-aac-best-fit-ts: CMD = transcode aac $(TARGET_SAMPLES)/aac/foo.aac mp4 "-c copy -bsf:a setts=time_base=1/44100:prescale=1:ts=N*1025:duration=if(eq(N\,85)\,1023\,1025) -movie_timescale 44100" "-c copy" "" "" "-best_fit_ts 1"

# HE-AAC with a clock at the core rate and an edit list that skips the
# priming: the packets decode to 2048 samples at the extension rate.
FATE_MOV_FFMPEG_SAMPLES-$(call DEMMUX, MOV, FRAMECRC, PIPE_PROTOCOL) += fate-mov-mp4-aac-sbr-best-fit-ts
fate-mov-mp4-aac-sbr-best-fit-ts: CMD = framecrc -best_fit_ts 1 -i $(TARGET_SAMPLES)/aac/sbr_edit_end.mp4 -c copy

# The Opus TOC uses 48 kHz while discard counts samples at the encoder rate.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ARESAMPLE_FILTER LIBOPUS_ENCODER \
                                      OPUS_DECODER MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-libopus-24k-frag-trim
fate-mov-libopus-24k-frag-trim: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex sine=r=24000:d=0.035 -c:a libopus \
    -movflags +delay_moov+frag_keyframe -flags +bitexact -fflags +bitexact -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -show_entries frame=nb_samples -of csv=p=0" mp4

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, OGG_DEMUXER VORBIS_DECODER) \
                          += fate-mov-mp4-chapters
fate-mov-mp4-chapters: CMD = transcode ogg $(TARGET_SAMPLES)/vorbis/vorbis_chapter_extension_demo.ogg mp4 "-c copy" "-c copy -t 0.1" "-show_chapters"

FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MOV) += fate-mov-vorbis-remux
fate-mov-vorbis-remux: CMD = transcode mov $(TARGET_SAMPLES)/mov/vorbis.mov mov "-map 0:a -map_metadata -1 -map_chapters -1 -c copy" "-c copy -t 0.1"

# Seek in a fragmented file with a chapter track: the chapter track's samples
# all sit in the first fragment, and its own seek must not send the read
# position of the seeked video stream back there.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call TRANSCODE, MPEG4, MP4 MOV, OGG_DEMUXER VORBIS_DECODER TESTSRC2_FILTER FORMAT_FILTER SINE_FILTER) \
                          += fate-mov-mp4-frag-chapters-seek
fate-mov-mp4-frag-chapters-seek: CMD = transcode ogg $(TARGET_SAMPLES)/vorbis/vorbis_chapter_extension_demo.ogg mp4 \
  "-filter_complex testsrc2=size=64x64:rate=25:duration=12,format=yuv420p[v] -filter_complex sine=d=12[a] -map [v] -map [a] -map_chapters 0 -c:v mpeg4 -c:a pcm_s16le -g 60 -bf 2 -movflags frag_keyframe -frag_duration 1000000" \
  "-c copy -t 0.1" \
  "-use_mfra_for pts -read_intervals 8%+\#40 -show_entries packet=stream_index,pts,dts,pos -print_format compact"

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call TRANSCODE, PNG, MP4 MOV, MJPEG_DECODER SCALE_FILTER) \
                          += fate-mov-cover-image
fate-mov-cover-image: CMD = transcode mov $(TARGET_SAMPLES)/cover_art/Owner-iTunes_9.0.3.15.m4a mp4 "-map 0 -map 0:v -c:a copy -c:v:0 copy -filter:v:1 scale -c:v:1 png" "-map 0 -t 0.1 -c copy" "-show_entries stream_disposition=attached_pic:stream=index,codec_name"

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call TRANSCODE, TTML SUBRIP, MP4 MOV, SRT_DEMUXER TTML_MUXER) += fate-mov-mp4-ttml-stpp fate-mov-mp4-ttml-dfxp
fate-mov-mp4-ttml-stpp: CMD = transcode srt $(TARGET_SAMPLES)/sub/SubRip_capability_tester.srt mp4 "-map 0:s -c:s ttml -time_base:s 1:1000" "-map 0 -c copy" "-of json -show_entries packet:stream=index,codec_type,codec_tag_string,codec_tag,codec_name,time_base,start_time,duration_ts,duration,nb_frames,nb_read_packets:stream_tags"
fate-mov-mp4-ttml-dfxp: CMD = transcode srt $(TARGET_SAMPLES)/sub/SubRip_capability_tester.srt mp4 "-map 0:s -c:s ttml -time_base:s 1:1000 -tag:s dfxp -strict unofficial" "-map 0 -c copy" "-of json -show_entries packet:stream=index,codec_type,codec_tag_string,codec_tag,codec_name,time_base,start_time,duration_ts,duration,nb_frames,nb_read_packets:stream_tags"

FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MOVTEXT SRT, MP4 MOV, SRT_DEMUXER) += fate-mov-subtitle-long-gap
fate-mov-subtitle-long-gap: CMD = transcode srt $(SRC_PATH)/tests/mov-subtitle-long-gap.srt mp4 "-map 0:s -c:s mov_text -time_base:s 1:1000000" "-map 0:s -c:s copy" "-show_entries packet=pts,dts,duration:stream=index,codec_name,time_base,start_time,duration_ts,duration -of compact"

FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MOVTEXT SRT, MP4 MOV, SRT_DEMUXER NULL_MUXER) += fate-mov-subtitle-long-gap-negative-start
fate-mov-subtitle-long-gap-negative-start: CMD = transcode srt $(SRC_PATH)/tests/mov-subtitle-long-gap.srt mp4 "-map 0:s -c:s mov_text -time_base:s 1:1000000 -avoid_negative_ts disabled" "-map 0:s -c:s copy" "-show_entries packet=pts,dts,duration:stream=index,codec_name,time_base,start_time,duration_ts,duration -of compact" "" "" "-itsoffset -2" null

FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MOVTEXT SRT, MP4 MOV, SRT_DEMUXER NULL_MUXER SETTS_BSF) += fate-mov-subtitle-long-gap-dts-shift
fate-mov-subtitle-long-gap-dts-shift: CMD = transcode srt $(SRC_PATH)/tests/mov-subtitle-long-gap.srt mp4 "-map 0:s -c:s mov_text -time_base:s 1:1000000 -bsf:s setts=pts=PTS+100 -movflags +negative_cts_offsets" "-map 0:s -c:s copy" "-show_entries packet=pts,dts,duration:stream=index,codec_name,time_base,start_time,duration_ts,duration -of compact" "" "" "-copyts -itsoffset -1" null

FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MOVTEXT PCM_S16LE, MP4 MOV, SRT_DEMUXER LAVFI_INDEV ANULLSRC_FILTER AFORMAT_FILTER ASETNSAMPLES_FILTER NULL_MUXER SRT_DECODER PCM_S16$(if $(filter yes,$(HAVE_BIGENDIAN)),BE,LE)_DECODER) += fate-mov-subtitle-audio-fragment
fate-mov-subtitle-audio-fragment: CMD = transcode srt $(SRC_PATH)/tests/mov-subtitle-audio-fragment.srt mp4 "-map 0:s -map 1:a -c:s mov_text -time_base:s 1:1000000 -c:a pcm_s16le -movflags +empty_moov+default_base_moof -frag_duration 1000000" "-map 0:a -c:a copy" "-select_streams a -show_entries packet=pts,dts,duration -of compact -read_intervals 2147%+4" "-itsoffset 2100 -f lavfi -i anullsrc=r=48000:cl=mono:d=65,aformat=sample_fmts=s16,asetnsamples=n=48000" "-ss 2147" "" null

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call TRANSCODE, TTML SUBRIP, MP4 MOV, LAVFI_INDEV WRAPPED_AVFRAME_DECODER SMPTEHDBARS_FILTER SRT_DEMUXER MPEG2VIDEO_ENCODER TTML_MUXER DATA_MUXER) += fate-mov-mp4-fragmented-ttml-stpp
fate-mov-mp4-fragmented-ttml-stpp: CMD = transcode srt $(TARGET_SAMPLES)/sub/SubRip_capability_tester.srt mp4 \
  "-map 1:v -map 0:s \
   -c:v mpeg2video -b:v 2M -g 48 -sc_threshold 1000000000 \
   -c:s ttml -time_base:s 1:1000 \
   -movflags +cmaf" \
  "-map 0:s -c copy" \
  "-select_streams s -of csv -show_packets -show_data_hash crc32" \
  "-f lavfi -i smptehdbars=duration=24.5245:size=320x180:rate=24000/1001,format=yuv420p" \
  "" "" "data"

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call TRANSCODE, TTML SUBRIP, ISMV MOV, LAVFI_INDEV WRAPPED_AVFRAME_DECODER SMPTEHDBARS_FILTER SRT_DEMUXER MPEG2VIDEO_ENCODER TTML_MUXER DATA_MUXER) += fate-mov-mp4-fragmented-ttml-dfxp
fate-mov-mp4-fragmented-ttml-dfxp: CMD = transcode srt $(TARGET_SAMPLES)/sub/SubRip_capability_tester.srt ismv \
  "-map 1:v -map 0:s \
   -c:v mpeg2video -b:v 2M -g 48 -sc_threshold 1000000000 \
   -c:s ttml -tag:s dfxp -time_base:s 1:1000" \
  "-map 0:s -c copy" \
  "-select_streams s -of csv -show_packets -show_data_hash crc32" \
  "-f lavfi -i smptehdbars=duration=24.5245:size=320x180:rate=24000/1001,format=yuv420p" \
  "" "" "data"

# The live manifest waits for the extradata, like the delayed moov.
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, AAC_DEMUXER AAC_PARSER AAC_ADTSTOASC_BSF ISMV_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-isml-delay-moov
fate-mov-isml-delay-moov: CMD = ffmpeg -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_16000_mono_aac_lc.adts \
    -c copy -bsf:a aac_adtstoasc -movflags isml+delay_moov -f ismv - | grep -a -c "name=\"CodecPrivateData\" value=\"1408\""
fate-mov-isml-delay-moov: CMP = oneline
fate-mov-isml-delay-moov: REF = 1

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, ASF_DEMUXER MOV_DEMUXER ISMV_MUXER WMAV2_DECODER WMAPRO_DECODER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-ismv-wma
fate-mov-ismv-wma: CMD = cleanfiles="$$cleanfiles $$outfile.ismv" && \
    ffmpeg -i $(TARGET_SAMPLES)/wmav2/wma2-8000-mono.wma -i $(TARGET_SAMPLES)/isom/vc1-wmapro.ism \
    -map 0:a -map 1:a -c copy -movflags isml -f ismv - > "$$outfile.ismv" && \
    grep -q "name=\"FourCC\" value=\"WMA2\"" "$$outfile.ismv" && \
    grep -q "name=\"AudioTag\" value=\"353\"" "$$outfile.ismv" && \
    probe -v error -count_frames -show_entries stream=codec_name,codec_tag,extradata_size,nb_read_frames -of csv=p=0 pipe:0 < "$$outfile.ismv"

# The decoder needs the bit rate, but all samples have the same size in stsz.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, ASF_DEMUXER MOV_MUXER MOV_DEMUXER WMAV2_DECODER FILE_PROTOCOL) += fate-mov-wmav2-frag-keyframe
fate-mov-wmav2-frag-keyframe: CMD = cleanfiles="$$cleanfiles $$outfile.mov" && \
    ffmpeg -i $(TARGET_SAMPLES)/wmav2/wma2-8000-mono.wma -c copy -movflags frag_keyframe -frag_duration 600000 -y "$$outfile.mov" && \
    probe -v error -count_frames -show_entries stream=codec_name,bit_rate,nb_read_frames -of csv=p=0 "$$outfile.mov"
fate-mov-wmav2-frag-keyframe: CMP = oneline
fate-mov-wmav2-frag-keyframe: REF = wmav2,9114,19

define FATE_MOV_CENC_TEST
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 $(4), MOV_DEMUXER $(2)_PARSER EXTRACT_EXTRADATA_BSF $(8)) += fate-mov-$(1)-$(6)
fate-mov-$(1)-$(6): CMD = transcode $(3) $(TARGET_SAMPLES)/$(5) mp4 \
    "-c:v copy -encryption_scheme $(7) -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff" \
    "-c:v copy" "" "" "-decryption_key 00112233445566778899aabbccddeeff"
endef

$(eval $(call FATE_MOV_CENC_TEST,av1,AV1,ivf,IVF,av1/non_uniform_tiling.ivf,cenc,cenc-aes-ctr))
$(eval $(call FATE_MOV_CENC_TEST,h264,H264,h264,H264,h264-conformance/CAMACI3_Sony_C.jsv,cenc,cenc-aes-ctr,H264_DECODER))
$(eval $(call FATE_MOV_CENC_TEST,h264_iso,H264,matroska,MATROSKA,h264/dts_5frames.mkv,cenc,cenc-aes-ctr))
$(eval $(call FATE_MOV_CENC_TEST,hevc,HEVC,hevc,HEVC,hevc-conformance/ipcm_A_NEC_3.bit,cenc,cenc-aes-ctr))
$(eval $(call FATE_MOV_CENC_TEST,hevc_iso,HEVC,mov,MOV,hevc/extradata-reload-multi-stsd.mov,cenc,cenc-aes-ctr,HEVC_DECODER))
$(eval $(call FATE_MOV_CENC_TEST,vp9,VP9,matroska,MATROSKA,vp9-test-vectors/vp90-2-segmentation-sf-akiyo.webm,cenc,cenc-aes-ctr,VP9_DECODER))
$(eval $(call FATE_MOV_CENC_TEST,av1,AV1,ivf,IVF,av1/non_uniform_tiling.ivf,cbcs,cenc-aes-cbc))
$(eval $(call FATE_MOV_CENC_TEST,h264,H264,h264,H264,h264-conformance/CAMACI3_Sony_C.jsv,cbcs,cenc-aes-cbc,H264_DECODER))
$(eval $(call FATE_MOV_CENC_TEST,h264_iso,H264,matroska,MATROSKA,h264/dts_5frames.mkv,cbcs,cenc-aes-cbc))
$(eval $(call FATE_MOV_CENC_TEST,hevc,HEVC,hevc,HEVC,hevc-conformance/ipcm_A_NEC_3.bit,cbcs,cenc-aes-cbc))
$(eval $(call FATE_MOV_CENC_TEST,hevc_iso,HEVC,mov,MOV,hevc/extradata-reload-multi-stsd.mov,cbcs,cenc-aes-cbc,HEVC_DECODER))
$(eval $(call FATE_MOV_CENC_TEST,vp9,VP9,matroska,MATROSKA,vp9-test-vectors/vp90-2-segmentation-sf-akiyo.webm,cbcs,cenc-aes-cbc,VP9_DECODER))

# Append the first three zero bytes of the start code. These Annex B
# trailing zeros must not appear after the final length-prefixed NAL.
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, MP4_MUXER H264_DEMUXER H264_PARSER H264_DECODER EXTRACT_EXTRADATA_BSF FILE_PROTOCOL CONCAT_PROTOCOL SUBFILE_PROTOCOL) += fate-mov-h264-cenc-v3-trailing-zeros
fate-mov-h264-cenc-v3-trailing-zeros: INPUT = $(TARGET_SAMPLES)/h264-conformance/CAMACI3_Sony_C.jsv
fate-mov-h264-cenc-v3-trailing-zeros: CMD = md5 -fflags +bitexact -f h264 -i "concat:$(INPUT)|subfile,,end,3,,:$(INPUT)" \
    -c:v copy -fflags +bitexact -encryption_scheme cenc-aes-ctr -encryption_version cenc-v3 \
    -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff -f mp4

# Append the fixture's four-byte start code without a NAL after it. Converting
# to length prefixes must give the same output as the unmodified input.
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, MP4_MUXER HEVC_DEMUXER HEVC_PARSER EXTRACT_EXTRADATA_BSF FILE_PROTOCOL CONCAT_PROTOCOL SUBFILE_PROTOCOL) += fate-mov-hevc-cbcs-final-start-code
fate-mov-hevc-cbcs-final-start-code: INPUT = $(TARGET_SAMPLES)/hevc-conformance/ipcm_A_NEC_3.bit
fate-mov-hevc-cbcs-final-start-code: CMD = md5 -fflags +bitexact -f hevc -i "concat:$(INPUT)|subfile,,end,4,,:$(INPUT)" \
    -c:v copy -fflags +bitexact -encryption_scheme cenc-aes-cbc -encryption_key 00112233445566778899aabbccddeeff \
    -encryption_kid 00112233445566778899aabbccddeeff -f mp4

# Check the ciphertext as well as decryption for a slice header with an
# emulation-prevention byte.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 H264, MOV_DEMUXER H264_PARSER EXTRACT_EXTRADATA_BSF) += fate-mov-h264-cbcs-escaped-header
fate-mov-h264-cbcs-escaped-header: CMD = transcode h264 $(TARGET_SAMPLES)/h264-conformance/BASQP1_Sony_C.jsv mp4 \
  "-c:v copy -encryption_scheme cenc-aes-cbc -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff" \
  "-c:v copy" "" "" "-decryption_key 00112233445566778899aabbccddeeff"

# Data partition H264 encryption
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 H264, MOV_DEMUXER H264_PARSER EXTRACT_EXTRADATA_BSF) += fate-mov-h264-cbcs-data-partition
fate-mov-h264-cbcs-data-partition: CMD = transcode h264 $(TARGET_SAMPLES)/h264/data_partitioning.h264 mp4 \
  "-c:v copy -encryption_scheme cenc-aes-cbc -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff" \
  "-c:v copy" "" "" "-decryption_key 00112233445566778899aabbccddeeff"

# Standalone AV1 tile groups containing more than one tile.
define FATE_MOV_CENC_AV1_TEST
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 IVF, MOV_DEMUXER AV1_PARSER EXTRACT_EXTRADATA_BSF) += fate-mov-av1-multitile-$(1)
fate-mov-av1-multitile-$(1): CMD = transcode ivf $(TARGET_SAMPLES)/av1-test-vectors/av1-1-b8-22-svc-L2T1.ivf mp4 \
    "-c:v copy -encryption_scheme $(2) -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff -encryption_iv ffeeddccbbaa99887766554433221100" \
    "-c:v copy" "" "" "-decryption_key 00112233445566778899aabbccddeeff"
endef

$(eval $(call FATE_MOV_CENC_AV1_TEST,cenc,cenc-aes-ctr))
$(eval $(call FATE_MOV_CENC_AV1_TEST,cbcs,cenc-aes-cbc))

# Keep the encryption records for samples described by either moov.
define FATE_MOV_CENC_FRAGMENT_TEST
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 IVF, MOV_DEMUXER AV1_PARSER EXTRACT_EXTRADATA_BSF) += fate-mov-av1-$(1)-$(2)
fate-mov-av1-$(1)-$(2): CMD = transcode ivf $(TARGET_SAMPLES)/av1/non_uniform_tiling.ivf mp4 \
  "-c:v copy -frag_duration 50000 $(4) -encryption_scheme $(3) -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff" \
  "-c:v copy" "" "" "-decryption_key 00112233445566778899aabbccddeeff"
endef

$(eval $(call FATE_MOV_CENC_FRAGMENT_TEST,cenc,initial-moov,cenc-aes-ctr))
$(eval $(call FATE_MOV_CENC_FRAGMENT_TEST,cbcs,initial-moov,cenc-aes-cbc))
$(eval $(call FATE_MOV_CENC_FRAGMENT_TEST,cenc,hybrid,cenc-aes-ctr,-movflags +hybrid_fragmented+delay_moov))
$(eval $(call FATE_MOV_CENC_FRAGMENT_TEST,cbcs,hybrid,cenc-aes-cbc,-movflags +hybrid_fragmented+delay_moov))

# A buffered initial moov must produce the same absolute saio offset as in
# fate-mov-av1-cbcs-initial-moov, even if senc alone suffices for readback.
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, MP4_MUXER IVF_DEMUXER AV1_PARSER EXTRACT_EXTRADATA_BSF FILE_PROTOCOL MD5_PROTOCOL) += fate-mov-av1-cbcs-pipe-initial-moov
fate-mov-av1-cbcs-pipe-initial-moov: CMD = md5pipe -fflags +bitexact -f ivf -i $(TARGET_SAMPLES)/av1/non_uniform_tiling.ivf \
    -map 0:v -c:v copy -fflags +bitexact -frag_duration 50000 -encryption_scheme cenc-aes-cbc \
    -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff -f mp4

# The muxer writes 1:0 for audio. Change the tenc pattern byte at offset
# 1180 to 0:0 without touching the subsample table or the ciphertext.
# Check both box prefixes so a changed layout cannot silently bypass the test.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call DEMMUX, MOV, MP4) += fate-mov-aac-cbcs-zero-pattern
fate-mov-aac-cbcs-zero-pattern: CMD = run_with_patched_temp \
  "ffmpeg$(PROGSSUF)$(EXESUF) -nostdin -v error -i $(TARGET_SAMPLES)/aac/al04_44.mp4 \
  -map 0:a -map_metadata -1 -c:a copy -frames:a 3 -fflags +bitexact \
  -encryption_scheme cenc-aes-cbc -encryption_key 00112233445566778899aabbccddeeff \
  -encryption_kid 00112233445566778899aabbccddeeff -encryption_iv ffeeddccbbaa99887766554433221100 \
  -f mp4 -y" \
  "ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info \
  -decryption_key 00112233445566778899aabbccddeeff \
  -show_packets -show_data_hash SHA256 -show_entries packet=size,data_hash -of csv=p=0" mp4 \
  1180 "\\0000" && \
  od -An -v -tx1 -j 1171 -N 12 "$$tmpfile" | xargs && \
  od -An -v -tx1 -j 1344 -N 14 "$$tmpfile" | xargs

# Hide the second track's senc, saio and saiz boxes at offset 2633 in one free
# box. Without a key its samples are still returned, with a key they are
# skipped. Check the boxes on both sides so a changed layout cannot silently
# bypass the test.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call DEMMUX, MOV, MP4 CRC) += fate-mov-aac-cenc-missing-iv
fate-mov-aac-cenc-missing-iv: CMD = run_with_patched_temp \
  "ffmpeg$(PROGSSUF)$(EXESUF) -nostdin -v error -i $(TARGET_SAMPLES)/aac/al04_44.mp4 \
  -map 0:a -map 0:a -map_metadata -1 -c:a copy -frames:a 3 -fflags +bitexact \
  -encryption_scheme cenc-aes-ctr -encryption_key 00112233445566778899aabbccddeeff \
  -encryption_kid 00112233445566778899aabbccddeeff \
  -f mp4 -y" \
  "ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info -show_packets \
  -show_data_hash CRC32 -show_entries packet=stream_index,size,data_hash -of csv=p=0" mp4 \
  2633 "\\0000\\0000\\0000\\0115free" && \
  od -An -v -tx1 -j 2625 -N 16 "$$tmpfile" | xargs && \
  od -An -v -tx1 -j 2710 -N 8 "$$tmpfile" | xargs && \
  run ffmpeg$(PROGSSUF)$(EXESUF) -nostdin -v error -xerror \
  -decryption_key 00112233445566778899aabbccddeeff -i "$$target_tmpfile" \
  -map 0 -c copy -f crc -

# Interleave two encrypted tracks in each moof after normalizing omit_tfhd_offset.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, AAC_DECODER) += fate-mov-aac-cenc-frag-2tracks
fate-mov-aac-cenc-frag-2tracks: CMD = transcode mp4 $(TARGET_SAMPLES)/aac/al04_44.mp4 mp4 \
  "-map 0:a -map 0:a -t 0.2 -c:a copy -movflags +empty_moov+omit_tfhd_offset -frag_interleave 1 -frag_duration 50000 -encryption_scheme cenc-aes-ctr -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff" \
  "-map 0:a -c copy" "" "" "-decryption_key 00112233445566778899aabbccddeeff"

# CENC records in both the initial sample table and later fragments, with edits.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, AAC_DECODER) += fate-mov-aac-cenc-initial-moov
fate-mov-aac-cenc-initial-moov: CMD = transcode mov $(TARGET_SAMPLES)/aac/al04_44.mp4 mp4 \
  "-map 0:a -t 0.12 -c:a copy -movflags +frag_every_frame -use_editlist 1 -avoid_negative_ts disabled -encryption_scheme cenc-aes-ctr -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff" \
  "-c:a copy" "" "" "-decryption_key 00112233445566778899aabbccddeeff"

# Read a later fragment before indexing earlier fragments in the same file.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call DEMMUX, MOV, MP4) += fate-mov-aac-cenc-seek
fate-mov-aac-cenc-seek: CMD = run_with_temp \
  "ffmpeg$(PROGSSUF)$(EXESUF) -nostdin -v error -i $(TARGET_SAMPLES)/aac/al04_44.mp4 \
  -map 0:a -c:a copy -t 0.8 -movflags +global_sidx -frag_duration 100000 \
  -encryption_scheme cenc-aes-ctr -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff \
  -bitexact -f mp4 -y" \
  "ffprobe$(PROGSSUF)$(EXESUF) -v error -nofind_stream_info \
  -decryption_key 00112233445566778899aabbccddeeff \
  -read_intervals 0.6%+\#1,0.2%+\#1,0.6%+\#1,0%+\#1 \
  -show_packets -show_data_hash CRC32 -show_entries packet=pts,dts,duration,data_hash:packet_side_data= -of compact" mp4

# Initial moov and fragment headers larger than the non-seekable output buffer.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, AAC_DECODER MD5_MUXER PIPE_PROTOCOL) += fate-mov-aac-cenc-pipe
fate-mov-aac-cenc-pipe: CMD = ffmpeg -bitexact -stream_loop 24 -i $(TARGET_SAMPLES)/aac/al04_44.mp4 \
  -map 0:a -t 200 -c:a copy -frag_duration 100000000 \
  -encryption_scheme cenc-aes-ctr -encryption_key 00112233445566778899aabbccddeeff -encryption_kid 00112233445566778899aabbccddeeff \
  -bitexact -f mp4 pipe:1 > "$$outfile.mp4" && \
  do_md5sum "$$outfile.mp4" && \
  ffmpeg -xerror -bitexact -decryption_key 00112233445566778899aabbccddeeff -i pipe:0 -c:a copy -f md5 - < "$$outfile.mp4" ; \
  ret=$$? ; rm -f "$$outfile.mp4" ; test $$ret -eq 0

# The empty moov written by delay_moov must not count the buffered audio.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, PCM_S16LE_DECODER PCM_S16LE_ENCODER WAV_DEMUXER MOV_MUXER MOV_DEMUXER FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-pcm-delay-moov
fate-mov-pcm-delay-moov: tests/data/asynth-44100-2.wav
fate-mov-pcm-delay-moov: CMD = transcode wav $(TARGET_PATH)/tests/data/asynth-44100-2.wav mov \
  "-t 0.05 -c:a pcm_s16le -movflags +delay_moov -frag_duration 25000" "-c:a copy" "-show_entries stream=duration_ts,nb_frames"

# avif muxing - still image with 1 item.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, AVIF OBU, AV1_DECODER AV1_PARSER MOV_DEMUXER) \
                           += fate-mov-avif-mux-still-image-1-item
fate-mov-avif-mux-still-image-1-item: CMD = stream_remux obu $(TARGET_SAMPLES)/av1/still_picture_rgb.obu "" avif \
  "-color_primaries bt2020 -colorspace bt2020nc -color_range tv" "-c:v av1" "-c:v copy"

# Loop a color tile and its alpha tile to exercise animated AVIF track headers.
# Colour tags on the alpha track must not produce a colr box.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, AVIF MOV, AV1_DECODER AV1_PARSER) \
                           += fate-mov-avif-mux-animated-alpha
fate-mov-avif-mux-animated-alpha: CMD = stream_remux mov $(TARGET_SAMPLES)/avif/gain_map_alpha_grid.avif \
  "-c:v av1 -stream_loop 1" avif "-map 0:0 -map 0:12 -color_primaries:v:1 bt709 -color_trc:v:1 bt709 -colorspace:v:1 bt709" \
  "-c:v av1" "-map 0 -c:v copy"

# av1_metadata drops extradata. Use the first packet for av1C and the coded
# transfer and range for both the primary item and track.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, AVIF MOV, AV1_DECODER AV1_PARSER AV1_METADATA_BSF) \
                           += fate-mov-avif-colr-fallback
fate-mov-avif-colr-fallback: CMD = stream_remux mov $(TARGET_SAMPLES)/avif/still_image.avif \
  "-c:v av1 -stream_loop 1" avif "-map 0:v:0 -color_primaries bt2020 -color_trc smpte2084 -colorspace bt2020nc \
  -color_range pc -bsf:v av1_metadata=transfer_characteristics=1" "-c:v av1" "-map 0 -c:v copy" \
  "-of compact -show_entries stream=color_range,color_space,color_transfer,color_primaries"

# Changing operating parameters must not add sample descriptions in AVIF
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, AVIF MOV, IVF_DEMUXER AV1_DECODER AV1_PARSER EXTRACT_EXTRADATA_BSF) \
                           += fate-mov-avif-single-stsd
fate-mov-avif-single-stsd: CMD = stream_remux ivf $(TARGET_SAMPLES)/av1/seq_hdr_op_param_info.ivf "-c:v av1" avif \
    "-bsf:v extract_extradata -frames:v 3" "-c:v av1" "-c:v copy"

# avif demuxing - still image with 1 item.
FATE_MOV_FFMPEG_SAMPLES-$(call FRAMECRC, MOV, AV1, AV1_PARSER) \
                           += fate-mov-avif-demux-still-image-1-item
fate-mov-avif-demux-still-image-1-item: CMD = framecrc -c:v av1 -i $(TARGET_SAMPLES)/avif/still_image.avif -c:v copy

# avif demuxing - still image with multiple items.
FATE_MOV_FFMPEG_SAMPLES-$(call FRAMECRC, MOV, AV1, AV1_PARSER) \
                           += fate-mov-avif-demux-still-image-multiple-items
fate-mov-avif-demux-still-image-multiple-items: CMD = framecrc -c:v av1 -i $(TARGET_SAMPLES)/avif/still_image_exif.avif -c:v copy

# avif demuxing - still image with a single item described by multiple extents.
FATE_MOV_FFMPEG_SAMPLES-$(call FRAMECRC, MOV, AV1, AV1_PARSER) \
                           += fate-mov-avif-demux-still-image-multiple-extents
fate-mov-avif-demux-still-image-multiple-extents: CMD = framecrc -c:v av1 -i $(TARGET_SAMPLES)/avif/still_image_multiple_extents.avif -c:v copy

# avif demuxing - still image with multiple items forming two grids (color + alpha), which themselves are handled as an Alpha derived image
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call FRAMECRC, MOV, AV1, AV1_PARSER) \
                           += fate-mov-avif-demux-still-image-alpha-grid
fate-mov-avif-demux-still-image-alpha-grid: CMD = stream_demux mov $(TARGET_SAMPLES)/avif/gain_map_alpha_grid.avif "-c:v av1" "-c:v copy -map 0:g:0 -map 0:g:1" \
  "-of compact -show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_side_data:stream_group_stream=index,id:stream_group_stream_disposition:stream_group_stream_side_data_list"

# avif demuxing - grid items whose single idat extent uses an implied length, plus an mdat image item whose extent also uses an implied length.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call FRAMECRC, MOV, AV1, AV1_PARSER) \
                           += fate-mov-avif-demux-implied-extent
fate-mov-avif-demux-implied-extent: CMD = stream_demux mov $(TARGET_SAMPLES)/avif/implied_grid.avif "-c:v av1" "-c:v copy -map 0:24" \
  "-of compact -show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_stream=index,id,width,height"

# avif item with extents across two mdat boxes, read through the root-parsing path.
FATE_MOV_FFMPEG_SAMPLES-$(call FRAMECRC, MOV, AV1, AV1_PARSER) \
                           += fate-mov-avif-demux-item-two-mdats
fate-mov-avif-demux-item-two-mdats: CMD = framecrc -fflags +ignidx -c:v av1 -i $(TARGET_SAMPLES)/mov/mixed_two_mdats.mp4 -map 0:1 -c:v copy

# heic demuxing - still image with 1 item.
FATE_MOV_FFMPEG_SAMPLES-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER) \
                           += fate-mov-heic-demux-still-image-1-item
fate-mov-heic-demux-still-image-1-item: CMD = framecrc -i $(TARGET_SAMPLES)/heif-conformance/C002.heic -c:v copy

# heic demuxing - still image with multiple items.
FATE_MOV_FFMPEG_SAMPLES-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER) \
                           += fate-mov-heic-demux-still-image-multiple-items
fate-mov-heic-demux-still-image-multiple-items: CMD = framecrc -i $(TARGET_SAMPLES)/heif-conformance/C003.heic -c:v copy -map 0

# heic demuxing - still image with multiple items, exporting cropping and/or rotation information.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER) \
                           += fate-mov-heic-demux-clap-irot-imir
fate-mov-heic-demux-clap-irot-imir: CMD = stream_demux mov $(TARGET_SAMPLES)/heif-conformance/MIAF007.heic "" "-c:v copy -map 0" \
  "-show_entries stream=index,id:stream_disposition:stream_side_data_list"

# heic demuxing - still image with multiple thumbnails, and item entries stored in different order in iloc/iinf.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call FRAMECRC, MOV, HEVC MJPEG, HEVC_PARSER) \
                           += fate-mov-heic-demux-still-image-multiple-thumb
fate-mov-heic-demux-still-image-multiple-thumb: CMD = stream_demux mov $(TARGET_SAMPLES)/heif/P1001091.HIF "" "-c:v copy -map 0" \
  "-show_entries stream=index,id:stream_disposition:stream_side_data_list:frame=stream_index:frame_side_data_list:frame_tags"

# heic demuxing - still image with multiple items in a grid.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER) \
                           += fate-mov-heic-demux-still-image-grid
fate-mov-heic-demux-still-image-grid: CMD = stream_demux mov $(TARGET_SAMPLES)/heif-conformance/C007.heic "" "-c:v copy -map 0:g:0" \
  "-show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_stream=index,id:stream_group_stream_disposition"

# heic demuxing - still image with multiple items in an overlay canvas.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER) \
                           += fate-mov-heic-demux-still-image-iovl
fate-mov-heic-demux-still-image-iovl: CMD = stream_demux mov $(TARGET_SAMPLES)/heif-conformance/C015.heic "" "-c:v copy -map 0:g:0" \
  "-show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_stream=index,id:stream_group_stream_disposition"

# heic demuxing - still image where one image item is placed twice on an overlay canvas.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER) \
                           += fate-mov-heic-demux-still-image-iovl-2
fate-mov-heic-demux-still-image-iovl-2: CMD = stream_demux mov $(TARGET_SAMPLES)/heif-conformance/C021.heic "" "-c:v copy -map 0:g:0" \
  "-show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_stream=index,id:stream_group_stream_disposition"

# heic demuxing - still image with a Gain Map stream group signaled with a tmap derived image
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call FRAMECRC, MOV, HEVC, HEVC_PARSER) \
                           += fate-mov-heic-demux-still-image-gainmap-tmap
fate-mov-heic-demux-still-image-gainmap-tmap: CMD = stream_demux mov $(TARGET_SAMPLES)/heif/gain_map_tmap.heic "" "-c:v copy -map 0:g:0 -map 0:4" \
  "-of compact -show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_side_data:stream_group_stream=index,id:stream_group_stream_disposition:stream_group_stream_side_data_list"

# Resulting remux should have:
# 1. first audio stream with AV_DISPOSITION_HEARING_IMPAIRED
# 2. second audio stream with AV_DISPOSITION_VISUAL_IMPAIRED | DESCRIPTIONS
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, MPEGTS_DEMUXER AC3_DECODER) \
                          += fate-mov-mp4-disposition-mpegts-remux
fate-mov-mp4-disposition-mpegts-remux: CMD = transcode mpegts $(TARGET_SAMPLES)/mpegts/pmtchange.ts mp4 "-map 0:1 -map 0:2 -c copy -disposition:a:0 +hearing_impaired" "-map 0 -c copy" "-of json -show_entries stream_disposition:stream=index"

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, H264_DECODER) \
                          += fate-mov-write-amve
fate-mov-write-amve: CMD = transcode mov $(TARGET_SAMPLES)/mov/amve.mov mp4 "-c:v copy" "-c:v copy -t 0.5" "-show_entries stream_side_data_list"

# These tests check that Dolby Vision Profile 7 dual-layer content with an
# hvcE (enhancement-layer HEVC configuration) is preserved on MP4 remux.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, HEVC_DECODER) \
                          += fate-mov-dovi-hvce-mp4-to-mp4
fate-mov-dovi-hvce-mp4-to-mp4: CMD = transcode mov $(TARGET_SAMPLES)/mov/dovi-p7-hvce.mp4 mp4 "-map 0 -c copy -strict unofficial" "-map 0 -c copy" "-show_entries stream_side_data_list -select_streams v"

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, MATROSKA_DEMUXER HEVC_DECODER) \
                          += fate-mov-dovi-hvce-mkv-to-mp4
fate-mov-dovi-hvce-mkv-to-mp4: CMD = transcode matroska $(TARGET_SAMPLES)/mkv/dovi-p7-hvce.mkv mp4 "-map 0 -c copy -strict unofficial" "-map 0 -c copy" "-show_entries stream_side_data_list -select_streams v"

# The sample contains two S_VOBSUB tracks whose CodecPrivate the Matroska
# demuxer passes through as extradata: the first carries a full 16-value
# palette: line, the second a palette: line with a single value. The muxer
# must only claim a palette when all 16 values were parsed; for the short
# line it must not write a palette block at all, as the remaining entries
# would be uninitialised stack data.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, MATROSKA_DEMUXER) \
                          += fate-mov-mp4-dvdsub-short-palette
fate-mov-mp4-dvdsub-short-palette: CMD = transcode matroska $(TARGET_SAMPLES)/mkv/dvdsub-short-palette.mkv mp4 "-map 0 -c copy" "-map 0 -c copy" "-show_entries stream=index,codec_name,extradata_size,extradata_hash -show_data_hash CRC32"

FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, H264_PARSER) \
                          += fate-mov-mp4-multiple-stsd-muxing
fate-mov-mp4-multiple-stsd-muxing: CMD = transcode mov $(TARGET_SAMPLES)/h264/extradata-reload-multi-stsd.mov mp4 "-c:v copy" "-c:v copy"

# Preserve the complete edit when copying the short final ALAC packet.
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, MOV_DEMUXER MOV_MUXER ALAC_DECODER PCM_S16LE_ENCODER ARESAMPLE_FILTER MD5_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-alac-edit-end-remux
fate-mov-alac-edit-end-remux: CMD = transcode mov $(TARGET_SAMPLES)/mov/alac.mov mov \
    "-map 0:a -c:a copy -use_editlist 1 -movie_timescale 48000 -frag_duration 1000000" \
    "-map 0:a -af aresample -c:a pcm_s16le" "" "" "" "" md5

# Decode the shortened final ALAC sample from a pipe.
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, MOV_DEMUXER MOV_MUXER ALAC_DECODER PCM_S16LE_ENCODER ARESAMPLE_FILTER MD5_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-alac-edit-end-empty
fate-mov-alac-edit-end-empty: CMD = md5 -i $(TARGET_SAMPLES)/mov/alac.mov \
    -map 0:a -c:a copy -use_editlist 1 -movie_timescale 48000 -movflags +delay_moov -bitexact -f mov \
    && ffmpeg -i pipe:0 -map 0:a -af aresample -c:a pcm_s16le -f md5 - < "$$encfile"

# An edit shorter than one tick of the movie clock is kept at one tick.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, MOV_DEMUXER MOV_MUXER AAC_DECODER SETTS_BSF FILE_PROTOCOL) += fate-mov-aac-rounded-end
fate-mov-aac-rounded-end: CMP = oneline
fate-mov-aac-rounded-end: REF = 48
fate-mov-aac-rounded-end: CMD = cleanfiles="$$cleanfiles $$outfile.mov" && \
    ffmpeg -ignore_editlist 1 -i $(TARGET_SAMPLES)/mov/aac-fragmented-v1.mov -map 0:a -frames:a 2 -c:a copy \
    -bsf:a "setts=time_base=1/48000:prescale=1:ts=N*1024-1024:duration=if(eq(N\,1)\,32\,1024)" \
    -use_editlist 1 -movie_timescale 1000 -avoid_negative_ts disabled -f mov -y "$$(target_path "$$outfile.mov")" && \
    probe -v error -select_streams a -show_entries frame=nb_samples -of csv=p=0 \
        "$$(target_path "$$outfile.mov")" | tail -n 1

# Pictures before the first decode time do not lengthen the duration.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, MOV_DEMUXER MP4_MUXER FILE_PROTOCOL) += fate-mov-neg-cts-leading-duration
fate-mov-neg-cts-leading-duration: CMP = oneline
fate-mov-neg-cts-leading-duration: REF = 98304
fate-mov-neg-cts-leading-duration: CMD = cleanfiles="$$cleanfiles $$outfile.mp4" && \
    ffmpeg -ss 3 -i $(TARGET_SAMPLES)/mov/test_iibbibb_neg_ctts.mp4 -map 0:v -frames:v 6 -c:v copy \
    -movflags +negative_cts_offsets -use_editlist 0 -f mp4 -y "$$(target_path "$$outfile.mp4")" && \
    probe -v error -select_streams v -show_entries stream=duration_ts -of csv=p=0 "$$(target_path "$$outfile.mp4")"

# A populated initial table may contain only AAC priming.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, FFMPEG FFPROBE MOV_DEMUXER MOV_MUXER AAC_DECODER FILE_PROTOCOL) += fate-mov-aac-priming-before-first-cut
fate-mov-aac-priming-before-first-cut: CMD = md5 -i $(TARGET_SAMPLES)/gapless/102400samples_qt-lc-aac.m4a \
    -map 0:a -c:a copy -use_editlist 1 -movie_timescale 44100 -movflags +frag_every_frame -bitexact -f mov \
    && probe -v error -select_streams a:0 -show_entries frame=nb_samples -of csv=p=0 \
        "$$(target_path "$$encfile")" | awk "{ total += \$$1 } END { print total }"

# ALAC config stored in the wave atom without an atom header
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, ALAC_DECODER) += fate-mov-alac-bare-wave-remux
fate-mov-alac-bare-wave-remux: CMD = transcode mov $(TARGET_SAMPLES)/mov/01snd09.mov mp4 "-c copy -frames:a 1" "-c copy"

FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MOV) += fate-mov-alac-remux
fate-mov-alac-remux: CMD = transcode mov $(TARGET_SAMPLES)/lossless-audio/inside.m4a mov "-map 0:a -c copy -frames:a 1" "-c copy"

FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, AAC_PARSER) \
                          += fate-mov-mp4-edst-remainder
fate-mov-mp4-edst-remainder: CMD = stream_remux mov $(TARGET_SAMPLES)/audiomatch/tones_fdkaac_44100_stereo_aac_lc.m4a "" mp4 "" "" "-c:a copy"

# The packet keeps its coded duration and signals both leading skip and end discard.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, AAC_DECODER TRIM_BSF SETTS_BSF FFPROBE) \
    += fate-mov-aac-head-skip-duration
fate-mov-aac-head-skip-duration: CMD = transcode mov $(TARGET_SAMPLES)/audiomatch/tones_fdkaac_44100_stereo_aac_lc.m4a mp4 \
    "-map 0:a:0 -c copy -bsf:a trim=start=128,setts=ts=TS-128:duration=404 -frames:a 1 -movie_timescale 44100 -avoid_negative_ts disabled" \
    "-c copy" "-show_entries packet=pts,duration:stream=duration_ts -of compact" "" "" "-ignore_editlist 1"

# Preserve the complete wave payload, including its terminator.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MOV, QDM2_DECODER) += fate-mov-qdm2-remux
fate-mov-qdm2-remux: CMD = transcode mov $(TARGET_SAMPLES)/qt-surge-suite/surge-2-16-B-QDM2.mov mov "-c copy -frames:a 1" "-c copy"

# Matroska has no block alignment, it comes from the codec configuration.
FATE_MOV_FFMPEG_SAMPLES-$(call FRAMECRC, MOV MATROSKA,, MOV_MUXER MATROSKA_MUXER PIPE_PROTOCOL) += fate-mov-qdmc-matroska-remux
fate-mov-qdmc-matroska-remux: CMD = ffmpeg -i $(TARGET_SAMPLES)/qdmc/rumcoke.mov -map 0:a -c copy -frames:a 2 -f matroska - | \
    ffmpeg -i pipe:0 -c copy -movflags empty_moov -f mov - | framecrc -i pipe:0 -c copy

# QDMC configuration must be written back in a wave atom
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MOV, QDMC_DECODER) += fate-mov-qdmc-remux
fate-mov-qdmc-remux: CMD = transcode mov $(TARGET_SAMPLES)/qdmc/rumcoke.mov mov "-c copy -t 0.4" "-c copy"

# Preserve code point 3 even though the reader reports it as unspecified.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, H264_PARSER H264_DECODER) += fate-mov-colr-reserved-color-tags
fate-mov-colr-reserved-color-tags: CMD = stream_remux mov $(TARGET_SAMPLES)/mov/test_iibbibb.mp4 "" mp4 \
    "-map 0:v -frames:v 1 -color_primaries 3 -color_trc 3 -colorspace 3" "" "-c:v copy" \
    "-select_streams v -show_entries stream=color_primaries,color_transfer,color_space -of default=nw=1"

# Preserve caller-supplied byte-sized codes even when the reader has no name for them.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MOV, H264_PARSER H264_DECODER) += fate-mov-colr-forward-color-tags
fate-mov-colr-forward-color-tags: CMD = stream_remux mov $(TARGET_SAMPLES)/mov/test_iibbibb.mp4 "" mov \
    "-map 0:v -frames:v 1 -color_primaries 255 -color_trc 255 -colorspace 255" "" "-c:v copy" \
    "-select_streams v -show_entries stream=color_primaries,color_transfer,color_space -of default=nw=1"

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, H264_PARSER H264_DECODER) += fate-mov-mp4-colr-forward-color-tags
fate-mov-mp4-colr-forward-color-tags: CMD = stream_remux mov $(TARGET_SAMPLES)/mov/test_iibbibb.mp4 "" mp4 \
    "-map 0:v -frames:v 1 -color_primaries 255 -color_trc 255 -colorspace 255" "" "-c:v copy" \
    "-select_streams v -show_entries stream=color_primaries,color_transfer,color_space -of default=nw=1"

# nclx keeps CICP codes that nclc aliases or cannot signal.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV, H264_PARSER H264_DECODER) += fate-mov-mp4-colr-distinct-color-tags
fate-mov-mp4-colr-distinct-color-tags: CMD = stream_remux mov $(TARGET_SAMPLES)/mov/test_iibbibb.mp4 "" mp4 \
    "-map 0:v -frames:v 1 -color_primaries smpte240m -color_trc bt2020-10 -colorspace rgb" "" "-c:v copy" \
    "-select_streams v -show_entries stream=color_primaries,color_transfer,color_space -of default=nw=1"

# nclc signals gamma 2.8 as an unspecified transfer with a gama atom
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MOV, H264_PARSER H264_DECODER) += fate-mov-gama-color-trc
fate-mov-gama-color-trc: CMD = stream_remux mov $(TARGET_SAMPLES)/mov/test_iibbibb.mp4 "" mov \
    "-map 0:v -frames:v 1 -color_primaries smpte170m -color_trc gamma28 -colorspace smpte170m" "" "-c:v copy" \
    "-select_streams v -show_entries stream=color_primaries,color_transfer,color_space -of default=nw=1"

# without colr, gamma 2.2 is still signaled with a gama atom
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MOV, H264_PARSER H264_DECODER) += fate-mov-gama-only-color-trc
fate-mov-gama-only-color-trc: CMD = stream_remux mov $(TARGET_SAMPLES)/mov/test_iibbibb.mp4 "" mov \
    "-map 0:v -frames:v 1 -color_trc gamma22" "" "-c:v copy" \
    "-select_streams v -show_entries stream=color_primaries,color_transfer,color_space -of default=nw=1"

# format-level branding: major_brand, minor_version, compatible_brands should be deleted on re-encode
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ENCDEC, AAC AAC, NUT MOV, NUT_DEMUXER NULL_MUXER) += fate-mov-reenc-delete-format-metadata
fate-mov-reenc-delete-format-metadata: CMD = transcode mov $(TARGET_SAMPLES)/cover_art/Owner-iTunes_9.0.3.15.m4a nut "-map 0:a:0 -c:a aac -bitexact -t 0.1" "-c copy -t 0.1" "-show_entries format_tags" "" "" "" null

# audio-only format tags (gapless_playback, iTunSMPB, iTunNORM) must survive when
# only the cover-art video stream is re-encoded and the audio is stream-copied
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ENCDEC, PNG MJPEG, NUT MOV, SCALE_FILTER NUT_DEMUXER NULL_MUXER) += fate-mov-cover-reenc-keeps-audio-format-tags
fate-mov-cover-reenc-keeps-audio-format-tags: CMD = transcode mov $(TARGET_SAMPLES)/cover_art/Owner-iTunes_9.0.3.15.m4a nut "-map 0:a:0 -c:a copy -map 0:v:0 -filter:v scale -c:v png -bitexact -t 0.1" "-c copy -t 0.1" "-show_entries format_tags" "" "" "" null

# stream-level branding: vendor_id should be deleted on re-encode
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ENCDEC, FLAC PCM_S16BE, NUT MOV) += fate-mov-reenc-delete-stream-metadata
fate-mov-reenc-delete-stream-metadata: CMD = transcode mov $(TARGET_SAMPLES)/qt-surge-suite/surge-2-16-B-twos.mov nut "-c:a flac -bitexact -t 0.1" "-c copy -t 0.1" "-show_entries stream_tags" "" "" "" null

# plain -metadata (global scope) must not suppress stream-level vendor_id pruning
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ENCDEC, FLAC PCM_S16BE, NUT MOV) += fate-mov-reenc-delete-stream-metadata-global-tag
fate-mov-reenc-delete-stream-metadata-global-tag: CMD = transcode mov $(TARGET_SAMPLES)/qt-surge-suite/surge-2-16-B-twos.mov nut "-c:a flac -bitexact -t 0.1 -metadata vendor_id=custom" "-c copy -t 0.1" "-show_entries format_tags:stream_tags" "" "" "" null

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call DEMMUX, MOV, MP4, FRAMECRC_MUXER) += fate-mov-mp4-mpegh-5_1_4
fate-mov-mp4-mpegh-5_1_4: CMD = stream_demux mp4 $(TARGET_SAMPLES)/mov/mpegh_layout16.mp4 "" "-c:a copy" "-show_entries stream=profile,level,codec_tag_string"

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call REMUX, MP4 MOV) += fate-mov-mp4-mpegh-5_1_4-copy
fate-mov-mp4-mpegh-5_1_4-copy: CMD = stream_remux mp4 $(TARGET_SAMPLES)/mov/mpegh_layout16.mp4 "" mp4 "" "" "-c:a copy" "-show_entries stream=profile,level,codec_tag_string"

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call DEMMUX, MOV, MP4, FFMPEG FFPROBE) += fate-mov-mp4-mp3-strict
fate-mov-mp4-mp3-strict: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_SAMPLES)/mpegaudio/packed_maindata.mp3.mp4 \
    -map 0:a:0 -c copy -strict strict -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -show_entries stream=codec_tag_string -of csv=p=0" mp4

# Check the format-specific tags and codec configuration in both directions.
MOV_COPY_TAG = \
    ffmpeg -i $(1) -c copy -y $(TARGET_PATH)/$(2).mov && \
    probe -nofind_stream_info -show_entries stream=codec_tag_string,extradata_hash -show_data_hash md5 -of compact $(TARGET_PATH)/$(2).mov && \
    ffmpeg -i $(TARGET_PATH)/$(2).mov -c copy -y $(TARGET_PATH)/$(2).mp4 && \
    probe -nofind_stream_info -show_entries stream=codec_tag_string,extradata_hash -show_data_hash md5 -of compact $(TARGET_PATH)/$(2).mp4

# This 1 kHz fixture loses 24 samples on remux independently of the tag.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, FILE_PROTOCOL MOV_DEMUXER MOV_MUXER MP4_MUXER) += fate-mov-opus-copy-tag
fate-mov-opus-copy-tag: CLEANFILES = tests/data/fate/mov-opus-copy-tag.mov tests/data/fate/mov-opus-copy-tag.mp4
fate-mov-opus-copy-tag: CMD = $(call MOV_COPY_TAG,$(TARGET_SAMPLES)/mov/opus-timescale1000-full.mp4,tests/data/fate/mov-opus-copy-tag)

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, FILE_PROTOCOL MOV_DEMUXER MOV_MUXER MP4_MUXER FLAC_ENCODER LAVFI_INDEV ANULLSRC_FILTER PCM_U8_DECODER ARESAMPLE_FILTER) += fate-mov-flac-copy-tag
fate-mov-flac-copy-tag: CLEANFILES = tests/data/fate/mov-flac-copy-tag-in.mp4 tests/data/fate/mov-flac-copy-tag.mov tests/data/fate/mov-flac-copy-tag.mp4
fate-mov-flac-copy-tag: CMD = \
    ffmpeg -f lavfi -i anullsrc=r=48000:cl=stereo:d=0.1 -auto_conversion_filters -c:a flac -sample_fmt s16 -y $(TARGET_PATH)/tests/data/fate/mov-flac-copy-tag-in.mp4 && \
    $(call MOV_COPY_TAG,$(TARGET_PATH)/tests/data/fate/mov-flac-copy-tag-in.mp4,tests/data/fate/mov-flac-copy-tag)

# The 1080-line DV bitstream does not signal progressive frames: keep dvh2.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, FFMPEG FFPROBE MOV_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-dv-tag-copy-1080p25
fate-mov-dv-tag-copy-1080p25: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_SAMPLES)/dv/dvcprohd_1080p25.mov -map 0:v -write_tmcd 0 -c copy -f mov -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -bitexact -show_data_hash CRC32 \
    -show_entries packet=size,data_hash:stream=codec_tag_string -of compact=p=0" mov

# The first packet must correct the provisional 60 Hz tag before the moov.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, FFMPEG FFPROBE MOV_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-dv-tag-delay-720p50
fate-mov-dv-tag-delay-720p50: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -nofind_stream_info -i $(TARGET_SAMPLES)/dv/dvcprohd_720p50.mov \
    -map 0:v -write_tmcd 0 -c copy -tag:v dvhp -movflags +delay_moov -f mov -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -bitexact -show_data_hash CRC32 \
    -show_entries packet=size,data_hash:stream=codec_tag_string -of compact=p=0" mov

FATE_SAMPLES_FFMPEG_FFPROBE += $(FATE_MOV_FFMPEG_FFPROBE_SAMPLES-yes)
FATE_SAMPLES_FFMPEG += $(FATE_MOV_FFMPEG_SAMPLES-yes)

FATE_MOV_FFMPEG-$(call TRANSCODE, PCM_S16LE, MOV, WAV_DEMUXER PAN_FILTER) \
                          += fate-mov-channel-description
fate-mov-channel-description: tests/data/asynth-44100-1.wav tests/data/filtergraphs/mov-channel-description
fate-mov-channel-description: CMD = transcode wav $(TARGET_PATH)/tests/data/asynth-44100-1.wav mov "-/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/mov-channel-description -map [outFL] -map [outFR] -map [outFC] -map [outLFE] -map [outBL] -map [outBR] -map [outDL] -map [outDR] -c:a pcm_s16le" "-map 0 -c copy -frames:a 0"

# Test PCM in mp4 and channel layout
FATE_MOV_FFMPEG-$(call TRANSCODE, PCM_S16LE, MP4 MOV, WAV_DEMUXER PAN_FILTER) \
                          += fate-mov-mp4-pcm
fate-mov-mp4-pcm: tests/data/asynth-96000-1.wav tests/data/filtergraphs/mov-mp4-pcm
fate-mov-mp4-pcm: CMD = transcode wav $(TARGET_PATH)/tests/data/asynth-96000-1.wav mp4 "-/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/mov-mp4-pcm -map [mono] -map [stereo] -map [2.1] -map [5.1] -map [7.1] -c:a pcm_s16le" "-map 0 -c copy -frames:a 0"

# Test floating sample format PCM in mp4 and unusual channel layout
FATE_MOV_FFMPEG-$(call TRANSCODE, PCM_F32LE, MP4 MOV, WAV_DEMUXER PAN_FILTER) \
                          += fate-mov-mp4-pcm-float
fate-mov-mp4-pcm-float: tests/data/asynth-44100-1.wav
fate-mov-mp4-pcm-float: CMD = transcode wav $(TARGET_PATH)/tests/data/asynth-44100-1.wav mp4 "-af aresample,pan=FR+FL+FR|c0=c0|c1=c0|c2=c0 -c:a pcm_f32le" "-map 0 -c copy -frames:a 0"

# Test IMA4 above 65535 Hz, in a version 2 sound description
FATE_MOV_FFMPEG-$(call REMUX, MOV, ADPCM_IMA_QT_ENCODER WAV_DEMUXER PCM_S16LE_DECODER ARESAMPLE_FILTER) \
                          += fate-mov-ima4-96k
fate-mov-ima4-96k: tests/data/asynth-96000-1.wav
fate-mov-ima4-96k: CMD = transcode wav $(TARGET_PATH)/tests/data/asynth-96000-1.wav mov "-af aresample -t 0.002 -c:a adpcm_ima_qt" "-c copy"

# A final IMA4 edit cuts the second block inside a grouped MOV packet.
FATE_MOV_FFMPEG-$(call REMUX, MOV, ADPCM_IMA_QT_ENCODER ADPCM_IMA_QT_DECODER WAV_DEMUXER PCM_S16LE_DECODER PCM_S16LE_ENCODER ARESAMPLE_FILTER ATRIM_FILTER) \
                          += fate-mov-ima4-tail
fate-mov-ima4-tail: tests/data/asynth-44100-1.wav
fate-mov-ima4-tail: CMD = transcode wav $(TARGET_PATH)/tests/data/asynth-44100-1.wav mov \
  "-af aresample,atrim=end_sample=65 -movie_timescale 44100 -c:a adpcm_ima_qt -output_ts_offset 0.01" "-af aresample -c:a pcm_s16le"

# The last MACE6 packet contains 27 padding samples, including four whole blocks.
MOV_MACE6_TRIM = fate-mov-mace6-fragment-trim fate-mov-mace6-hybrid-trim fate-mov-mace6-no-editlist fate-mov-mace6-early-dts
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, MOV_DEMUXER MOV_MUXER FILE_PROTOCOL MACE6_DECODER ARESAMPLE_FILTER SETTS_BSF PCM_S16LE_ENCODER PCM_S16LE_MUXER) += $(MOV_MACE6_TRIM)
fate-mov-mace6-fragment-trim: MOVFLAGS = -movflags +empty_moov
fate-mov-mace6-hybrid-trim:   MOVFLAGS = -movflags +hybrid_fragmented
fate-mov-mace6-no-editlist:   MOVFLAGS = -use_editlist 0
# An early packet must not shorten the fragment before it.
fate-mov-mace6-early-dts:     MOVFLAGS = -bsf:a "setts=ts=TS-6*eq(N\,2)" -movflags +empty_moov+frag_every_frame
$(MOV_MACE6_TRIM): CMD = cleanfiles="$$cleanfiles $$outfile.mov" && \
    ffmpeg -i $(TARGET_SAMPLES)/qtrle/Animation-16Greys.mov -map 0:a:0 -c:a copy $(MOVFLAGS) -y "$$outfile.mov" && \
    md5 -i "$$outfile.mov" -af aresample -c:a pcm_s16le -f s16le
$(MOV_MACE6_TRIM): CMP = oneline
$(MOV_MACE6_TRIM): REF = e534031c975afd18f7b153f309210999

# The edit is rounded down on the coarser movie clock and trims the last block.
FATE_MOV_FFMPEG-$(call REMUX, MOV, ADPCM_IMA_QT_ENCODER ADPCM_IMA_QT_DECODER WAV_DEMUXER PCM_S16LE_DECODER PCM_S16LE_ENCODER ARESAMPLE_FILTER ATRIM_FILTER) \
                          += fate-mov-ima4-rounded-end
fate-mov-ima4-rounded-end: tests/data/asynth-48000-1.wav
fate-mov-ima4-rounded-end: CMD = transcode wav $(TARGET_PATH)/tests/data/asynth-48000-1.wav mov \
  "-af aresample,atrim=end_sample=448 -movie_timescale 600 -c:a adpcm_ima_qt" "-af aresample -c:a pcm_s16le"

# The second track starts 100 ms late, without an edit list to say so.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MOV) += fate-mov-ima4-frag-delay
fate-mov-ima4-frag-delay: CMD = transcode mov $(TARGET_SAMPLES)/qt-surge-suite/surge-1-16-B-ima4.mov mov \
    "-map 0:a -map 1:a -c copy -t 0.12 -movflags empty_moov" "-map 0:1 -c copy" "" \
    "-itsoffset 0.1 -i $(TARGET_SAMPLES)/qt-surge-suite/surge-1-16-B-ima4.mov"

fate-mov-pcm-remux: tests/data/asynth-44100-1.wav
fate-mov-pcm-remux: CMD = md5 -i $(TARGET_PATH)/tests/data/asynth-44100-1.wav -map 0 -c copy -fflags +bitexact -f mp4
fate-mov-pcm-remux: CMP = oneline
fate-mov-pcm-remux: REF = 0e17606ac1d7f4071c9bbacc7d521da1

# Both files need 4096 index entries, one per video frame or 1024 PCM samples.
FATE_MOV_FFMPEG-$(call ALLYES, TESTSRC_FILTER RAWVIDEO_ENCODER MOV_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-index-alloc
FATE_MOV_FFMPEG-$(call ALLYES, SINE_FILTER PCM_S16LE_ENCODER MOV_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-index-alloc-pcm
fate-mov-index-alloc:     INDEX_INPUT = -filter_complex testsrc=s=4x2 -frames:v 4096 -c:v rawvideo -threads 1
fate-mov-index-alloc-pcm: INDEX_INPUT = -filter_complex sine=samples_per_frame=1024 -frames:a 4096 -c:a pcm_s16le
fate-mov-index-alloc fate-mov-index-alloc-pcm: libavformat/tests/seek$(EXESUF)
fate-mov-index-alloc fate-mov-index-alloc-pcm: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error $(INDEX_INPUT) -f mov -y" "libavformat/tests/seek$(EXESUF) -check-index-allocation 4096" mov
fate-mov-index-alloc fate-mov-index-alloc-pcm: CMP = null

FATE_MOV_FFMPEG-$(call TRANSCODE, RAWVIDEO, MOV, TESTSRC_FILTER SETPTS_FILTER) += fate-mov-vfr
fate-mov-vfr: CMD = md5 -filter_complex testsrc=size=2x2:duration=1,setpts=N*N:strip_fps=1 -c rawvideo -fflags +bitexact -f mov

FATE_MOV_FFMPEG-$(call TRANSCODE, DFPWM, MOV, LAVFI_INDEV SINE_FILTER ATRIM_FILTER PCM_S16LE_DECODER ARESAMPLE_FILTER) += fate-mov-dfpwm-last-packet
fate-mov-dfpwm-last-packet: CMD = transcode lavfi "sine=r=48000,atrim=end_sample=85" mov "-auto_conversion_filters -c:a dfpwm -movie_timescale 48000" "-c copy"
fate-mov-vfr: CMP = oneline
fate-mov-vfr: REF = 77864128b6a824f6f3f1ea70c1877551

# Probed trims at the SBR core rate follow the output rate.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, AAC_DEMUXER AAC_ADTSTOASC_BSF SETTS_BSF MP4_MUXER \
                                              MOV_DEMUXER AAC_DECODER FILE_PROTOCOL) += fate-mov-heaac-frag-core-rate-skip
fate-mov-heaac-frag-core-rate-skip: CMD = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_SAMPLES)/audiomatch/tones_afconvert_44100_stereo_aac_he.adts \
    -c copy -frames:a 3 -bsf:a aac_adtstoasc,setts=duration=if(eq(N\\,2)\\,546/(22050*TB)\\,DURATION) \
    -movie_timescale 44100 -flags +bitexact -fflags +bitexact \
    -movflags empty_moov+delay_moov+frag_keyframe -frag_duration 40000 -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -read_intervals %+\#1,0% -show_entries \
    stream=sample_rate,time_base:packet=pts,duration:packet_side_data=skip_samples,discard_padding:frame=pts,nb_samples \
    -print_format compact" mp4 279 "\0144"

# The QuickTime user data list has to carry the composer atom the demuxer
# already reads: without it a mov to mov remux dropped the tag.
FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, PCM_S16LE, MOV, WAV_DEMUXER ARESAMPLE_FILTER) += fate-mov-composer-metadata
fate-mov-composer-metadata: tests/data/asynth-44100-2.wav
fate-mov-composer-metadata: CMD = transcode wav ./tests/data/asynth-44100-2.wav mov \
    "-af aresample -c:a pcm_s16le -t 0.05 -metadata composer=Bach" \
    "-af aresample -c:a pcm_s16le" "-show_entries format_tags"

# 3GPP loci location: coordinate rounding, altitude clipping and UTF-8 truncation.
tests/data/mov-loci-location.txt: TAG = GEN
tests/data/mov-loci-location.txt: | tests/data
	$(M){ printf 'location=+00.03125-000.15625+32767.999999/'; \
	    i=0; while test $$i -lt 50; do printf '\303\251'; i=$$((i + 1)); done; } > $@

FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, PCM_S16LE, MP4 MOV, WAV_DEMUXER ARESAMPLE_FILTER) \
                       += fate-mov-mp4-loci fate-mov-mp4-loci-no-altitude
fate-mov-mp4-loci fate-mov-mp4-loci-no-altitude: tests/data/asynth-44100-2.wav
fate-mov-mp4-loci: tests/data/mov-loci-location.txt
fate-mov-mp4-loci: CMD = transcode wav ./tests/data/asynth-44100-2.wav mp4 \
    "-af aresample -c:a pcm_s16le -t 0.05 -/metadata $(TARGET_PATH)/tests/data/mov-loci-location.txt -metadata:s:a language=scc" \
    "-af aresample -c:a pcm_s16le" "-show_entries format_tags=location:stream_tags=language"
fate-mov-mp4-loci-no-altitude: CMD = transcode wav ./tests/data/asynth-44100-2.wav mp4 \
    "-af aresample -c:a pcm_s16le -t 0.05 -metadata location=-33.8568+151.2153/" \
    "-af aresample -c:a pcm_s16le" "-show_entries format_tags=location"

# A moov larger than the output buffer has to be written whole on nonseekable output.
tests/data/mov-large-comment: | tests/data
	$(M)awk 'BEGIN { printf "comment="; for (i = 0; i < 33000; i++) printf "x" }' > $@

FATE_MOV_FFMPEG-$(call ALLYES, COLOR_FILTER WRAPPED_AVFRAME_DECODER MPEG4_ENCODER MOV_MUXER MD5_PROTOCOL FILE_PROTOCOL) += fate-mov-frag-large-comment
fate-mov-frag-large-comment: tests/data/mov-large-comment
fate-mov-frag-large-comment: CMD = md5pipe -filter_complex color=s=2x2:r=1 -frames:v 1 -c:v mpeg4 -threads:v 1 -bitexact \
    -/metadata $(TARGET_PATH)/tests/data/mov-large-comment -movflags empty_moov+frag_keyframe -f mov

# The 3GPP TS 26.244 user data boxes have to be read back with their languages.
FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MPEG4, TGP MOV, LAVFI_INDEV COLOR_FILTER WRAPPED_AVFRAME_DECODER) += fate-mov-3gp-udta-metadata
fate-mov-3gp-udta-metadata: CMD = transcode lavfi "color=s=32x32:r=1:d=1" 3gp \
    "-c:v mpeg4 -metadata:s:v language=fil-PH -metadata:s:v title=Video -metadata:s:v title-fre=Video \
     -metadata title=Title -metadata artist=Artist -metadata author=Author \
     -metadata genre=Genre -metadata comment=Comment -metadata album=Album -metadata track=7 \
     -metadata copyright=Copyright -metadata date=2024 \
     -metadata title-eng=Title -metadata artist-eng=Artist -metadata author-eng=Author \
     -metadata genre-fre=Genre -metadata comment-eng=Comment -metadata album-eng=Album \
     -metadata copyright-eng=Copyright" \
    "-c copy" "-show_entries format_tags:stream_tags=language,title,title-fre"

# QuickTime keys are kept, generic tags replace the equivalent ones.
# The author must not replace the artist.
FATE_MOV_FFMPEG_FFPROBE-$(call REMUX, MOV, MPEG4_ENCODER LAVFI_INDEV COLOR_FILTER WRAPPED_AVFRAME_DECODER) += fate-mov-qt-metadata fate-mov-mdta-location
fate-mov-qt-metadata: CMD = transcode lavfi color=s=2x2:r=1:d=1 mov "-c:v mpeg4 -threads 1 \
     -metadata artist=Performer -metadata author=Writer \
     -metadata com.apple.quicktime.make=Apple -metadata com.apple.quicktime.model=iPhone \
     -metadata com.apple.quicktime.creationdate=2026-11-13T15:24:50-0800 \
     -metadata com.apple.quicktime.location.ISO6709=+51.3889+006.8611/ \
     -metadata com.apple.quicktime.content.identifier=Kept -metadata content.identifier=Unrelated \
     -metadata model=Edited -metadata location=+48.8584+002.2945/" \
    "-c copy" "-show_entries format_tags"

# The rounded loci must not replace or be joined to the exact locations.
fate-mov-mdta-location: CMD = transcode lavfi color=s=2x2:r=1:d=1 mov "-c:v mpeg4 -threads 1 \
     -metadata location=+48.858435+002.294481/Paris -metadata location-fre=+48.858435+002.294481/Paris \
     -metadata com.apple.quicktime.location.ISO6709=+51.388912+006.861134/ -movflags use_metadata_tags" \
    "-c copy" "-show_entries format_tags"

# The QuickTime location and capture date are written as loci and date in mp4.
# The author, sort tags and purchase date are written to ilst.
FATE_MOV_FFMPEG_FFPROBE-$(call REMUX, MP4 MOV, MPEG4_ENCODER LAVFI_INDEV COLOR_FILTER WRAPPED_AVFRAME_DECODER) += fate-mov-qt-metadata-mp4
fate-mov-qt-metadata-mp4: CMD = transcode lavfi color=s=2x2:r=1:d=1 mp4 "-c:v mpeg4 -threads 1 \
     -metadata author=Writer -metadata sort_name=Name -metadata sort_artist=Artist -metadata sort_album_artist=Album_Artist \
     -metadata sort_album=Album -metadata sort_composer=Composer -metadata sort_show=Show -metadata purchase_date=2010-04-28 \
     -metadata com.apple.quicktime.creationdate=2026-11-13T15:24:50-0800 \
     -metadata com.apple.quicktime.location.ISO6709=+51.3889+006.8611/" \
    "-c copy" "-show_entries format_tags"

# yuv2 defaults to full range BT.601; a colr matrix or a decoder option still takes precedence.
MOV_YUV2_FILTERS = COLOR FORMAT SCALE
FATE_MOV_FFMPEG_FFPROBE-$(call FILTERDEMDECENCMUX, $(MOV_YUV2_FILTERS), MOV, RAWVIDEO, RAWVIDEO, MOV) \
    += fate-mov-yuv2-color-default fate-mov-yuv2-color-range
FATE_MOV_FFMPEG_FFPROBE-$(call FILTERDEMDECENCMUX, $(MOV_YUV2_FILTERS) SETPARAMS, MOV, RAWVIDEO, RAWVIDEO, MOV) \
    += fate-mov-yuv2-color-colr

MOV_YUV2_SRC = color=c=black:s=32x32:r=1:d=1,format=yuv422p
MOV_YUV2_COLR_SRC = $(MOV_YUV2_SRC),setparams=colorspace=bt709:color_primaries=bt709:color_trc=bt709
MOV_YUV2_GEN = $(FFMPEG) -nostdin -v error -filter_complex $(1) \
    -pix_fmt yuyv422 -color_range pc -c:v rawvideo -tag:v yuv2 \
    -threads 1 -flags +bitexact -fflags +bitexact -f mov -y
MOV_YUV2_PROBE = ffprobe$(PROGSSUF)$(EXESUF) -v error -bitexact \
    -show_entries frame=color_range,color_space -of default=nw=1

fate-mov-yuv2-color-default: CMD = run_with_temp \
    "$(call MOV_YUV2_GEN,$(MOV_YUV2_SRC))" "$(MOV_YUV2_PROBE)" mov
fate-mov-yuv2-color-colr: CMD = run_with_temp \
    "$(call MOV_YUV2_GEN,$(MOV_YUV2_COLR_SRC))" "$(MOV_YUV2_PROBE)" mov
fate-mov-yuv2-color-range: CMD = run_with_temp \
    "$(call MOV_YUV2_GEN,$(MOV_YUV2_SRC))" "$(MOV_YUV2_PROBE) -color_range tv" mov

# The numeric QuickTime keys keep their type through a remux, a non-number
# stays a string. The float32 3effffff (0.49999997) must not round to 0.5.
# The location stays exact and is not repeated as loci.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, COLOR_FILTER MPEG4_ENCODER MOV_MUXER \
                                      MOV_DEMUXER FRAMECRC_MUXER         \
                                      FILE_PROTOCOL PIPE_PROTOCOL)       \
                                      += fate-mov-mdta-numeric
tests/data/mov-mdta-numeric.mov: TAG = GEN
tests/data/mov-mdta-numeric.mov: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error \
	    -filter_complex color=c=black:s=2x2:r=1 -frames:v 1 -c:v mpeg4 -threads 1 \
	    -flags +bitexact -fflags +bitexact -movflags use_metadata_tags \
	    -metadata com.apple.quicktime.full-frame-rate-playback-intent=1 \
	    -metadata com.apple.quicktime.live-photo.auto=1 \
	    -metadata com.apple.quicktime.live-photo.vitality-score=0.49999997 \
	    -metadata com.apple.quicktime.live-photo.vitality-scoring-version=4294967296 \
	    -metadata com.apple.quicktime.location.ISO6709=+48.858435+002.294481/ \
	    -metadata com.apple.quicktime.location.role=north \
	    -metadata com.apple.quicktime.rating.user=-0 \
	    -f mov $(TARGET_PATH)/$@ -y

fate-mov-mdta-numeric: tests/data/mov-mdta-numeric.mov
fate-mov-mdta-numeric: CMD = stream_remux mov tests/data/mov-mdta-numeric.mov "" \
    mov "-map 0 -movflags use_metadata_tags" "" "-c copy" "-show_entries format_tags"

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, COLOR_FILTER SETPTS_FILTER MPEG4_ENCODER \
                                      MOV_MUXER MOV_DEMUXER FILE_PROTOCOL)      \
                                      += fate-mov-vfr-bframes-derived-duration

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, COLOR_FILTER SETPTS_FILTER MPEG4_ENCODER \
                                      MP4_MUXER MOV_DEMUXER FILE_PROTOCOL)      \
                                      += fate-mov-trun-large-sample-duration \
                                         fate-mov-trun-zero-sample-size

# Generate a fragmented VFR file, then replace the last sample duration in
# its first trun with UINT32_MAX.
fate-mov-trun-large-sample-duration: CMD = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error \
    -filter_complex color=c=black:s=2x2:r=1,setpts=N*N \
    -frames:v 10 -fps_mode vfr -c:v mpeg4 -g 5 -bf 0 -q:v 2 -threads 1 \
    -flags +bitexact -fflags +bitexact \
    -movflags empty_moov+frag_keyframe+default_base_moof -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -show_packets \
    -show_entries packet=pts,dts,duration -print_format compact \
    -select_streams v -v 0" mp4 919 "\\0377\\0377\\0377\\0377"

# An explicitly empty sample must not prevent reading the following fragment.
# Set the last sample size in the first trun to zero; its unreferenced payload
# remains in mdat. Disable parsing to observe the empty sample and its duration.
fate-mov-trun-zero-sample-size: CMD = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error \
    -filter_complex color=c=black:s=2x2:r=1,setpts=N*N \
    -frames:v 10 -fps_mode vfr -c:v mpeg4 -g 5 -bf 0 -q:v 2 -threads 1 \
    -flags +bitexact -fflags +bitexact \
    -movflags empty_moov+frag_keyframe+default_base_moof -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -fflags +noparse+nofillin -show_packets \
    -show_entries packet=pts,dts,duration,size,pos -print_format compact \
    -select_streams v -v 0" mp4 923 "\\0000\\0000\\0000\\0000"

# Version 0 composition offsets are unsigned: an offset of 2^31 is accepted.
FATE_MOV_FFMPEG-$(call ALLYES, COLOR_FILTER MPEG4_ENCODER MP4_MUXER FILE_PROTOCOL) \
                += fate-mov-mp4-ctts-v0-boundary
fate-mov-mp4-ctts-v0-boundary: CMD = md5 -filter_complex color=s=2x2:r=1:d=4 \
    -c:v mpeg4 -g 12 -bf 1 -q:v 2 -threads 1 -flags +bitexact -fflags +bitexact \
    -video_track_timescale 1073741824 -f mp4

MOV_NOELST_VIDEO_DELAY_COMPONENTS = COLOR_FILTER SETPTS_FILTER SINE_FILTER \
                                    MPEG4_ENCODER PCM_S16LE_ENCODER \
                                    MP4_MUXER FILE_PROTOCOL

MOV_NOELST_VIDEO_DELAY_FILTER = color=s=2x2:r=24:d=1,setpts=PTS+0.5/TB[v];sine=r=8000:d=1[a]

MOV_NOELST_VIDEO_DELAY = -map [v] -map [a] -fps_mode passthrough \
    -c:v mpeg4 -g 12 -bf 2 -q:v 2 -threads 1 -c:a pcm_s16le \
    -flags +bitexact -fflags +bitexact \
    -use_editlist 0 -movflags +negative_cts_offsets -f mp4

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, $(MOV_NOELST_VIDEO_DELAY_COMPONENTS) MOV_DEMUXER) \
                                    += fate-mov-mp4-noelst-video-delay

# Negative composition offsets hold the reorder delay only: without an edit
# list, video starting 0.5 s after the audio loses its delay.
fate-mov-mp4-noelst-video-delay: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -filter_complex $(MOV_NOELST_VIDEO_DELAY_FILTER) $(MOV_NOELST_VIDEO_DELAY) -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -show_entries format=duration:stream=index,start_time:packet=stream_index,pts,dts \
    -print_format compact -v 0" mp4

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, COLOR_FILTER SETPTS_FILTER SINE_FILTER \
                                      ASETPTS_FILTER ARESAMPLE_FILTER MPEG4_ENCODER \
                                      AAC_ENCODER \
                                      MP4_MUXER MOV_DEMUXER FILE_PROTOCOL)      \
                                      += fate-mov-mp4-noelst-common-origin

# Video and AAC audio sharing a negative origin start together: the audio
# priming does not make the video look delayed.
fate-mov-mp4-noelst-common-origin: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error \
    -filter_complex color=s=2x2:r=24:d=1,setpts=PTS-1/TB[v];sine=r=8000:d=1,asetpts=PTS-1/TB[a] \
    -map [v] -map [a] -fps_mode passthrough \
    -c:v mpeg4 -g 12 -bf 2 -q:v 2 -threads 1 -c:a aac \
    -flags +bitexact -fflags +bitexact \
    -use_editlist 0 -movflags +negative_cts_offsets -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -show_entries stream=index,start_time:packet=stream_index,pts,dts \
    -print_format compact -v 0" mp4

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, COLOR_FILTER SETTB_FILTER SETPTS_FILTER \
                                      SINE_FILTER MPEG4_ENCODER PCM_S16LE_ENCODER \
                                      MP4_MUXER MOV_DEMUXER FILE_PROTOCOL)      \
                                      += fate-mov-mp4-noelst-frag-delay

# Fragmented output keeps no start delay: reordering at a 1e9 timescale would
# overflow the 32-bit offsets once the first fragment is written.
fate-mov-mp4-noelst-frag-delay: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error \
    -filter_complex color=s=2x2:r=1:d=5,settb=1/1000,setpts=PTS+0.5/TB[v];sine=r=8000:d=5[a] \
    -map [v] -map [a] -fps_mode passthrough \
    -c:v mpeg4 -g 12 -bf 2 -q:v 2 -threads 1 -c:a pcm_s16le \
    -flags +bitexact -fflags +bitexact -video_track_timescale 1000000000 \
    -use_editlist 0 -movflags +negative_cts_offsets -frag_duration 1000000 -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -select_streams v -show_entries stream=start_time:packet=pts,dts \
    -print_format compact -v 0" mp4

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, FILE_PROTOCOL MOV_DEMUXER MP4_MUXER) += fate-mov-frag-open-gop-tfra-empty-moov
# An eager moov cannot write an edit, even when edits are enabled.
fate-mov-frag-open-gop-tfra-empty-moov: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -fflags +bitexact -copyts -i $(TARGET_SAMPLES)/h264/twofields_packet.mp4 -map 0:v -c copy \
    -output_ts_offset -0.066733 -avoid_negative_ts disabled -use_editlist 1 -movflags empty_moov+negative_cts_offsets+frag_keyframe -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -bitexact -use_mfra_for pts -read_intervals %+\#1 -show_entries packet=pts,dts,flags -of compact -select_streams v" mp4

FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MXF, MOV_DEMUXER H264_DECODER H264_PARSER) += fate-mov-mp4-frag-open-gop-wait
# The first fragment waits for audio, so its leading picture is composed at tfdt.
fate-mov-mp4-frag-open-gop-wait: CMD = transcode mxf $(TARGET_SAMPLES)/h264/SonyXAVC_LongGOP_green_pixelation_early_Frames.MXF mp4 \
    "-map 0:v -map 0:a:0 -c copy -movflags +negative_cts_offsets+delay_moov -use_editlist 0 -frag_size 1 -write_btrt 0" "-c copy"

# A video track that starts after the audio gets a longer first sample.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, SETTS_BSF) += fate-mov-mp4-video-late-start
fate-mov-mp4-video-late-start: CMD = transcode mov $(TARGET_SAMPLES)/filter/cropdetect.mp4 mp4 \
    "-c copy -bsf:v setts=pts=PTS+1200:dts=DTS+1200 -t 0.2 -write_btrt 0" "-c copy"

# The same after audio fragments were written.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV, SETTS_BSF) += fate-mov-mp4-frag-video-late-start
fate-mov-mp4-frag-video-late-start: CMD = transcode mov $(TARGET_SAMPLES)/filter/cropdetect.mp4 mp4 \
    "-c copy -bsf:v setts=pts=PTS+1200:dts=DTS+1200 -t 0.2 -movflags empty_moov -frag_duration 40000" "-c copy"

# Fragments written while the video has no buffered sample keep its timestamps.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV) += fate-mov-mp4-hybrid-frag-every-frame
fate-mov-mp4-hybrid-frag-every-frame: CMD = transcode mov $(TARGET_SAMPLES)/mov/amve.mov mp4 \
    "-map 0:v -map 1:a -c copy -frames:v 12 -movflags +hybrid_fragmented+frag_every_frame" "-c copy" "" \
    "-i $(TARGET_SAMPLES)/mov/aac-2048-priming.mov"

# The start shared by the tracks is not in the durations and indexes either.
FATE_MOV_FFMPEG_SAMPLES-$(call REMUX, MP4 MOV) += fate-mov-mp4-frag-start-offset
fate-mov-mp4-frag-start-offset: CMD = transcode mov $(TARGET_SAMPLES)/mov/aac-2048-priming.mov mp4 \
    "-c copy -output_ts_offset 5 -t 0.3 -frag_duration 100000 -movflags +global_sidx" "-c copy"

# Read fragmented files that end with an mfra box, by walking the fragments
# (walk) and with the mfra as the fragment index (pts, dts): seek just before
# and at the start of a fragment that is not loaded yet, then read the whole
# file. Probing is limited so that it does not load the fragments first.
FATE_MOV_MFRA = fate-mov-mfra-elst fate-mov-mfra-moov fate-mov-mfra-negcts \
                fate-mov-mfra-nobframes fate-mov-mfra-ismv

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, COLOR_FILTER MPEG4_ENCODER MP4_MUXER \
                                      ISMV_MUXER MOV_DEMUXER FILE_PROTOCOL) \
                                      += $(FATE_MOV_MFRA:%=%-walk) \
                                         $(FATE_MOV_MFRA:%=%-pts)  \
                                         $(FATE_MOV_MFRA:%=%-dts)  \
                                         fate-mov-mfra-elst-tfra   \
                                         fate-mov-mfra-stale-pts   \
                                         fate-mov-mfra-sparse-pts  \
                                         fate-mov-mfra-sparseismv-pts

fate-mov-mfra-%: CMD = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error \
    -filter_complex color=c=black:s=2x2:r=10 \
    -frames:v 30 -c:v mpeg4 -g 6 -q:v 2 -threads 1 \
    -flags +bitexact -fflags +bitexact $(MFRA_MUX) -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -analyzeduration 0 -fpsprobesize 0 $(MFRA_MODE) \
    -read_intervals $(MFRA_SEEK) \
    -show_entries stream=start_time,duration:packet=pts,dts,flags,pos \
    -print_format compact" $(MFRA_EXT) $(MFRA_PATCH)

fate-mov-mfra-%-pts: MFRA_MODE = -use_mfra_for pts
fate-mov-mfra-%-dts: MFRA_MODE = -use_mfra_for dts

MFRA_MUX_ELST  = -bf 2 -movflags frag_keyframe+delay_moov -f mp4
MFRA_SEEK_ELST = 2.39%+\#2,1.2%+\#2,0%

# B-frames with positive composition offsets and an edit list.
fate-mov-mfra-elst-%: MFRA_MUX  = $(MFRA_MUX_ELST)
fate-mov-mfra-elst-%: MFRA_SEEK = $(MFRA_SEEK_ELST)
fate-mov-mfra-elst-%: MFRA_EXT  = mp4

# The same, with the timestamps taken from the mfra instead of the tfdt.
fate-mov-mfra-elst-tfra: MFRA_MODE = -use_mfra_for pts -use_tfdt 0

# The same, with the first group of pictures in the moov.
fate-mov-mfra-moov-%: MFRA_MUX  = -bf 2 -movflags frag_keyframe -f mp4
fate-mov-mfra-moov-%: MFRA_SEEK = 2.49%+\#2,1.3%+\#2,0%
fate-mov-mfra-moov-%: MFRA_EXT  = mp4

# B-frames with negative composition offsets, as in CMAF.
fate-mov-mfra-negcts-%: MFRA_MUX  = -bf 2 -movflags frag_keyframe+empty_moov+default_base_moof+negative_cts_offsets -f mp4
fate-mov-mfra-negcts-%: MFRA_SEEK = 2.49%+\#2,1.3%+\#2,0%
fate-mov-mfra-negcts-%: MFRA_EXT  = mp4

fate-mov-mfra-nobframes-%: MFRA_MUX  = -bf 0 -movflags frag_keyframe+empty_moov -f mp4
fate-mov-mfra-nobframes-%: MFRA_SEEK = $(MFRA_SEEK_ELST)
fate-mov-mfra-nobframes-%: MFRA_EXT  = mp4

# Smooth Streaming fragments have no tfdt.
fate-mov-mfra-ismv-%: MFRA_MUX  = -bf 2 -f ismv
fate-mov-mfra-ismv-%: MFRA_SEEK = 2.49%+\#2,1.3%+\#2,0%
fate-mov-mfra-ismv-%: MFRA_EXT  = ismv

# An mfra that does not match the fragments: add 8 to the moof offset of each
# of the 6 tfra entries, as if a box had been inserted ahead of the fragments.
fate-mov-mfra-stale-%: MFRA_MUX   = $(MFRA_MUX_ELST)
fate-mov-mfra-stale-%: MFRA_SEEK  = $(MFRA_SEEK_ELST)
fate-mov-mfra-stale-%: MFRA_EXT   = mp4
fate-mov-mfra-stale-%: MFRA_PATCH = 2130 "\\0003\\0104" 2149 "\\0004\\0005" \
                                    2168 "\\0004\\0346" 2187 "\\0005\\0307" \
                                    2206 "\\0006\\0251" 2225 "\\0007\\0212"

# An mfra that does not list every fragment, which ISO/IEC 14496-12 allows:
# keep the tfra entries of the first, third and fifth of the 6 fragments.
fate-mov-mfra-sparse-%: MFRA_MUX   = $(MFRA_MUX_ELST)
fate-mov-mfra-sparse-%: MFRA_SEEK  = $(MFRA_SEEK_ELST)
fate-mov-mfra-sparse-%: MFRA_EXT   = mp4
fate-mov-mfra-sparse-%: MFRA_PATCH = 2115 "\\0003" 2141 "\\0060" \
                                     2149 "\\0004\\0336" 2160 "\\0140" \
                                     2168 "\\0006\\0241"

# The same with Smooth Streaming fragments, which have no tfdt, after a seek to
# a listed fragment and back to the start.
fate-mov-mfra-sparseismv-%: MFRA_MUX   = -bf 0 -f ismv
fate-mov-mfra-sparseismv-%: MFRA_SEEK  = 1.2%+\#1,0%
fate-mov-mfra-sparseismv-%: MFRA_EXT   = ismv
fate-mov-mfra-sparseismv-%: MFRA_PATCH = 1965 "\\0003" 1990 "\\0267\\0033\\0000" \
                                         1999 "\\0004\\0336" 2008 "\\0001\\0156\\0066" \
                                         2018 "\\0006\\0251"

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, ANULLSRC_FILTER PCM_S16BE_ENCODER \
                                      MOV_MUXER MOV_DEMUXER FILE_PROTOCOL)       \
                                      += fate-mov-stsd-v2-sample-rate-nan \
                                         fate-mov-stsd-v2-sample-rate-overflow \
                                         fate-mov-stsd-v2-sample-rate-negative \
                                         fate-mov-stsd-v2-sample-rate-zero

# A version 2 SoundDescription stores the sample rate as a double. Requesting
# a rate that does not fit the legacy 16.16 field makes the muxer write one,
# and empty_moov puts it ahead of mdat, so the double always starts at offset
# 489 of the generated file. The tests below replace it with values that must
# not be converted to codecpar->sample_rate.
#
# The diagnostic also identifies which check rejected the file: it prints the
# double, while the later sample_rate check runs after the conversion and can
# only report its result.
MOV_STSD_V2_GEN = $(FFMPEG) -nostdin -v error \
    -filter_complex anullsrc=cl=stereo:r=96000 \
    -t 0.01 -c:a pcm_s16be -threads 1 \
    -flags +bitexact -fflags +bitexact -movflags empty_moov+frag_keyframe \
    -f mov -y
MOV_STSD_V2_PROBE = ffprobe$(PROGSSUF)$(EXESUF) -v error \
    -show_entries stream=sample_rate -print_format compact

# NaN: converting it to an integer is undefined.
fate-mov-stsd-v2-sample-rate-nan: CMD = run_with_patched_temp \
    "$(MOV_STSD_V2_GEN)" "$(MOV_STSD_V2_PROBE)" mov \
    489 "\\0177\\0370\\0000\\0000\\0000\\0000\\0000\\0000" ; test $$? -ne 0
fate-mov-stsd-v2-sample-rate-nan: CMP = grep
fate-mov-stsd-v2-sample-rate-nan: REF = Invalid sample rate nan

# INT_MAX + 1: the smallest positive double that does not fit an int.
fate-mov-stsd-v2-sample-rate-overflow: CMD = run_with_patched_temp \
    "$(MOV_STSD_V2_GEN)" "$(MOV_STSD_V2_PROBE)" mov \
    489 "\\0101\\0340\\0000\\0000\\0000\\0000\\0000\\0000" ; test $$? -ne 0
fate-mov-stsd-v2-sample-rate-overflow: CMP = grep
fate-mov-stsd-v2-sample-rate-overflow: REF = Invalid sample rate 2.14748e+09

# A negative rate fits an int, and is rejected for being negative.
fate-mov-stsd-v2-sample-rate-negative: CMD = run_with_patched_temp \
    "$(MOV_STSD_V2_GEN)" "$(MOV_STSD_V2_PROBE)" mov \
    489 "\\0277\\0360\\0000\\0000\\0000\\0000\\0000\\0000" ; test $$? -ne 0
fate-mov-stsd-v2-sample-rate-negative: CMP = grep
fate-mov-stsd-v2-sample-rate-negative: REF = Invalid sample rate -1

# Zero must stay accepted: mov_finalize_stsd_codec() then falls back to the
# media timescale, which is 96000 here.
fate-mov-stsd-v2-sample-rate-zero: CMD = run_with_patched_temp \
    "$(MOV_STSD_V2_GEN)" "$(MOV_STSD_V2_PROBE)" mov \
    489 "\\0000\\0000\\0000\\0000\\0000\\0000\\0000\\0000"

MOV_VIDEO_EDIT_DEPS = LAVFI_INDEV COLOR_FILTER SCALE_FILTER WRAPPED_AVFRAME_DECODER RAWVIDEO_ENCODER \
                      RAWVIDEO_DECODER MOV_MUXER MOV_DEMUXER FILE_PROTOCOL
# Track timescale, edit duration in octal milliseconds, optional bitstream filter.
MOV_VIDEO_EDIT_END = run_with_patched_temp \
    "$(FFMPEG) -nostdin -v error -f lavfi -i color=s=2x2:r=24 -frames:v 5 -c:v rawvideo -pix_fmt uyvy422 \
    $(3) -video_track_timescale $(1) -flags +bitexact -fflags +bitexact -f mov -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -show_entries frame=pts,duration -of compact=p=0" mov \
    316 "\\0000\\0000\\0000\\0$(2)"

# At 84 ms the third picture starts inside the edit even on a 24 Hz clock.
# A finer clock also resolves its 16-tick presentation duration.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, $(MOV_VIDEO_EDIT_DEPS)) += fate-mov-video-edit-end
fate-mov-video-edit-end: CMD = $(call MOV_VIDEO_EDIT_END,24,124) && $(call MOV_VIDEO_EDIT_END,24000,124)

# The edit ends at 175 ms, inside three pictures with PTS 125.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, $(MOV_VIDEO_EDIT_DEPS) SETTS_BSF) += fate-mov-video-edit-tied
fate-mov-video-edit-tied: CMD = $(call MOV_VIDEO_EDIT_END,1000,257,-bsf:v setts=pts=if(N\\,3+2*gt(N\\,3)\\,0):dts=DTS)

# Stream copy keeps the trim of a FLAC sample shorter than its frame.
tests/data/mov-flac-short-last.mp4: TAG = GEN
tests/data/mov-flac-short-last.mp4: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -filter_complex sine=r=48000,atrim=end_sample=10240 \
	    -c:a flac -frame_size 1024 -bsf:a 'setts=duration=if(eq(N\,9)\,512\,DURATION)' \
	    -flags +bitexact -fflags +bitexact -y $(TARGET_PATH)/$@

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ATRIM_FILTER FLAC_ENCODER SETTS_BSF \
                                      MP4_MUXER MOV_DEMUXER FLAC_DECODER FRAMECRC_MUXER \
                                      FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-flac-short-last-remux
fate-mov-flac-short-last-remux: tests/data/mov-flac-short-last.mp4
fate-mov-flac-short-last-remux: CMD = transcode mov $(TARGET_PATH)/tests/data/mov-flac-short-last.mp4 mp4 \
  "-c copy" "-c copy" "-show_entries frame=pts,nb_samples -of compact"

# Stream copy keeps the trim of an ALAC sample shorter than its frame in fragments.
tests/data/mov-alac-short-last.mp4: TAG = GEN
tests/data/mov-alac-short-last.mp4: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -filter_complex sine=r=48000,atrim=end_sample=8192 \
	    -c:a alac -frame_size 4096 -bsf:a 'setts=duration=if(eq(N\,1)\,2048\,DURATION)' \
	    -flags +bitexact -fflags +bitexact -y $(TARGET_PATH)/$@

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ATRIM_FILTER ARESAMPLE_FILTER ALAC_ENCODER SETTS_BSF \
                                      MP4_MUXER MOV_DEMUXER ALAC_DECODER FRAMECRC_MUXER \
                                      FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-alac-short-last-frag-remux
fate-mov-alac-short-last-frag-remux: tests/data/mov-alac-short-last.mp4
fate-mov-alac-short-last-frag-remux: CMD = transcode mov $(TARGET_PATH)/tests/data/mov-alac-short-last.mp4 mp4 \
  "-c copy -movflags +delay_moov+frag_keyframe" "-c copy" "-show_entries frame=pts,nb_samples -of compact"

# The first pass ends with 340 samples. The next pass starts on the coded clock.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, AAC_DECODER SETTS_BSF MP4_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-aac-frag-gap
fate-mov-aac-frag-gap: CMD = ffmpeg -stream_loop 1 -i $(TARGET_SAMPLES)/mov/aac-2048-priming.mov -map 0:a -c copy \
    -frames:a 218 -bsf:a 'setts=ts=N*1024' -use_editlist 0 -movflags +delay_moov+frag_keyframe+skip_trailer -f mp4 - | \
    probe -v error -show_entries packet=dts,duration:packet_side_data=discard_padding -of csv=p=0 pipe:0 | tail -n 2

# The gap is an empty edit, the sample before it keeps its duration.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, AAC_DECODER SETTS_BSF MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-aac-gap
fate-mov-aac-gap: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_SAMPLES)/mov/aac-2048-priming.mov -map 0:a -c copy \
    -frames:a 8 -bsf:a setts=ts=PTS+gt(N\\,3)*48000 -fflags +bitexact -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -show_entries packet=pts,duration -of csv=p=0" mp4

# The gap starts a fragment, also while the second track has no data.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, SETTS_BSF MP4_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-aac-frag-gap-first
fate-mov-aac-frag-gap-first: CMD = ffmpeg -i $(TARGET_SAMPLES)/mov/aac-2048-priming.mov -map 0:a -map 0:a -c copy \
    -frames:a 6 -bsf:a:0 "setts=ts=PTS+gt(N\\,3)*48000" -bsf:a:1 setts=ts=PTS+96000 -movflags +delay_moov+frag_keyframe -f mp4 - | \
    probe -v error -select_streams 0 -show_entries packet=pts,duration -of csv=p=0 pipe:0

# A gap in the first moov starts a fragment too.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, SETTS_BSF MP4_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-aac-frag-gap-moov
fate-mov-aac-frag-gap-moov: CMD = ffmpeg -i $(TARGET_SAMPLES)/mov/aac-2048-priming.mov -map 0:a -c copy \
    -frames:a 9 -bsf:a "setts=ts=PTS+gt(N\\,3)*48000" -frag_duration 1200000 -f mp4 - | \
    probe -v error -show_entries packet=pts,duration -of csv=p=0 pipe:0

# The second fragment starts at the retained end of the first AAC packet.
tests/data/mov-aac-frag-contiguous-trim.mp4: TAG = GEN
tests/data/mov-aac-frag-contiguous-trim.mp4: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -ignore_editlist 1 \
	    -i $(TARGET_SAMPLES)/mov/aac-2048-priming.mov -map 0:a -c:a copy -frames:a 4 \
	    -bsf:a 'setts=ts=N*1024-512*gt(N\,0):duration=1024-512*eq(N\,0)' \
	    -use_editlist 0 -movflags +empty_moov+frag_every_frame -f mp4 -y $(TARGET_PATH)/$@

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, AAC_DECODER SETTS_BSF MP4_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-aac-frag-contiguous-trim fate-mov-aac-hybrid-contiguous-trim
fate-mov-aac-frag-contiguous-trim fate-mov-aac-hybrid-contiguous-trim fate-mov-aac-trim-video-fragment: tests/data/mov-aac-frag-contiguous-trim.mp4
fate-mov-aac-hybrid-contiguous-trim fate-mov-aac-trim-video-fragment: REF = $(SRC_PATH)/tests/ref/fate/mov-aac-frag-contiguous-trim
fate-mov-aac-frag-contiguous-trim: CMD = ffmpeg -i $(TARGET_PATH)/tests/data/mov-aac-frag-contiguous-trim.mp4 -map 0:a -c:a copy \
    -movflags +delay_moov+frag_keyframe -f mp4 - | \
    probe -v error -select_streams a -show_entries frame=pts,nb_samples -of csv=p=0 pipe:0

# An audio trim inside a video GOP starts a new audio run in the same moof.
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, AAC_DECODER SETTS_BSF MP4_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL TESTSRC2_FILTER MPEG4_ENCODER) += fate-mov-aac-trim-video-fragment
fate-mov-aac-trim-video-fragment: CMD = cleanfiles="$$cleanfiles $$outfile.mp4 $$outfile.trace" && \
    ffmpeg -i $(TARGET_PATH)/$(filter %.mp4,$^) -filter_complex "testsrc2=size=128x96:rate=100:duration=0.09[v]" \
    -map "[v]" -map 0:a -c:v mpeg4 -g 100 -threads:v 1 -c:a copy -min_frag_duration 1000000 \
    -movflags +delay_moov+frag_keyframe+omit_tfhd_offset -f mp4 -y "$$(target_path "$$outfile.mp4")" && \
    probe -v trace -select_streams a -show_entries frame=pts,nb_samples -of csv=p=0 "$$(target_path "$$outfile.mp4")" 2> "$$outfile.trace" && \
    test "$$(grep -c "type:.moof. parent:.root." "$$outfile.trace")" -eq 1

# The initial table ends with the same short packet when the first moov is populated.
fate-mov-aac-hybrid-contiguous-trim: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_PATH)/tests/data/mov-aac-frag-contiguous-trim.mp4 -map 0:a -c:a copy -movflags +frag_every_frame -f mp4 -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -select_streams a -show_entries frame=pts,nb_samples -of csv=p=0" mp4

FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, AAC_DECODER SETTS_BSF MP4_MUXER MOV_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-aac-quicktime-contiguous-trim
fate-mov-aac-quicktime-contiguous-trim: tests/data/mov-aac-frag-contiguous-trim.mp4
fate-mov-aac-quicktime-contiguous-trim: REF = $(SRC_PATH)/tests/ref/fate/mov-aac-frag-contiguous-trim
fate-mov-aac-quicktime-contiguous-trim: CMD = run_with_temp \
    "$(FFMPEG) -nostdin -v error -i $(TARGET_PATH)/$(filter %.mp4,$^) -map 0:a -c:a copy -use_editlist 1 -movflags +frag_every_frame -f mov -y" \
    "ffprobe$(PROGSSUF)$(EXESUF) -v error -select_streams a -show_entries frame=pts,nb_samples -of csv=p=0" mov

# Add an edit before the only one of a fragmented file from the MP4 muxer, for
# tests that then write two edits at offset 264: grow the four boxes around it.
MOV_ADD_EDIT = for o in 24 140 240 248; do \
        set -- $$(od -An -v -tu1 -j $$o -N 4 $(1)) && s=$$(( ($$1 * 256 + $$2) * 65536 + $$3 * 256 + $$4 + 12 )) && \
        printf "$$(printf '\\%03o\\%03o\\%03o\\%03o' $$((s >> 24)) $$((s >> 16 & 255)) $$((s >> 8 & 255)) $$((s & 255)))" | \
            dd of=$(1) bs=1 seek=$$o conv=notrunc 2>/dev/null || exit 1; \
    done && \
    { dd if=$(1) bs=1 count=260 2>/dev/null; printf '\000\000\000\002\000\000\000\000\000\000\000\000\000\001\000\000'; \
      dd if=$(1) bs=1 skip=264 2>/dev/null; } > $(1).tmp && mv $(1).tmp $(1)

# Cut 100 samples out of the middle of one AAC packet. Compare the entire
# decode across a free box between the shared packet and its preroll.
tests/data/mov-aac-forward-cut.mp4: TAG = GEN
tests/data/mov-aac-forward-cut.mp4: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -bitexact -filter_complex sine=r=48000:d=4.032 \
	    -c:a aac -b:a 300k -movie_timescale 48000 -use_editlist 1 \
	    -movflags +delay_moov+frag_every_frame+default_base_moof+skip_trailer -y $(TARGET_PATH)/$@
	$(M)$(call MOV_ADD_EDIT,$@)
	$(M)printf '\000\002\060\144\000\000\000\000\000\001\000\000\000\000\307\070\000\002\060\310' | \
	    dd of=$@ bs=1 seek=264 conv=notrunc 2>/dev/null

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ARESAMPLE_FILTER AAC_ENCODER AAC_DECODER \
                                      PCM_S16LE_ENCODER PCM_S16LE_MUXER MP4_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-aac-forward-cut-pipe
fate-mov-aac-forward-cut-pipe: tests/data/mov-aac-forward-cut.mp4
fate-mov-aac-forward-cut-pipe: CMD = cleanfiles="$$cleanfiles $$outfile.pcm" && \
    ffmpeg -xerror -auto_conversion_filters -i $(TARGET_PATH)/$(filter %.mp4,$^) -f s16le - > "$$outfile.pcm" && \
    test "$$(wc -c < "$$outfile.pcm")" -eq 388920 && \
    end=$$(probe -v error -ignore_editlist 1 -show_entries packet=dts,size,pos -of csv=p=0 $(TARGET_PATH)/$(filter %.mp4,$^) | \
          awk -F, "\$$1 == 142336 { print \$$2 + \$$3 }") && test -n "$$end" && \
    { dd if="$(filter %.mp4,$^)" bs=1 count="$$end" 2>/dev/null; printf "\000\002\000\010free"; \
      dd if=/dev/zero bs=65536 count=2 2>/dev/null; dd if="$(filter %.mp4,$^)" bs=1 skip="$$end" 2>/dev/null; } | \
    ffmpeg -xerror -auto_conversion_filters -i pipe:0 -f s16le - | cmp "$$outfile.pcm" -
fate-mov-aac-forward-cut-pipe: CMP = null

# With an empty sample table, fragments extend the last edit past 500 ticks.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ARESAMPLE_FILTER AAC_ENCODER \
                                      MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-aac-frag-edit-extend
fate-mov-aac-frag-edit-extend: CMD = run_with_patched_temp \
  "$(FFMPEG) -nostdin -v error -filter_complex sine=r=48000:d=2 -c:a aac \
  -movflags +delay_moov -frag_duration 500000 -use_editlist 1 -flags +bitexact -fflags +bitexact -f mp4 -y" \
  "ffprobe$(PROGSSUF)$(EXESUF) -v error -count_packets -show_entries stream=nb_read_packets,duration_ts -of csv=p=0" \
  mp4 272 "\\000\\000\\001\\364"

# Presentation tick 24000 maps to media tick 168000 in the fragment index.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ARESAMPLE_FILTER AAC_ENCODER \
                                      MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-aac-frag-edit-seek
fate-mov-aac-frag-edit-seek: CMD = run_with_patched_temp \
  "$(FFMPEG) -nostdin -v error -filter_complex sine=r=48000:d=5 -c:a aac -movie_timescale 48000 \
  -movflags +delay_moov+frag_every_frame+default_base_moof -use_editlist 1 -flags +bitexact -fflags +bitexact -f mp4 -y" \
  "ffprobe$(PROGSSUF)$(EXESUF) -v error -use_mfra_for dts -read_intervals 0.5%+\#1 -show_entries packet=pts,flags -of csv=p=0" \
  mp4 264 "\\000\\001\\167\\000\\000\\002\\062\\200"
fate-mov-aac-frag-edit-seek: CMP = oneline
fate-mov-aac-frag-edit-seek: REF = 23936,K__

# Keep the sidx duration after a sparse read, also when a media-time gap
# between the initial movie and its two fragments is absent from the index.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ARESAMPLE_FILTER AAC_ENCODER \
                                      MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-sidx-open-duration
MOV_SIDX_DURATION = tests/data/mov-sidx-open-duration
$(MOV_SIDX_DURATION).mp4: TAG = GEN
$(MOV_SIDX_DURATION).mp4: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -filter_complex sine=f=0:r=48000:d=0.8 \
	    -c:a aac -use_editlist 1 -movie_timescale 48000 -movflags +global_sidx+skip_trailer \
	    -frag_duration 300000 -flags +bitexact -fflags +bitexact -f mp4 -y $(TARGET_PATH)/$@

MOV_SIDX_DURATION_PROBE = probe -v error -show_entries stream=duration_ts -of csv=p=0
MOV_SIDX_DURATION_READ = $(MOV_SIDX_DURATION_PROBE) -read_intervals 0.35%+\#1 -count_packets
fate-mov-sidx-open-duration: $(MOV_SIDX_DURATION).mp4
fate-mov-sidx-open-duration: CLEANFILES = $(MOV_SIDX_DURATION).mp4 $(MOV_SIDX_DURATION)-gap.mp4
fate-mov-sidx-open-duration: CMD = $(MOV_SIDX_DURATION_PROBE) $(TARGET_PATH)/$(MOV_SIDX_DURATION).mp4 && \
    $(MOV_SIDX_DURATION_READ) $(TARGET_PATH)/$(MOV_SIDX_DURATION).mp4 && \
    cp $(MOV_SIDX_DURATION).mp4 $(MOV_SIDX_DURATION)-gap.mp4 && \
    patch_bytes $(MOV_SIDX_DURATION)-gap.mp4 264 "\\000\\000\\070\\000" && \
    patch_bytes $(MOV_SIDX_DURATION)-gap.mp4 1010 "\\000\\000\\100\\000" && \
    patch_bytes $(MOV_SIDX_DURATION)-gap.mp4 1178 "\\000\\000\\174\\000" && \
    $(MOV_SIDX_DURATION_READ) $(TARGET_PATH)/$(MOV_SIDX_DURATION)-gap.mp4

# A global sidx spans two edits separated by a single media tick. After a
# backward seek inserts an earlier fragment, the next seek must use its new index.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ARESAMPLE_FILTER AAC_ENCODER \
                                      MP4_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-aac-frag-sparse-seek
tests/data/mov-aac-frag-sparse.mp4: TAG = GEN
tests/data/mov-aac-frag-sparse.mp4: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -filter_complex sine=r=48000:d=8 -c:a aac \
	    -movie_timescale 48000 -movflags +delay_moov+frag_every_frame+default_base_moof+global_sidx+skip_trailer \
	    -use_editlist 1 -flags +bitexact -fflags +bitexact -y $(TARGET_PATH)/$@ && $(call MOV_ADD_EDIT,$@) && \
	    printf '\000\001\167\377\000\000\000\000\000\001\000\000\000\004\150\000\000\001\170\000' | dd of=$@ bs=1 seek=264 conv=notrunc 2>/dev/null && \
	    printf '\000\000\004\000' | dd of=$@ bs=1 seek=806 conv=notrunc 2>/dev/null && \
	    printf '\000\000\003\377' | dd of=$@ bs=1 seek=1922 conv=notrunc 2>/dev/null
fate-mov-aac-frag-sparse-seek: tests/data/mov-aac-frag-sparse.mp4
fate-mov-aac-frag-sparse-seek: CMD = probe -v error -nofind_stream_info -read_intervals 0%+\#1,5%+\#1,0.2%+\#1,1%+\#1 \
  -show_entries packet=pts -of csv=p=0 $(TARGET_PATH)/$(filter %.mp4,$^)

# Replace the generated edits at a fixed offset.
MOV_VIDEO_EDITS = $(addprefix tests/data/mov-video-,forward-gap.mp4 later-key.mp4 reordered-gap.mp4 p-edit.mp4 pyramid-cut.mp4 pyramid-key.mp4)
tests/data/mov-video-forward-gap.mp4 tests/data/mov-video-later-key.mp4: EDIT_INPUT = -filter_complex testsrc2=s=320x240:r=25:d=4 -c:v mpeg4 -g 25 -bf 0 -q:v 2 -threads:v 1
# Keep decoding reference frames through a one-frame gap between media edits.
tests/data/mov-video-forward-gap.mp4: EDIT_BYTES = \000\000\005\310\000\000\000\000\000\001\000\000\000\000\011\260\000\000\005\360
# Start on a later keyframe; the pipe must still return it.
tests/data/mov-video-later-key.mp4: EDIT_BYTES = \000\000\001\340\000\000\003\350\000\001\000\000\000\000\001\340\000\000\007\320
# H.264 starting on a B-picture, skipping media [400, 440). On a pipe, the open edit
# lasts until the last frame presented ends.
tests/data/mov-video-reordered-gap.mp4 tests/data/mov-video-p-edit.mp4: EDIT_INPUT = -i $(TARGET_SAMPLES)/h264/h264_3bf_nopyramid_nobsrestriction.mp4 -map 0:v:0 -c:v copy
tests/data/mov-video-reordered-gap.mp4: EDIT_BYTES = \000\000\001\100\000\000\000\120\000\001\000\000\000\000\002\130\000\000\001\270
# The second edit starts on a P-picture with a longer reorder delay than the
# first; like QuickTime, it is presented at the edit start.
tests/data/mov-video-p-edit.mp4: EDIT_BYTES = \000\000\001\150\000\000\000\050\000\001\000\000\000\000\001\150\000\000\002\010
# A reference B-picture decodes across the cut but is presented by the preceding edit.
tests/data/mov-video-pyramid-cut.mp4 tests/data/mov-video-pyramid-key.mp4: EDIT_INPUT = -stream_loop 3 -i $(TARGET_SAMPLES)/h264/h264_3bf_pyramid_nobsrestriction.mp4 -map 0:v:0 -c:v copy
tests/data/mov-video-pyramid-cut.mp4: EDIT_BYTES = \000\000\000\170\000\000\000\120\000\001\000\000\000\000\015\230\000\000\002\130
# The first edit still needs a picture decoded after its endpoint; the next edit starts on a keyframe.
tests/data/mov-video-pyramid-key.mp4: EDIT_BYTES = \000\000\002\060\000\000\000\120\000\001\000\000\000\000\013\270\000\000\004\070
$(MOV_VIDEO_EDITS): TAG = GEN
$(MOV_VIDEO_EDITS): ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error $(EDIT_INPUT) -movie_timescale 1000 -video_track_timescale 1000 \
	    -movflags +delay_moov+default_base_moof+frag_every_frame+skip_trailer -use_editlist 1 \
	    -flags +bitexact -fflags +bitexact -y $(TARGET_PATH)/$@ && $(call MOV_ADD_EDIT,$@) && \
	    printf '$(EDIT_BYTES)' | dd of=$@ bs=1 seek=264 conv=notrunc 2>/dev/null

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, TESTSRC2_FILTER MPEG4_ENCODER MPEG4_DECODER MP4_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-video-forward-gap-pipe fate-mov-video-later-key-pipe
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, H264_PARSER H264_DECODER MP4_MUXER MOV_DEMUXER RAWVIDEO_ENCODER RAWVIDEO_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-video-reordered-gap-pipe
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, H264_PARSER H264_DECODER MP4_MUXER MOV_DEMUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-video-pyramid-cut-pipe fate-mov-video-pyramid-key-pipe
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, H264_PARSER H264_DECODER MP4_MUXER MOV_DEMUXER RAWVIDEO_ENCODER FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-video-p-edit-pipe
MOV_PIPE_CHECKS = $(MOV_VIDEO_EDITS:tests/data/%.mp4=fate-%-pipe)
$(MOV_PIPE_CHECKS): fate-%-pipe: tests/data/%.mp4
$(MOV_PIPE_CHECKS): CMD = cat $(filter %.mp4,$^) | \
    probe -v error -count_frames -show_entries stream=nb_read_frames,duration_ts -of csv=p=0 pipe:0
$(MOV_PIPE_CHECKS): CMP = oneline
fate-mov-video-forward-gap-pipe: REF = 3960,99
fate-mov-video-later-key-pipe: REF = 2480,62
fate-mov-video-reordered-gap-pipe: CMD = cleanfiles="$$cleanfiles $$outfile.mp4 $$outfile.yuv" && \
    ffmpeg -xerror -i pipe:0 -map 0:v -c copy -video_track_timescale 1000 -f mp4 -y "$$(target_path "$$outfile.mp4")" < "$(filter %.mp4,$^)" && \
    ffmpeg -xerror -i pipe:0 -fps_mode passthrough -f rawvideo - < "$(filter %.mp4,$^)" > "$$outfile.yuv" && \
    ffmpeg -xerror -i "$$(target_path "$$outfile.mp4")" -fps_mode passthrough -f rawvideo - | cmp "$$outfile.yuv" - && \
    probe -v error -count_frames -show_entries stream=nb_read_frames,duration_ts -of csv=p=0 "$$(target_path "$$outfile.mp4")"
fate-mov-video-reordered-gap-pipe: REF = 920,23
fate-mov-video-p-edit-pipe: CMD = framecrc -i pipe:0 -fps_mode passthrough < "$(filter %.mp4,$^)"
fate-mov-video-p-edit-pipe: CMP = diff

# A seek into the second edit must decode the same pictures as linear playback.
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, H264_PARSER H264_DECODER MP4_MUXER MOV_DEMUXER RAWVIDEO_ENCODER RAWVIDEO_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-video-reordered-gap-seek
fate-mov-video-reordered-gap-seek: tests/data/mov-video-reordered-gap.mp4
fate-mov-video-reordered-gap-seek: CMD = cleanfiles="$$cleanfiles $$outfile.yuv" && \
    ffmpeg -abort_on empty_output -i "$(TARGET_PATH)/$(filter %.mp4,$^)" -ss 0.32 -frames:v 6 -fps_mode passthrough -f rawvideo - > "$$outfile.yuv" && \
    ffmpeg -ss 0.32 -i "$(TARGET_PATH)/$(filter %.mp4,$^)" -frames:v 6 -fps_mode passthrough -f rawvideo - | cmp "$$outfile.yuv" -
fate-mov-video-reordered-gap-seek: CMP = null
fate-mov-video-pyramid-cut-pipe: CMD = ffmpeg -xerror -i pipe:0 -map 0:v -c copy -movflags +empty_moov -f mp4 - < "$(filter %.mp4,$^)" > /dev/null && \
    probe -v error -count_frames -show_entries stream=nb_read_frames,duration_ts -of csv=p=0 pipe:0 < "$(filter %.mp4,$^)"
fate-mov-video-pyramid-cut-pipe: REF = 3600,90
fate-mov-video-pyramid-key-pipe: CMD = ffmpeg -xerror -i pipe:0 -map 0:v -c copy -movflags +empty_moov -f mp4 - < "$(filter %.mp4,$^)" > /dev/null && \
    probe -v error -count_frames -show_entries stream=nb_read_frames -of csv=p=0 "$(TARGET_PATH)/$(filter %.mp4,$^)" && \
    probe -v error -count_frames -show_entries stream=nb_read_frames -of csv=p=0 pipe:0 < "$(filter %.mp4,$^)"
fate-mov-video-pyramid-key-pipe: CMP = diff

# The last fragment supplies the whole track edit, with or without an initial list.
FATE_MOV_FFPROBE-$(call ALLYES, MOV_DEMUXER FILE_PROTOCOL) += fate-mov-aac-frag-edit-update
fate-mov-aac-frag-edit-update: CLEANFILES = tests/data/fate/mov-aac-frag-only-edit.mov
fate-mov-aac-frag-edit-update: CMD = probe -v error -read_intervals 4.98% \
    -show_entries stream=duration_ts:packet=pts,duration:packet_side_data=discard_padding -of compact \
    $(TARGET_SAMPLES)/mov/aac-fragmented-v1.mov && \
    cp "$(SAMPLES)/mov/aac-fragmented-v1.mov" tests/data/fate/mov-aac-frag-only-edit.mov && \
    patch_bytes tests/data/fate/mov-aac-frag-only-edit.mov 76322 free && \
    probe -v error -show_entries stream=duration_ts -of compact "$(TARGET_PATH)/tests/data/fate/mov-aac-frag-only-edit.mov"

# Create VFR B-frames whose presentation durations are not a permutation of
# the STTS sample deltas.
tests/data/mov-vfr-bframes-derived-duration.mov: TAG = GEN
tests/data/mov-vfr-bframes-derived-duration.mov: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error \
	    -filter_complex "color=c=black:s=2x2:r=1,setpts=N+N*N" \
	    -frames:v 3 -fps_mode vfr -c:v mpeg4 -bf 2 -q:v 2 -threads 1 \
	    -flags +bitexact -fflags +bitexact \
	    -f mov $(TARGET_PATH)/$@ -y

fate-mov-vfr-bframes-derived-duration: tests/data/mov-vfr-bframes-derived-duration.mov
fate-mov-vfr-bframes-derived-duration: CMD = probe -show_packets -show_entries packet=pts,dts,duration -print_format compact -select_streams v -v 0 $(TARGET_PATH)/tests/data/mov-vfr-bframes-derived-duration.mov

FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, FLAC, MP4 MOV, WAV_DEMUXER PCM_S16LE_DECODER IAMFENC IAMFDEC) += fate-mov-mp4-iamf-stereo
fate-mov-mp4-iamf-stereo: tests/data/asynth-44100-2.wav tests/data/streamgroups/audio_element-stereo tests/data/streamgroups/mix_presentation-stereo
fate-mov-mp4-iamf-stereo: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-mov-mp4-iamf-stereo: CMD = transcode wav $(SRC) mp4 " \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/audio_element-stereo \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/mix_presentation-stereo \
  -streamid 0:0 -c:a flac -t 1" "-c:a copy -map 0" \
  "-show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_stream=index,id:stream_group_stream_disposition"

# Two audio elements and a mix presentation whose id equals the id of the first audio element.
FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, FLAC, MP4 MOV, WAV_DEMUXER PCM_S16LE_DECODER IAMFENC IAMFDEC) += fate-mov-mp4-iamf-stereo-id-collision
fate-mov-mp4-iamf-stereo-id-collision: tests/data/asynth-44100-2.wav tests/data/streamgroups/audio_element-stereo tests/data/streamgroups/audio_element-stereo-2 tests/data/streamgroups/mix_presentation-stereo-id-1
fate-mov-mp4-iamf-stereo-id-collision: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-mov-mp4-iamf-stereo-id-collision: CMD = transcode wav $(SRC) mp4 " \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/audio_element-stereo \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/audio_element-stereo-2 \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/mix_presentation-stereo-id-1 \
  -map 0:a -map 0:a -streamid 0:0 -streamid 1:1 -c:a flac -t 1" "-c:a copy -map 0" \
  "-show_entries stream_group=index,id,nb_streams,type:stream_group_stream=index,id:stream=index,id,duration_ts"

FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, FLAC, MP4 MOV, WAV_DEMUXER PCM_S16LE_DECODER ARESAMPLE_FILTER CHANNELMAP_FILTER IAMFENC IAMFDEC) += fate-mov-mp4-iamf-5_1_4
fate-mov-mp4-iamf-5_1_4: tests/data/asynth-44100-10.wav tests/data/filtergraphs/iamf_5_1_4 tests/data/streamgroups/audio_element-5_1_4 tests/data/streamgroups/mix_presentation-5_1_4
fate-mov-mp4-iamf-5_1_4: SRC = $(TARGET_PATH)/tests/data/asynth-44100-10.wav
fate-mov-mp4-iamf-5_1_4: CMD = transcode wav $(SRC) mp4 "-auto_conversion_filters \
  -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/iamf_5_1_4 \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/audio_element-5_1_4 \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/mix_presentation-5_1_4 \
  -streamid 0:0 -streamid 1:1 -streamid 2:2 -streamid 3:3 -streamid 4:4 -streamid 5:5 -map [FRONT] -map [SIDE] -map [CENTER] -map [LFE] -map [TOP_FRONT] -map [TOP_BACK] -c:a flac -t 1" "-c:a copy -map 0" \
  "-show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_stream=index,id:stream_group_stream_disposition"

# The only IAMF substream and the video track both have ID 1. Check that
# audio packets are not delivered on the video stream.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, MOV_DEMUXER MP4_MUXER IAMFDEC IAMFENC FILE_PROTOCOL WAV_DEMUXER PCM_S16LE_DECODER RAWVIDEO_DEMUXER RAWVIDEO_DECODER MPEG4_ENCODER MPEG4_DECODER FLAC_ENCODER FLAC_DECODER) += fate-mov-mp4-iamf-stream-id-one
fate-mov-mp4-iamf-stream-id-one: tests/data/mov-mp4-iamf-stream-id-one.mp4
fate-mov-mp4-iamf-stream-id-one: CMD = probe -count_packets -show_entries stream=id,codec_name,nb_read_packets -of compact $(TARGET_PATH)/tests/data/mov-mp4-iamf-stream-id-one.mp4

tests/data/mov-mp4-iamf-stream-id-one.mp4: TAG = GEN
tests/data/mov-mp4-iamf-stream-id-one.mp4: tests/data/asynth-44100-2.wav tests/data/vsynth1.yuv ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/ffmpeg$(PROGSSUF)$(EXESUF) -nostdin -v error -y -i $(TARGET_PATH)/$< \
	    -f rawvideo -s 352x288 -pix_fmt yuv420p -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
	    -map 1:v -map 0:a -streamid 1:1 -c:v mpeg4 -c:a flac -frame_size:a 441 -t 0.04 \
	    -stream_group type=iamf_audio_element:id=1:st=1,layer=ch_layout=stereo \
	    -stream_group 'type=iamf_mix_presentation:id=2:stg=0,submix=parameter_id=100:parameter_rate=44100|element=stg=0:parameter_id=101:parameter_rate=44100|layout=sound_system=stereo' \
	    $(TARGET_PATH)/$@

# Test muxing an IAMF track alongside a video one, with video as the first track.
tests/data/mov-mp4-iamf-7_1_4-video-first.mp4: TAG = GEN
tests/data/mov-mp4-iamf-7_1_4-video-first.mp4: tests/data/asynth-44100-12.wav tests/data/vsynth1.yuv tests/data/filtergraphs/iamf_7_1_4 tests/data/streamgroups/audio_element-7_1_4-2 tests/data/streamgroups/mix_presentation-7_1_4
tests/data/mov-mp4-iamf-7_1_4-video-first.mp4: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
  -f wav -i $(TARGET_PATH)/tests/data/asynth-44100-12.wav \
  -f rawvideo -s 352x288 -pix_fmt yuv420p -flags +bitexact -sws_flags +accurate_rnd+bitexact -i $(TARGET_PATH)/tests/data/vsynth1.yuv \
  -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/iamf_7_1_4 \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/audio_element-7_1_4-2 \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/mix_presentation-7_1_4 \
  -streamid 0:1 -streamid 1:2 -streamid 2:3 -streamid 3:4 -streamid 4:5 -streamid 5:6 -streamid 6:7 -streamid 7:8 -map 1:v:0 -map "[FRONT]" -map "[TOP_FRONT]" -map "[CENTER]" -map "[LFE]" -map "[SIDE]" -map "[BACK]" -map "[TOP_BACK]" \
  -flags +bitexact -c:a flac -idct simple -dct fastint -sws_flags +accurate_rnd+bitexact -flags +bitexact -threads 1 -c:v mpeg4 -t 1 -fflags +bitexact -f mp4 $(TARGET_PATH)/tests/data/mov-mp4-iamf-7_1_4-video-first.mp4 -y 2>/dev/null

# Demux everything
FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MPEG4, MP4 MOV, WAV_DEMUXER FLAC_ENCODER FLAC_DECODER RAWVIDEO_DEMUXER RAWVIDEO_DECODER PCM_S16LE_DECODER ARESAMPLE_FILTER CHANNELMAP_FILTER IAMFENC IAMFDEC) += fate-mov-mp4-iamf-7_1_4-video-first
fate-mov-mp4-iamf-7_1_4-video-first: tests/data/mov-mp4-iamf-7_1_4-video-first.mp4
fate-mov-mp4-iamf-7_1_4-video-first: CMD = stream_demux mp4 $(TARGET_PATH)/tests/data/mov-mp4-iamf-7_1_4-video-first.mp4 \
  "" "-c:a copy -c:v copy -map 0" \
  "-show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_stream=index,id:stream_group_stream_disposition:stream=index,id"

# Demux the first stream in the IAMF struct
FATE_MOV_FFMPEG-$(call TRANSCODE, MPEG4, MP4 MOV, WAV_DEMUXER FLAC_ENCODER FLAC_DECODER RAWVIDEO_DEMUXER RAWVIDEO_DECODER PCM_S16LE_DECODER ARESAMPLE_FILTER CHANNELMAP_FILTER IAMFENC IAMFDEC) += fate-mov-mp4-iamf-7_1_4-video-first-2
fate-mov-mp4-iamf-7_1_4-video-first-2: tests/data/mov-mp4-iamf-7_1_4-video-first.mp4
fate-mov-mp4-iamf-7_1_4-video-first-2: CMD = stream_demux mp4 $(TARGET_PATH)/tests/data/mov-mp4-iamf-7_1_4-video-first.mp4 \
  "" "-c:a copy -map 0:g:0:0" \

# Demux the fourth stream in the IAMF struct. See 16ee3d8d99a2
FATE_MOV_FFMPEG-$(call TRANSCODE, MPEG4, MP4 MOV, WAV_DEMUXER FLAC_ENCODER FLAC_DECODER RAWVIDEO_DEMUXER RAWVIDEO_DECODER PCM_S16LE_DECODER ARESAMPLE_FILTER CHANNELMAP_FILTER IAMFENC IAMFDEC) += fate-mov-mp4-iamf-7_1_4-video-first-3
fate-mov-mp4-iamf-7_1_4-video-first-3: tests/data/mov-mp4-iamf-7_1_4-video-first.mp4
fate-mov-mp4-iamf-7_1_4-video-first-3: CMD = stream_demux mp4 $(TARGET_PATH)/tests/data/mov-mp4-iamf-7_1_4-video-first.mp4 \
  "" "-c:a copy -map 0:g:0:3" \

# Test muxing an IAMF track alongside a video one, with video as the last track. Also, use stream ids as track ids.
FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MPEG4, MP4 MOV, WAV_DEMUXER FLAC_ENCODER FLAC_DECODER RAWVIDEO_DEMUXER RAWVIDEO_DECODER PCM_S16LE_DECODER ARESAMPLE_FILTER CHANNELMAP_FILTER IAMFENC IAMFDEC) += fate-mov-mp4-iamf-7_1_4-video-last
fate-mov-mp4-iamf-7_1_4-video-last: tests/data/asynth-44100-12.wav tests/data/vsynth1.yuv tests/data/filtergraphs/iamf_7_1_4 tests/data/streamgroups/audio_element-7_1_4 tests/data/streamgroups/mix_presentation-7_1_4
fate-mov-mp4-iamf-7_1_4-video-last: SRC = $(TARGET_PATH)/tests/data/asynth-44100-12.wav
fate-mov-mp4-iamf-7_1_4-video-last: SRC2 = $(TARGET_PATH)/tests/data/vsynth1.yuv
fate-mov-mp4-iamf-7_1_4-video-last: CMD = transcode wav $(SRC) mp4 "-auto_conversion_filters \
  -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/iamf_7_1_4 \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/audio_element-7_1_4 \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/mix_presentation-7_1_4 \
  -streamid 0:1 -streamid 1:2 -streamid 2:3 -streamid 3:4 -streamid 4:5 -streamid 5:6 -streamid 6:7 -streamid 7:8 -map [FRONT] -map [TOP_FRONT] -map [CENTER] -map [LFE] -map [SIDE] -map [BACK] -map [TOP_BACK] -map 1:v:0 -use_stream_ids_as_track_ids true -c:a flac -c:v mpeg4 -t 1" "-c:a copy -c:v copy -map 0" \
  "-show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_stream=index,id:stream_group_stream_disposition:stream=index,id" \
  "-f rawvideo -s 352x288 -pix_fmt yuv420p -i $(SRC2)"

FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, FLAC, MP4 MOV, WAV_DEMUXER PCM_S16LE_DECODER ARESAMPLE_FILTER CHANNELMAP_FILTER IAMFENC IAMFDEC) += fate-mov-mp4-iamf-ambisonic_1
fate-mov-mp4-iamf-ambisonic_1: tests/data/asynth-44100-4.wav tests/data/filtergraphs/iamf_ambisonic_1 tests/data/streamgroups/audio_element-ambisonic_1 tests/data/streamgroups/mix_presentation-ambisonic_1
fate-mov-mp4-iamf-ambisonic_1: SRC = $(TARGET_PATH)/tests/data/asynth-44100-4.wav
fate-mov-mp4-iamf-ambisonic_1: CMD = transcode wav $(SRC) mp4 "-auto_conversion_filters \
  -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/iamf_ambisonic_1 \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/audio_element-ambisonic_1 \
  -/stream_group $(TARGET_PATH)/tests/data/streamgroups/mix_presentation-ambisonic_1 \
  -streamid 0:0 -streamid 1:1 -streamid 2:2 -streamid 3:3 -map [MONO0] -map [MONO1] -map [MONO2] -map [MONO3] -c:a flac -t 1" "-c:a copy -map 0" \
  "-show_entries stream_group=index,id,nb_streams,type:stream_group_components:stream_group_disposition:stream_group_tags:stream_group_stream=index,id:stream_group_stream_disposition"

# Encode-path injection of -stereo3d into MP4 st3d (requires unofficial).
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, FILE_PROTOCOL PIPE_PROTOCOL FRAMECRC_MUXER \
                                             RAWVIDEO_DEMUXER RAWVIDEO_DECODER \
                                             MPEG4_ENCODER MPEG4_DECODER MP4_MUXER MOV_DEMUXER) \
                          += fate-mov-stereo3d-sbs-mp4
fate-mov-stereo3d-sbs-mp4: tests/data/vsynth1.yuv
fate-mov-stereo3d-sbs-mp4: CMD = transcode rawvideo $(TARGET_PATH)/tests/data/vsynth1.yuv mp4 \
  "-c:v mpeg4 -qscale:v 10 -stereo3d:v sbsl -strict unofficial -frames:v 2" \
  "-c:v copy" "-show_entries stream_side_data_list" "" "" "-s 352x288 -pix_fmt yuv420p"

# chpl titles are limited to 255 bytes; truncation must not split a UTF-8
# character. 3gp is used because MP4/MOV read the chapter track, not chpl.
tests/data/chpl-utf8.ffmeta: TAG = COPY
tests/data/chpl-utf8.ffmeta: $(SRC_PATH)/tests/chpl-utf8.ffmeta | tests/data
	$(M)cp $< $@
fate-mov-chpl-utf8: tests/data/chpl-utf8.ffmeta
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, COLOR_FILTER MPEG4_ENCODER FFMETADATA_DEMUXER TGP_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-chpl-utf8
fate-mov-chpl-utf8: CMD = run_with_temp "$(FFMPEG) -nostdin -v error -filter_complex color=c=black:s=2x2:r=1 -f ffmetadata -i $(TARGET_PATH)/tests/data/chpl-utf8.ffmeta -map_chapters 0 -frames:v 1 -c:v mpeg4 -threads 1 -flags +bitexact -fflags +bitexact -f 3gp -y" "ffprobe$(PROGSSUF)$(EXESUF) -loglevel error -bitexact -show_chapters" 3gp

# WAV groups several ADPCM blocks in a packet and does not set frame_size;
# the last packet of an encoded MOV is shorter than its block.
MOV_ADPCM_SRC = $(foreach C, adpcm_ms adpcm_ima_wav, tests/data/mov-$(C).wav tests/data/mov-$(C).mov)
$(MOV_ADPCM_SRC): TAG = GEN
$(MOV_ADPCM_SRC): ffmpeg$(PROGSSUF)$(EXESUF) tests/data/asynth-44100-2.wav | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -fflags +bitexact -i $(TARGET_PATH)/tests/data/asynth-44100-2.wav -t 0.1 -c:a $(patsubst mov-%,%,$(basename $(@F))) -flags +bitexact -fflags +bitexact -y $(TARGET_PATH)/$@

# A shortened last block keeps its duration in a fragment.
tests/data/mov-adpcm_ima_qt-trim.mov: TAG = GEN
tests/data/mov-adpcm_ima_qt-trim.mov: ffmpeg$(PROGSSUF)$(EXESUF) tests/data/asynth-44100-1.wav | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -i $(TARGET_PATH)/tests/data/asynth-44100-1.wav -c:a adpcm_ima_qt -t 0.02 -use_editlist 0 -flags +bitexact -fflags +bitexact -y $(TARGET_PATH)/$@

FATE_MOV_FFMPEG_FFPROBE-$(call REMUX, MOV, WAV_DEMUXER PCM_S16LE_DECODER ADPCM_IMA_QT_ENCODER ARESAMPLE_FILTER) += fate-mov-adpcm-ima-qt-frag-trim
fate-mov-adpcm-ima-qt-frag-trim: tests/data/mov-adpcm_ima_qt-trim.mov
fate-mov-adpcm-ima-qt-frag-trim: CMD = transcode mov $(TARGET_PATH)/tests/data/mov-adpcm_ima_qt-trim.mov mov \
  "-c:a copy -movflags +frag_keyframe+empty_moov -use_editlist 1" "-c copy" "-show_entries stream=duration_ts"

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER ASPLIT_FILTER PCM_S16LE_ENCODER SETTS_BSF MOV_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-pcm-empty-edit-duration
fate-mov-pcm-empty-edit-duration: CMD = run_with_temp \
  "$(FFMPEG) -nostdin -v error -filter_complex sine=r=44100:samples_per_frame=1000,asplit -frames:a 1 -c:a pcm_s16le -bsf:a:1 setts=ts=TS+441 -movie_timescale 44100 -y" \
  "ffprobe$(PROGSSUF)$(EXESUF) -v error -select_streams a:1 -show_entries packet=pts,duration -of csv=p=0" mov
fate-mov-pcm-empty-edit-duration: CMP = oneline
fate-mov-pcm-empty-edit-duration: REF = 441,1000

# A late start in fragments is in tfdt, not in an empty edit.
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, SINE_FILTER PCM_S16LE_ENCODER MOV_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-frag-late-start
fate-mov-frag-late-start: CMD = run_with_temp \
  "$(FFMPEG) -nostdin -v error -filter_complex sine=r=44100:samples_per_frame=1000 -frames:a 1 -c:a pcm_s16le -output_ts_offset 1 -use_editlist 1 -movflags +frag_keyframe+delay_moov -y" \
  "ffprobe$(PROGSSUF)$(EXESUF) -v error -ignore_editlist 1 -show_entries packet=pts -of csv=p=0" mov
fate-mov-frag-late-start: CMP = oneline
fate-mov-frag-late-start: REF = 44100

# The 882-sample trim is rounded down on a coarser 1024 Hz movie clock.
FATE_MOV_FFMPEG_FFPROBE-$(call REMUX, MOV, WAV_DEMUXER PCM_S16LE_DECODER ADPCM_IMA_QT_ENCODER ARESAMPLE_FILTER) += fate-mov-adpcm-ima-qt-flat-trim
fate-mov-adpcm-ima-qt-flat-trim: tests/data/mov-adpcm_ima_qt-trim.mov
fate-mov-adpcm-ima-qt-flat-trim: CMD = transcode mov $(TARGET_PATH)/tests/data/mov-adpcm_ima_qt-trim.mov mov \
  "-c:a copy -movie_timescale 1024 -use_editlist 1" "-c copy" "-show_entries stream=duration_ts"

FATE_MOV_FFMPEG-$(call ENCDEC2, ADPCM_G726, PCM_S16LE, WAV, MOV_MUXER MOV_DEMUXER PIPE_PROTOCOL CRC_MUXER ARESAMPLE_FILTER) += fate-mov-g726-remux
fate-mov-g726-remux: tests/data/asynth-8000-1.wav
fate-mov-g726-remux: CMD = cleanfiles="$$cleanfiles $$outfile.wav" && \
    ffmpeg -auto_conversion_filters -i $(TARGET_PATH)/tests/data/asynth-8000-1.wav -c:a g726 -b:a 32k -f wav - > "$$outfile.wav" && \
    patch_bytes "$$outfile.wav" 28 "\000\000\000\000" && \
    ffmpeg -i pipe:0 -c:a copy -movflags empty_moov -f mov - < "$$outfile.wav" | crc -i pipe:0 -c:a pcm_s16le
fate-mov-g726-remux: CMP = oneline
fate-mov-g726-remux: REF = CRC=0x3d8a5138

# The decoder needs the code size from the WAVE header, the muxer the block length.
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, WAV_DEMUXER MOV_MUXER MOV_DEMUXER ADPCM_SANYO_DECODER PCM_S16LE_ENCODER ARESAMPLE_FILTER CRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-adpcm-sanyo-remux
fate-mov-adpcm-sanyo-remux: CMD = cleanfiles="$$cleanfiles $$outfile.mov" && \
    ffmpeg -i $(TARGET_SAMPLES)/sanyo/sanyo-mono-3bit-8000.wav -c copy -y "$$outfile.mov" && \
    crc -i "$$outfile.mov" -af aresample -c:a pcm_s16le
fate-mov-adpcm-sanyo-remux: CMP = oneline
fate-mov-adpcm-sanyo-remux: REF = CRC=0x95d01509

# The last block is shorter than the block alignment.
FATE_MOV_FFMPEG_SAMPLES-$(call ALLYES, WAV_DEMUXER MOV_MUXER MOV_DEMUXER ADPCM_IMA_WAV_DECODER PCM_S16LE_ENCODER ARESAMPLE_FILTER CRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-ima-wav-3bit
fate-mov-ima-wav-3bit: CMD = ffmpeg -i $(TARGET_SAMPLES)/wav/IMAADPCM_3bits.wav -c copy -movflags empty_moov -f mov - | \
    crc -i pipe:0 -map 0:a -map 0:a -filter:a:0 aresample -c:a:0 pcm_s16le -c:a:1 copy
fate-mov-ima-wav-3bit: CMP = oneline
fate-mov-ima-wav-3bit: REF = CRC=0xf797ff8c

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, ADPCM_MS_ENCODER ADPCM_MS_DECODER PCM_S16LE_DECODER PCM_S16LE_ENCODER WAV_MUXER WAV_DEMUXER MOV_MUXER MOV_DEMUXER FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-adpcm-ms-remux
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, ADPCM_IMA_WAV_ENCODER ADPCM_IMA_WAV_DECODER PCM_S16LE_DECODER PCM_S16LE_ENCODER ARESAMPLE_FILTER WAV_MUXER WAV_DEMUXER MOV_MUXER MOV_DEMUXER FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-adpcm-ima-wav-remux
fate-mov-adpcm-ms-remux: tests/data/mov-adpcm_ms.wav
fate-mov-adpcm-ms-remux: CMD = transcode wav $(TARGET_PATH)/tests/data/mov-adpcm_ms.wav mov "-c:a copy" "-c:a pcm_s16le" "-show_entries stream=codec_name,sample_rate,channels,duration_ts"
fate-mov-adpcm-ima-wav-remux: tests/data/mov-adpcm_ima_wav.wav
fate-mov-adpcm-ima-wav-remux: CMD = transcode wav $(TARGET_PATH)/tests/data/mov-adpcm_ima_wav.wav mov "-c:a copy" "-af aresample -c:a pcm_s16le" "-show_entries stream=codec_name,sample_rate,channels,duration_ts"

# A single block with both a leading skip and a short duration.
tests/data/mov-adpcm_ms-trim-both.mov: TAG = GEN
tests/data/mov-adpcm_ms-trim-both.mov: ffmpeg$(PROGSSUF)$(EXESUF) tests/data/asynth-44100-1.wav | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -i $(TARGET_PATH)/tests/data/asynth-44100-1.wav -c:a adpcm_ms -t 0.02 -movie_timescale 44100 -output_ts_offset -0.002268 -avoid_negative_ts disabled -use_editlist 1 -flags +bitexact -fflags +bitexact -y $(TARGET_PATH)/$@

FATE_MOV_FFMPEG_FFPROBE-$(call REMUX, MOV, WAV_DEMUXER PCM_S16LE_DECODER ADPCM_MS_ENCODER) += fate-mov-adpcm-ms-mov-remux-trim-both
fate-mov-adpcm-ms-mov-remux-trim-both: tests/data/mov-adpcm_ms-trim-both.mov
fate-mov-adpcm-ms-mov-remux-trim-both: CMD = transcode mov $(TARGET_PATH)/tests/data/mov-adpcm_ms-trim-both.mov mov "-c:a copy -movie_timescale 44100 -use_editlist 1" "-c copy" "-show_entries stream=duration_ts"

# The edit also ends the last packet when the file is read from a pipe.
FATE_MOV_FFMPEG-$(call ALLYES, WAV_DEMUXER PCM_S16LE_DECODER ADPCM_MS_ENCODER MOV_MUXER MOV_DEMUXER FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-adpcm-ms-trim-both-pipe
fate-mov-adpcm-ms-trim-both-pipe: tests/data/mov-adpcm_ms-trim-both.mov
fate-mov-adpcm-ms-trim-both-pipe: CMD = cat tests/data/mov-adpcm_ms-trim-both.mov | framecrc -i pipe:0 -c:a copy

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, ADPCM_MS_ENCODER ADPCM_MS_DECODER PCM_S16LE_DECODER PCM_S16LE_ENCODER WAV_DEMUXER MOV_MUXER MOV_DEMUXER FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-adpcm-ms-mov-remux
FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, ADPCM_IMA_WAV_ENCODER ADPCM_IMA_WAV_DECODER PCM_S16LE_DECODER PCM_S16LE_ENCODER ARESAMPLE_FILTER WAV_DEMUXER MOV_MUXER MOV_DEMUXER FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-adpcm-ima-wav-mov-remux
fate-mov-adpcm-ms-mov-remux: tests/data/mov-adpcm_ms.mov
fate-mov-adpcm-ms-mov-remux: CMD = transcode mov $(TARGET_PATH)/tests/data/mov-adpcm_ms.mov mov "-c:a copy" "-c:a pcm_s16le" "-show_entries stream=codec_name,sample_rate,channels,duration_ts"
fate-mov-adpcm-ima-wav-mov-remux: tests/data/mov-adpcm_ima_wav.mov
fate-mov-adpcm-ima-wav-mov-remux: CMD = transcode mov $(TARGET_PATH)/tests/data/mov-adpcm_ima_wav.mov mov "-c:a copy" "-af aresample -c:a pcm_s16le" "-show_entries stream=codec_name,sample_rate,channels,duration_ts"

FATE_MOV_FFMPEG_FFPROBE-$(call REMUX, MOV, WAV_DEMUXER PCM_S16LE_DECODER ADPCM_MS_ENCODER) += fate-mov-adpcm-ms-mov-remux-no-editlist
fate-mov-adpcm-ms-mov-remux-no-editlist: tests/data/mov-adpcm_ms.mov
fate-mov-adpcm-ms-mov-remux-no-editlist: CMD = transcode mov $(TARGET_PATH)/tests/data/mov-adpcm_ms.mov mov \
  "-c:a copy -use_editlist 0 -movie_timescale 44100" "-c:a copy" "-show_entries stream=duration_ts:format=duration"

FATE_MOV_FFMPEG_FFPROBE-$(call REMUX, MOV, WAV_DEMUXER PCM_S16LE_DECODER ADPCM_MS_ENCODER) += fate-mov-adpcm-ms-remux-delay-moov
fate-mov-adpcm-ms-remux-delay-moov: tests/data/mov-adpcm_ms.mov
fate-mov-adpcm-ms-remux-delay-moov: CMD = transcode mov $(TARGET_PATH)/tests/data/mov-adpcm_ms.mov mov \
  "-c:a copy -movflags +delay_moov -frag_duration 25000" "-c:a copy" "-show_entries stream=duration_ts"

# Title and language metadata written by the muxers.
# Load the UTF-8 value from a file to avoid Wine command-line conversion.
# Use a frame wide enough for MPEG-4 decoder scratch buffers on all targets.
tests/data/mov-encoder.txt: TAG = GEN
tests/data/mov-encoder.txt: | tests/data
	$(M)printf 'encoder=%028d\303\251\303\251' 0 > $@
fate-mov-metadata-lang-mov: tests/data/mov-encoder.txt $(APITESTSDIR)/api-movenc-test$(EXESUF)
MOV_METADATA_LANG_OPTS = -frames:v 1 -c:v mpeg4 -threads 1 -movflags +faststart -metadata title=Title -metadata title-fra=Title -metadata:s:v title=Video -metadata:s:v title-zzz=Video -metadata:s:v title-fre=Video -/metadata:s:v $(TARGET_PATH)/tests/data/mov-encoder.txt -metadata:s:v language=ZH,eng
FATE_MOV_FFMPEG_FFPROBE-$(call TRANSCODE, MPEG4, MOV, LAVFI_INDEV COLOR_FILTER WRAPPED_AVFRAME_DECODER) += fate-mov-metadata-lang-mov
fate-mov-metadata-lang-mov: CMD = transcode lavfi color=c=black:s=32x32:r=1 mov "$(MOV_METADATA_LANG_OPTS)" "-c copy" "-show_entries format_tags=title,title-fre:stream_tags=language,encoder,title,title-fre" && run $(APITESTSDIR)/api-movenc-test$(EXESUF) -r $(TARGET_PATH)/tests/data/fate/mov-metadata-lang-mov.mov

# At a 10 MHz movie timescale, a ten-minute chapter overflows the
# sample duration limit unless the chapter track uses its own timescale.
tests/data/mov-long-chapters.ffmeta: TAG = COPY
tests/data/mov-long-chapters.ffmeta: $(SRC_PATH)/tests/mov-long-chapters.ffmeta | tests/data
	$(M)cp $< $@
FATE_MOV_FFMPEG_FFPROBE_SAMPLES-$(call ALLYES, SINE_FILTER ARESAMPLE_FILTER AAC_ENCODER MJPEG_DECODER FFMETADATA_DEMUXER IPOD_MUXER MOV_DEMUXER FILE_PROTOCOL) += fate-mov-cover-long-chapters
fate-mov-cover-long-chapters: tests/data/mov-long-chapters.ffmeta
fate-mov-cover-long-chapters: CMD = run_with_temp "$(FFMPEG) -nostdin -v error -filter_complex sine=r=22050:d=0.1[a] \
  -f ffmetadata -i $(TARGET_PATH)/tests/data/mov-long-chapters.ffmeta -i $(TARGET_SAMPLES)/cover_art/Owner-iTunes_9.0.3.15.m4a \
  -map '[a]' -map 1:v:0 -map_chapters 0 -c:a aac -c:v copy -disposition:v attached_pic -movie_timescale 10000000 -movflags disable_chpl -f ipod -y" \
  "ffprobe$(PROGSSUF)$(EXESUF) -v error -of compact=p=0 -show_entries stream_disposition=attached_pic:chapter=start_time,end_time:chapter_tags=title" m4b

# Above 65535 Hz, version 2 carries the codec block geometry.
tests/data/mov-adpcm_ms-96k.wav: TAG = GEN
tests/data/mov-adpcm_ms-96k.wav: ffmpeg$(PROGSSUF)$(EXESUF) tests/data/asynth-96000-1.wav | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -v error -fflags +bitexact -i $(TARGET_PATH)/tests/data/asynth-96000-1.wav -t 0.1 -c:a adpcm_ms -flags +bitexact -fflags +bitexact -y $(TARGET_PATH)/$@

FATE_MOV_FFMPEG_FFPROBE-$(call ALLYES, ADPCM_MS_ENCODER ADPCM_MS_DECODER PCM_S16LE_DECODER PCM_S16LE_ENCODER WAV_MUXER WAV_DEMUXER MOV_MUXER MOV_DEMUXER FRAMECRC_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-mov-adpcm-ms-96k
fate-mov-adpcm-ms-96k: tests/data/mov-adpcm_ms-96k.wav
fate-mov-adpcm-ms-96k: CMD = transcode wav $(TARGET_PATH)/tests/data/mov-adpcm_ms-96k.wav mov \
  "-c:a copy" "-c:a pcm_s16le" "-show_entries stream=codec_name,sample_rate,channels,duration_ts"

FATE_FFMPEG += $(FATE_MOV_FFMPEG-yes)
FATE_FFMPEG_FFPROBE += $(FATE_MOV_FFMPEG_FFPROBE-yes)

fate-mov: $(FATE_MOV_FASTSTART)
ifdef CONFIG_FFMPEG
fate-mov: $(FATE_MOV-yes) $(FATE_MOV_REMUX-yes) $(FATE_MOV_FFMPEG-yes) $(FATE_MOV_FFMPEG_SAMPLES-yes)
ifdef CONFIG_FFPROBE
fate-mov: $(FATE_MOV_FFMPEG_FFPROBE-yes) $(FATE_MOV_FFMPEG_FFPROBE_SAMPLES-yes)
endif
endif
ifdef CONFIG_FFPROBE
fate-mov: $(FATE_MOV_FFPROBE-yes)
endif
