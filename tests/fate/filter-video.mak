# Contains the requirements added implicitly if CMD is video_filter.
VIDEO_FILTER = $(call ALLYES, $(1:%=%_FILTER) $(2) FILE_PROTOCOL IMAGE2_DEMUXER PGMYUV_DECODER RAWVIDEO_ENCODER NUT_MUXER MD5_PROTOCOL)

FATE_FILTER_SAMPLES-$(call FILTERDEMDECENCMUX, PERMS OWDENOISE TRIM SCALE, SMJPEG, MJPEG, RAWVIDEO, RAWVIDEO, PIPE_PROTOCOL) += fate-filter-owdenoise-sample
fate-filter-owdenoise-sample: CMD = ffmpeg -auto_conversion_filters -idct simple -i $(TARGET_SAMPLES)/smjpeg/scenwin.mjpg -vf "trim=duration=0.5,perms=random,owdenoise=10:20:20:enable=not(between(t\,0.2\,1.2))" -an -f rawvideo -
fate-filter-owdenoise-sample: REF = $(SAMPLES)/filter-reference/owdenoise-scenwin-jpeg.raw
fate-filter-owdenoise-sample: CMP_TARGET = 1
fate-filter-owdenoise-sample: FUZZ = 3539
fate-filter-owdenoise-sample: CMP = oneoff

FATE_FILTER_SAMPLES-$(call FILTERDEMDEC, PERMS DELOGO, RM, RV30) += fate-filter-delogo
fate-filter-delogo: CMD = framecrc -i $(TARGET_SAMPLES)/real/rv30.rm -vf perms=random,delogo=show=0:x=290:y=25:w=26:h=16 -an

FATE_BWDIF-$(call FILTERDEMDEC, BWDIF, MPEGTS, MPEG2VIDEO) += fate-filter-bwdif-mode0 fate-filter-bwdif-mode1
fate-filter-bwdif-mode0: CMD = framecrc -ec 0 -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -frames:v 30 -vf bwdif=send_frame
fate-filter-bwdif-mode1: CMD = framecrc -ec 0 -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -frames:v 59 -vf bwdif=send_field

FATE_BWDIF-$(call FILTERDEMDEC, BWDIF SCALE, MPEGTS, MPEG2VIDEO) += fate-filter-bwdif10
fate-filter-bwdif10: CMD = framecrc -ec 0 -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -flags bitexact -pix_fmt yuv420p10le -frames:v 30 -vf scale,format=yuv420p10,bwdif=0,scale

FATE_FILTER_SAMPLES-yes += $(FATE_BWDIF-yes)

FATE_FEEDBACK-$(call FILTERDEMDEC, FEEDBACK YADIF, MPEGTS, MPEG2VIDEO) += fate-filter-feedback-yadif
fate-filter-feedback-yadif: CMD = framecrc -ec 0 -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -frames:v 30 -vf "[in][yadifin]feedback=x=0:y=0:w=100:h=100[out][yadifout];[yadifout]yadif[yadifin]"

FATE_FILTER_SAMPLES-yes += $(FATE_FEEDBACK-yes)

FATE_YADIF-$(call FILTERDEMDEC, YADIF, MPEGTS, MPEG2VIDEO) += fate-filter-yadif-mode0 fate-filter-yadif-mode1
fate-filter-yadif-mode0: CMD = framecrc -ec 0 -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -frames:v 30 -vf yadif=0
fate-filter-yadif-mode1: CMD = framecrc -ec 0 -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -frames:v 59 -vf yadif=1

FATE_YADIF-$(call FILTERDEMDEC, YADIF SCALE, MPEGTS, MPEG2VIDEO) += fate-filter-yadif10 fate-filter-yadif16
fate-filter-yadif10: CMD = framecrc -ec 0 -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -flags bitexact -pix_fmt yuv420p10le -frames:v 30 -vf scale,format=yuv420p10,yadif=0,scale
fate-filter-yadif16: CMD = framecrc -ec 0 -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -flags bitexact -pix_fmt yuv420p16le -frames:v 30 -vf scale,format=yuv420p16,yadif=0,scale

FATE_FILTER_SAMPLES-yes += $(FATE_YADIF-yes)

# 5 lines of 4:1:0 have 2 lines of chroma, the least that yadif can interpolate
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP SETFIELD YADIF) += fate-filter-yadif-chroma-2-lines
fate-filter-yadif-chroma-2-lines: CMD = framecrc -lavfi testsrc2=s=64x8:r=5:d=1,format=yuv410p,crop=16:5:4*n:0:exact=1,setfield=bff,yadif

# 4 lines of 4:1:0 have 1 line of chroma, which yadif has to copy. They are
# cropped out of the middle of a picture so that without this the lines
# around them exist and the test fails in the same way in every build.
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP SETFIELD YADIF) += fate-filter-yadif-chroma-1-line
fate-filter-yadif-chroma-1-line: CMD = framecrc -lavfi testsrc2=s=64x24:r=5:d=1,format=yuv410p,crop=16:4:4*n:8,setfield=bff,yadif

FATE_W3FDIF += fate-filter-w3fdif-simple
fate-filter-w3fdif-simple: CMD = framecrc -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -frames:v 30 -vf w3fdif=0

FATE_W3FDIF += fate-filter-w3fdif-complex
fate-filter-w3fdif-complex: CMD = framecrc -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -frames:v 30 -vf w3fdif=1

FATE_FILTER_SAMPLES-$(call FILTERDEMDEC, W3FDIF, MPEGTS, MPEG2VIDEO) += $(FATE_W3FDIF)

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE W3FDIF) += fate-filter-w3fdif-simple-16bit fate-filter-w3fdif-complex-16bit
fate-filter-w3fdif-%-16bit: CMD = framecrc -lavfi "nullsrc=s=64x36:r=5:d=1,format=gray16,geq=if(lt(X\,32)\,64225+mod(37*X*X+101*Y*Y*Y+991*N*X\,1311)\,65535*gte(mod(37*X*X+101*Y*Y*Y+991*N*X\,97)\,48)),w3fdif=$(call FATE_TARGET_WORD,4),scale,format=gray16le" -flags +bitexact

FATE_MCDEINT += fate-filter-mcdeint-fast
fate-filter-mcdeint-fast: CMD = framecrc -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -frames:v 30 -vf mcdeint=fast

FATE_MCDEINT += fate-filter-mcdeint-medium
fate-filter-mcdeint-medium: CMD = framecrc -flags bitexact -idct simple -i $(TARGET_SAMPLES)/mpeg2/mpeg2_field_encoding.ts -frames:v 30 -vf mcdeint=mode=medium

FATE_FILTER_SAMPLES-$(call FILTERDEMDEC, MCDEINT, MPEGTS, MPEG2VIDEO, SNOW_ENCODER) += $(FATE_MCDEINT)

FATE_FILTER-$(call FILTERFRAMECRC, MCDEINT TESTSRC, SNOW_ENCODER SCALE_FILTER) += fate-filter-mcdeint-slow-edge
fate-filter-mcdeint-slow-edge: CMD = framecrc -auto_conversion_filters -flags bitexact -lavfi testsrc=s=5x32:r=25:d=1,mcdeint=mode=slow -frames:v 3

FATE_FILTER-$(call FILTERFRAMECRC, MCDEINT TESTSRC, SNOW_ENCODER SCALE_FILTER) += fate-filter-mcdeint-slow
fate-filter-mcdeint-slow: CMD = framecrc -auto_conversion_filters -flags bitexact -lavfi testsrc=s=128x2:r=25:d=1,mcdeint=mode=slow -frames:v 3

# planes of 1 or 2 samples in width or height allow no wavelet step at all
FATE_FILTER-$(call FILTERFRAMECRC, VAGUEDENOISER TESTSRC2 FORMAT) += fate-filter-vaguedenoiser-small-gray fate-filter-vaguedenoiser-small-yuv420p
fate-filter-vaguedenoiser-small-gray: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x2:r=1:d=1,format=gray,vaguedenoiser -frames:v 1
fate-filter-vaguedenoiser-small-yuv420p: CMD = framecrc -flags bitexact -lavfi testsrc2=s=4x4:r=1:d=1,format=yuv420p,vaguedenoiser -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, GUIDED TESTSRC2 FORMAT) += fate-filter-guided
fate-filter-guided: CMD = framecrc -flags bitexact -lavfi testsrc2=s=32x32:r=1:d=1,format=gray,guided=radius=3 -frames:v 1
FATE_FILTER-$(call FILTERFRAMECRC, GUIDED COLOR FORMAT) += fate-filter-guided-flat
fate-filter-guided-flat: CMD = framecrc -flags bitexact -lavfi color=c=white:s=32x32:r=1:d=1,format=gray,guided=radius=20:eps=0 -frames:v 1
FATE_FILTER-$(call FILTERFRAMECRC, GUIDED TESTSRC2 NULLSRC FORMAT GEQ) += fate-filter-guided-guidance
fate-filter-guided-guidance: CMD = framecrc -flags bitexact -lavfi "testsrc2=s=32x32:r=1:d=1,format=gray[a];nullsrc=s=32x32:r=1:d=1,format=gray,geq=lum=64+2*X+Y[b];[a][b]guided=guidance=on:radius=3" -frames:v 1
FATE_FILTER-$(call FILTERFRAMECRC, GUIDED TESTSRC2 FORMAT SCALE) += fate-filter-guided-16
fate-filter-guided-16: CMD = framecrc -filter_complex_threads 2 -flags bitexact -lavfi "testsrc2=s=144x36:r=1:d=1,format=gray16le,scale,format=gray16,guided=radius=5,scale" -pix_fmt gray16le -frames:v 1
# At odd X the full-resolution guide is far outside the sampled guide's range.
FATE_FILTER-$(call FILTERFRAMECRC, GUIDED NULLSRC FORMAT GEQ CROP SCALE) += fate-filter-guided-fast-clip
fate-filter-guided-fast-clip: CMD = framecrc -flags bitexact -lavfi "nullsrc=s=32x12:r=1,format=gray16,geq=lum=if(mod(X\,2)\,65535\,mod(X/2\,2))[a];nullsrc=s=32x12:r=1,format=gray16,geq=lum=65535*mod(floor(X/2)\,2)[b];[a][b]guided=guidance=on:mode=fast:sub=2:radius=1:eps=0,crop=1:12:1:0,scale" -pix_fmt gray16le -frames:v 1
FATE_FILTER-$(call FILTERFRAMECRC, GUIDED NULLSRC FORMAT GEQ SCALE) += fate-filter-guided-precision
fate-filter-guided-precision: CMD = framecrc -flags bitexact -lavfi "nullsrc=s=32x12:r=1,format=gray16,geq=lum=50000+15*mod(X+Y\,2)[a];nullsrc=s=32x12:r=1,format=gray16,geq=lum=40000+5000*mod(X+Y\,2)[b];[a][b]guided=guidance=on:radius=1:eps=1e-9,scale" -pix_fmt gray16le -frames:v 1

FATE_FILTER_SAMPLES-$(call FILTERDEMDEC, CODECVIEW, RM, RV40) += fate-filter-codecview-mvs
fate-filter-codecview-mvs: CMD = framecrc -flags2 +export_mvs -i $(TARGET_SAMPLES)/real/spygames-2MB.rmvb -vf codecview=mv=pf+bf+bb -frames:v 60 -an

FATE_FILTER_SAMPLES-$(call FILTERDEMDEC, SHOWPALETTE SCALE, FLIC, FLIC) += fate-filter-showpalette
fate-filter-showpalette: CMD = framecrc -i $(TARGET_SAMPLES)/fli/fli-engines.fli -vf showpalette=3,scale -pix_fmt bgra

FATE_FILTER_PALETTEGEN-$(call FILTERDEMDEC, SCALE PALETTEGEN, MATROSKA, H264) += fate-filter-palettegen-1 fate-filter-palettegen-2
fate-filter-palettegen-1: CMD = framecrc -i $(TARGET_SAMPLES)/filter/anim.mkv -vf scale,palettegen,scale -pix_fmt bgra
fate-filter-palettegen-2: CMD = framecrc -i $(TARGET_SAMPLES)/filter/anim.mkv -vf scale,palettegen=max_colors=128:reserve_transparent=0:stats_mode=diff,scale -pix_fmt bgra

fate-filter-palettegen: $(FATE_FILTER_PALETTEGEN-yes)
FATE_FILTER_SAMPLES-yes += $(FATE_FILTER_PALETTEGEN-yes)

FATE_FILTER_PALETTEUSE += fate-filter-paletteuse-nodither
fate-filter-paletteuse-nodither: CMD = framecrc -auto_conversion_filters -i $(TARGET_SAMPLES)/filter/anim.mkv -i $(TARGET_SAMPLES)/filter/anim-palette.png -lavfi paletteuse=none -pix_fmt bgra

FATE_FILTER_PALETTEUSE += fate-filter-paletteuse-bayer
fate-filter-paletteuse-bayer: CMD = framecrc -auto_conversion_filters -i $(TARGET_SAMPLES)/filter/anim.mkv -i $(TARGET_SAMPLES)/filter/anim-palette.png -lavfi paletteuse=bayer -pix_fmt bgra

FATE_FILTER_PALETTEUSE += fate-filter-paletteuse-bayer0
fate-filter-paletteuse-bayer0: CMD = framecrc -auto_conversion_filters -i $(TARGET_SAMPLES)/filter/anim.mkv -i $(TARGET_SAMPLES)/filter/anim-palette.png -lavfi paletteuse=bayer:bayer_scale=0 -pix_fmt bgra

FATE_FILTER_PALETTEUSE += fate-filter-paletteuse-sierra2_4a
fate-filter-paletteuse-sierra2_4a: CMD = framecrc -auto_conversion_filters -i $(TARGET_SAMPLES)/filter/anim.mkv -i $(TARGET_SAMPLES)/filter/anim-palette.png -lavfi paletteuse=sierra2_4a:diff_mode=rectangle -pix_fmt bgra

FATE_FILTER_PALETTEUSE-$(call FILTERDEMDEC, PALETTEUSE SCALE, MATROSKA IMAGE2, H264 PNG) += $(FATE_FILTER_PALETTEUSE)

fate-filter-paletteuse: $(FATE_FILTER_PALETTEUSE-yes)
FATE_FILTER_SAMPLES-yes += $(FATE_FILTER_PALETTEUSE-yes)

FATE_MORPHO_WIDE := $(addprefix fate-filter-morpho-, erode-0 erode-320 dilate-0 dilate-320)
FATE_FILTER-$(call FILTERFRAMECRC, MORPHO TESTSRC2 COLOR FORMAT PAD) += $(FATE_MORPHO_WIDE)
$(FATE_MORPHO_WIDE): CMD = framecrc -lavfi "testsrc2=s=64x48:r=1:d=1,format=gray[m];color=white:s=320x5:r=1:d=1,format=gray,pad=640:5:$(word 5, $(subst -, ,$(@)))[s];[m][s]morpho=mode=$(word 4, $(subst -, ,$(@)))"

FATE_FILTER-$(call FILTERFRAMECRC, HYSTERESIS TESTSRC2 FORMAT SPLIT SCALE NEGATE) += fate-filter-hysteresis-yuv444p10
fate-filter-hysteresis-yuv444p10: CMD = framecrc -lavfi "testsrc2=s=64x48:r=5:d=1,format=yuv444p10le,scale,format=yuv444p10,split[base][alt];[base][alt]hysteresis=planes=1:threshold=512,negate,scale" -pix_fmt yuv444p10le

FATE_FILTER-$(call FILTERFRAMECRC, LIFE, LAVFI_INDEV) += fate-filter-lavd-life
fate-filter-lavd-life: CMD = framecrc -f lavfi -i life=s=40x40:r=5:seed=42:mold=64:ratio=0.1:death_color=red:life_color=green -t 2

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC, LAVFI_INDEV) += fate-filter-lavd-testsrc
fate-filter-lavd-testsrc: CMD = framecrc -f lavfi -i testsrc=r=7:n=2:d=10

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2) += $(addprefix fate-filter-testsrc2-, yuv420p yuv444p rgb24 rgba)
fate-filter-testsrc2-%: CMD = framecrc -lavfi testsrc2=r=7:d=10 -pix_fmt $(word 4, $(subst -, ,$(@)))

FATE_FILTER-$(call FILTERFRAMECRC, ALLRGB) += fate-filter-allrgb
fate-filter-allrgb: CMD = framecrc -lavfi allrgb=rate=5:duration=1 -pix_fmt rgb24

FATE_FILTER-$(call FILTERFRAMECRC, ALLYUV) += fate-filter-allyuv
fate-filter-allyuv: CMD = framecrc -lavfi allyuv=rate=5:duration=1 -pix_fmt yuv444p

FATE_FILTER-$(call FILTERFRAMECRC, PAL75BARS) += fate-filter-pal75bars
fate-filter-pal75bars: CMD = framecrc -lavfi pal75bars=rate=5:duration=1 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, PAL100BARS) += fate-filter-pal100bars
fate-filter-pal100bars: CMD = framecrc -lavfi pal100bars=rate=5:duration=1 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, RGBTESTSRC) += fate-filter-rgbtestsrc
fate-filter-rgbtestsrc: CMD = framecrc -lavfi rgbtestsrc=rate=5:duration=1 -pix_fmt rgb24

FATE_FILTER-$(call FILTERFRAMECRC, RGBTESTSRC) += fate-filter-rgbtestsrc-rgba
fate-filter-rgbtestsrc-rgba: CMD = framecrc -lavfi rgbtestsrc=rate=5:duration=1 -pix_fmt rgba

FATE_FILTER-$(call FILTERFRAMECRC, RGBTESTSRC) += fate-filter-rgbtestsrc-gbrp
fate-filter-rgbtestsrc-gbrp: CMD = framecrc -lavfi rgbtestsrc=rate=5:duration=1 -pix_fmt gbrp

FATE_FILTER-$(call FILTERFRAMECRC, RGBTESTSRC) += fate-filter-rgbtestsrc-gbrap
fate-filter-rgbtestsrc-gbrap: CMD = framecrc -lavfi rgbtestsrc=rate=5:duration=1 -pix_fmt gbrap

FATE_FILTER-$(call FILTERFRAMECRC, RGBTESTSRC SCALE) += fate-filter-rgbtestsrc-gbrp12
fate-filter-rgbtestsrc-gbrp12: CMD = framecrc -lavfi rgbtestsrc=rate=5:duration=1,format=gbrp12,scale -pix_fmt gbrp12le

FATE_FILTER-$(call FILTERFRAMECRC, RGBTESTSRC SCALE) += fate-filter-rgbtestsrc-gbrap12
fate-filter-rgbtestsrc-gbrap12: CMD = framecrc -lavfi rgbtestsrc=rate=5:duration=1,format=gbrap12,scale -pix_fmt gbrap12le

FATE_FILTER-$(call FILTERFRAMECRC, RGBTESTSRC) += fate-filter-rgbtestsrc-x2rgb10le
fate-filter-rgbtestsrc-x2rgb10le: CMD = framecrc -lavfi rgbtestsrc=rate=5:duration=1 -pix_fmt x2rgb10le

FATE_FILTER-$(call FILTERFRAMECRC, SMPTEBARS) += fate-filter-smptebars
fate-filter-smptebars: CMD = framecrc -lavfi smptebars=rate=5:duration=1 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, SMPTEHDBARS) += fate-filter-smptehdbars
fate-filter-smptehdbars: CMD = framecrc -lavfi smptehdbars=rate=5:duration=1 -pix_fmt yuv444p

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC) += fate-filter-yuvtestsrc-yuv444p
fate-filter-yuvtestsrc-yuv444p: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1 -pix_fmt yuv444p

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC) += fate-filter-yuvtestsrc-yuva444p
fate-filter-yuvtestsrc-yuva444p: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1 -pix_fmt yuva444p

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC SCALE) += fate-filter-yuvtestsrc-yuv444p12
fate-filter-yuvtestsrc-yuv444p12: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1,format=yuv444p12,scale -pix_fmt yuv444p12le

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC SCALE) += fate-filter-yuvtestsrc-yuva444p12
fate-filter-yuvtestsrc-yuva444p12: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1,format=yuva444p12,scale -pix_fmt yuva444p12le

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC SCALE) += fate-filter-yuvtestsrc-nv24
fate-filter-yuvtestsrc-nv24: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1 -pix_fmt nv24

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC SCALE) += fate-filter-yuvtestsrc-p410
fate-filter-yuvtestsrc-p410: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1,format=p410,scale -pix_fmt p410le

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC) += fate-filter-yuvtestsrc-ayuv
fate-filter-yuvtestsrc-ayuv: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1 -pix_fmt ayuv

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC SCALE) += fate-filter-yuvtestsrc-ayuv64
fate-filter-yuvtestsrc-ayuv64: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1,format=ayuv64,scale -pix_fmt ayuv64le

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC) += fate-filter-yuvtestsrc-vuya
fate-filter-yuvtestsrc-vuya: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1 -pix_fmt vuya

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC) += fate-filter-yuvtestsrc-vyu444
fate-filter-yuvtestsrc-vyu444: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1 -pix_fmt vyu444

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC) += fate-filter-yuvtestsrc-v30xle
fate-filter-yuvtestsrc-v30xle: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1 -pix_fmt v30xle

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC) += fate-filter-yuvtestsrc-xv30le
fate-filter-yuvtestsrc-xv30le: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1 -pix_fmt xv30le

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC SCALE) += fate-filter-yuvtestsrc-xv36
fate-filter-yuvtestsrc-xv36: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1,format=xv36,scale -pix_fmt xv36le

FATE_FILTER-$(call FILTERFRAMECRC, YUVTESTSRC SCALE) += fate-filter-yuvtestsrc-xv48
fate-filter-yuvtestsrc-xv48: CMD = framecrc -lavfi yuvtestsrc=rate=5:duration=1,format=xv48,scale -pix_fmt xv48le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC FORMAT CONCAT SCALE, LAVFI_INDEV FILE_PROTOCOL) += fate-filter-lavd-scalenorm
fate-filter-lavd-scalenorm: tests/data/filtergraphs/scalenorm
fate-filter-lavd-scalenorm: CMD = framecrc -f lavfi -graph_file $(TARGET_PATH)/tests/data/filtergraphs/scalenorm -i dummy

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT SCALE CROP) += fate-filter-scale-fast-bilinear-wide-edge
fate-filter-scale-fast-bilinear-wide-edge: CMD = framecrc -flags bitexact -lavfi color=c=red:s=40000x1:r=1:d=1,format=yuv444p,scale=40032:1:flags=fast_bilinear,crop=1:1:40031:0 -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC GEQ FORMAT SCALE CROP) += fate-filter-scale-fast-bilinear-wide-wrap
fate-filter-scale-fast-bilinear-wide-wrap: CMD = framecrc -flags bitexact -lavfi 'nullsrc=s=300000x1,geq=lum=X*255/W:cb=128:cr=128,format=gray,scale=300032:1:flags=fast_bilinear,crop=1:1:279000:0' -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FEEDBACK HFLIP, LAVFI_INDEV) += fate-filter-feedback-hflip
fate-filter-feedback-hflip: CMD = framecrc -f lavfi -i testsrc2=d=1 -vf "[in][hflipin]feedback=x=0:y=0:w=100:h=100[out][hflipout];[hflipout]hflip[hflipin]"

FATE_FILTER-$(call FILTERFRAMECRC, FRAMERATE TESTSRC2) += fate-filter-framerate-up fate-filter-framerate-down
fate-filter-framerate-up: CMD = framecrc -lavfi testsrc2=r=2:d=10,framerate=fps=10 -t 1
fate-filter-framerate-down: CMD = framecrc -lavfi testsrc2=r=2:d=10,framerate=fps=1 -t 1

FATE_FILTER-$(call FILTERFRAMECRC, FRAMERATE TESTSRC2 FORMAT SCALE) += fate-filter-framerate-12bit-up fate-filter-framerate-12bit-down
fate-filter-framerate-12bit-up: CMD = framecrc -lavfi testsrc2=r=50:d=1,format=pix_fmts=yuv422p12le,scale,framerate=fps=60,scale -t 1 -pix_fmt yuv422p12le
fate-filter-framerate-12bit-down: CMD = framecrc -lavfi testsrc2=r=60:d=1,format=pix_fmts=yuv422p12le,scale,framerate=fps=50,scale -t 1 -pix_fmt yuv422p12le

FATE_FILTER-$(call FILTERFRAMECRC, MINTERPOLATE TESTSRC2) += fate-filter-minterpolate-up fate-filter-minterpolate-down
fate-filter-minterpolate-up: CMD = framecrc -lavfi testsrc2=r=2:d=10,minterpolate=fps=10 -t 1
fate-filter-minterpolate-down: CMD = framecrc -lavfi testsrc2=r=2:d=10,minterpolate=fps=1 -t 1

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_BOXBLUR_FILTER) += fate-filter-boxblur
fate-filter-boxblur: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf boxblur=2:1

FATE_FILTER_VSYNTH_PGMYUV-$(call ALLYES, COLORCHANNELMIXER_FILTER SCALE_FILTER FORMAT_FILTER PERMS_FILTER) += fate-filter-colorchannelmixer
fate-filter-colorchannelmixer: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb24,perms=random,colorchannelmixer=.31415927:.4:.31415927:0:.27182818:.8:.27182818:0:.2:.6:.2:0 -flags +bitexact -sws_flags +accurate_rnd+bitexact

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_DRAWBOX_FILTER) += fate-filter-drawbox
fate-filter-drawbox: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf drawbox=224:24:88:72:red@0.5

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_FADE_FILTER) += fate-filter-fade
fate-filter-fade: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf fade=in:5:15,fade=out:30:15

FATE_FILTER_VSYNTH_PGMYUV-$(call ALLYES, INTERLACE_FILTER SCALE_FILTER FIELDORDER_FILTER) += fate-filter-fieldorder
fate-filter-fieldorder: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf interlace=tff,scale,fieldorder=bff -sws_flags +accurate_rnd+bitexact

FPMODES = columns frameseq lines sbs tab
FATE_FILTER_FRAMEPACK := $(addprefix fate-filter-framepack-, $(FPMODES))
$(FATE_FILTER_FRAMEPACK): CMD = framecrc -c:v pgmyuv -i $(TARGET_PATH)/tests/vsynth1/%02d.pgm -c:v pgmyuv -i $(TARGET_PATH)/tests/vsynth1/%02d.pgm -filter_complex framepack=$(@:fate-filter-framepack-%=%) -frames 15

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_FRAMEPACK_FILTER) += $(FATE_FILTER_FRAMEPACK)
fate-filter-framepack: $(FATE_FILTER_FRAMEPACK)

FATE_FILTER_GAINMAP_SRC = testsrc2=s=64x48:r=1:d=1,scale,format=gbrpf32,split[b][a];[b]setparams=color_trc=iec61966-2-1:color_primaries=bt709[base];[a]setparams=color_trc=smpte2084:color_primaries=bt2020[alt];[base][alt]

FATE_FILTER-$(call FILTERFRAMECRC, GAINMAP TESTSRC2 FORMAT SETPARAMS SPLIT, SCALE_FILTER) += fate-filter-gainmap fate-filter-gainmap-luma fate-filter-gainmap-maxrgb fate-filter-gainmap-fixed
fate-filter-gainmap: CMD = framecrc -lavfi "$(FATE_FILTER_GAINMAP_SRC)gainmap,scale" -pix_fmt gbrp
fate-filter-gainmap-luma: CMD = framecrc -lavfi "$(FATE_FILTER_GAINMAP_SRC)gainmap=mode=luma,scale" -pix_fmt gray
fate-filter-gainmap-maxrgb: CMD = framecrc -lavfi "$(FATE_FILTER_GAINMAP_SRC)gainmap=mode=maxrgb,scale" -pix_fmt gray
fate-filter-gainmap-fixed: CMD = framecrc -lavfi "$(FATE_FILTER_GAINMAP_SRC)gainmap=min=0:max=2.3:gamma=1:base_nits=203:alt_nits=1000,scale" -pix_fmt gbrp

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_GRADFUN_FILTER) += fate-filter-gradfun
fate-filter-gradfun: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf gradfun

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_HQDN3D_FILTER) += fate-filter-hqdn3d
fate-filter-hqdn3d: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf hqdn3d

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_INTERLACE_FILTER) += fate-filter-interlace
fate-filter-interlace: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf interlace

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_INTERLACE_FILTER) += fate-filter-interlace-complex
fate-filter-interlace-complex: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf interlace=lowpass=complex

# fields of a single line (and of two lines for the complex filter): the
# low-pass filter must not read beyond the first and last line of a plane
FATE_FILTER-$(call FILTERFRAMECRC, INTERLACE TESTSRC2 FORMAT) += fate-filter-interlace-small
fate-filter-interlace-small: CMD = framecrc -lavfi testsrc2=s=64x2:r=25:d=1,format=yuv420p,interlace -frames:v 2

FATE_FILTER-$(call FILTERFRAMECRC, INTERLACE TESTSRC2 FORMAT) += fate-filter-interlace-complex-small
fate-filter-interlace-complex-small: CMD = framecrc -lavfi testsrc2=s=64x4:r=25:d=1,format=yuv420p,interlace=lowpass=complex -frames:v 2

FATE_FILTER_VSYNTH_PGMYUV-$(call ALLYES, NEGATE_FILTER PERMS_FILTER) += fate-filter-negate
fate-filter-negate: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf perms=random,negate

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_HISTOGRAM_FILTER) += fate-filter-histogram-levels
fate-filter-histogram-levels: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf histogram -flags +bitexact -sws_flags +accurate_rnd+bitexact

# The first key is missing from the 25th frame on. The colors read the same in
# both byte orders.
FATE_FILTER_DRAWGRAPH_SRC = color=s=16x16:r=25:d=2,metadata=add:key=a:value=3:enable=not(floor(n/24)),metadata=add:key=b:value=7,metadata=add:key=c:value=12
FATE_FILTER_DRAWGRAPH = drawgraph=m1=a:fg1=0xff0000ff:m2=b:fg2=0xff8080ff:m3=c:fg3=0xff4040ff:min=0:max=16:s=16x17:slide=replace
FATE_FILTER-$(call FILTERFRAMECRC, COLOR METADATA DRAWGRAPH) += $(addprefix fate-filter-drawgraph-, bar dot line)
fate-filter-drawgraph-%: CMD = framecrc -lavfi "$(FATE_FILTER_DRAWGRAPH_SRC),$(FATE_FILTER_DRAWGRAPH):mode=$(word 4, $(subst -, ,$(@)))"

# reverse holds every frame until EOF, so drawing into an output frame shows
# up in the checksums
FATE_FILTER-$(call FILTERFRAMECRC, COLOR METADATA DRAWGRAPH REVERSE) += $(addprefix fate-filter-drawgraph-reverse-, frame replace scroll rscroll)
fate-filter-drawgraph-reverse-%: CMD = framecrc -lavfi "color=s=8x8:r=5:d=1.2,metadata=add:key=a:value=1:enable=not(floor(n/3)),metadata=add:key=a:value=6,drawgraph=m1=a:fg1=0xff0000ff:min=0:max=8:s=4x8:slide=$(call FATE_TARGET_WORD,5),reverse"

# none of the default foreground colors reads the same in both byte orders
FATE_FILTER-$(call FILTERFRAMECRC, COLOR METADATA DRAWGRAPH) += fate-filter-drawgraph-colors
fate-filter-drawgraph-colors: CMD = framecrc -lavfi "color=s=8x8:r=5:d=0.6,metadata=add:key=a:value=2,metadata=add:key=b:value=6,metadata=add:key=c:value=10,metadata=add:key=d:value=14,drawgraph=m1=a:m2=b:m3=c:m4=d:min=0:max=16:s=4x8:bg=0x204060:mode=bar"

# each output frame carries only the side data and metadata of its input frame
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER COLOR_FILTER ADDROI_FILTER METADATA_FILTER DRAWGRAPH_FILTER) += fate-filter-drawgraph-props
fate-filter-drawgraph-props: CMD = probe -of compact=p=0 -show_entries frame=pts:frame_tags:frame_side_data=side_data_type -f lavfi "color=s=4x8:r=5:d=0.6,addroi=0:0:4:4:-1/5,metadata=add:key=a:value=3:enable=not(n),drawgraph=m1=a:s=4x8"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT THISTOGRAM) += fate-filter-thistogram-scroll
fate-filter-thistogram-scroll: CMD = framecrc -lavfi testsrc2=s=65x49:r=1:d=1,format=yuv420p,thistogram=display_mode=parade:components=7:slide=scroll -flags +bitexact

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT THISTOGRAM) += fate-filter-thistogram-alpha
fate-filter-thistogram-alpha: CMD = framecrc -lavfi testsrc2=s=65x49:r=1:d=1,format=yuva444p,thistogram=components=15,format=yuv444p -flags +bitexact

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT THISTOGRAM REVERSE) += $(addprefix fate-filter-thistogram-reverse-, replace frame scroll rscroll)
fate-filter-thistogram-reverse-%: CMD = framecrc -lavfi "testsrc2=s=64x48:r=5:d=1.2,scale=flags=accurate_rnd+bitexact,format=yuv420p,thistogram=width=2:envelope=1:components=1:slide=$(call FATE_TARGET_WORD,5),reverse"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT THISTOGRAM) += fate-filter-thistogram-gbrp-envelope
fate-filter-thistogram-gbrp-envelope: CMD = framecrc -lavfi "color=c=black:s=4x4:r=1:d=1,format=gbrp,thistogram=width=1:display_mode=overlay:envelope=1:ecolor=0xff8040" -flags +bitexact

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT GEQ THISTOGRAM) += $(addprefix fate-filter-thistogram-parade-, scroll rscroll)
fate-filter-thistogram-parade-%: CMD = framecrc -lavfi "color=s=4x4:r=1:d=4,format=yuv444p,geq=lum=16+32*mod(X\,N+1):cb=128+8*N:cr=128,thistogram=width=3:display_mode=parade:components=3:envelope=1:ecolor=red:slide=$(call FATE_TARGET_WORD,5)" -flags +bitexact

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT HISTOGRAM) += fate-filter-histogram-overlay-alpha
fate-filter-histogram-overlay-alpha: CMD = framecrc -lavfi testsrc2=s=65x49:r=1:d=1,format=yuva444p,histogram=components=15:display_mode=overlay,format=yuv444p -flags +bitexact

FATE_VIBRANCE_ZERO = $(addprefix fate-filter-vibrance-zero-, gbrp gbrp16 rgb24 rgb48)
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE SPLIT VIBRANCE) += $(FATE_VIBRANCE_ZERO)
fate-filter-vibrance-zero-gbrp   fate-filter-vibrance-zero-rgb24: VIBRANCE_SRC = format=gbrp,geq=r=mod(37*X+101*Y\,256):g=mod(59*X+13*Y\,256):b=mod(7*X+83*Y\,256)
fate-filter-vibrance-zero-gbrp16 fate-filter-vibrance-zero-rgb48: VIBRANCE_SRC = format=gbrp16,geq=r=mod(3701*X+10111*Y\,65536):g=mod(5903*X+1301*Y\,65536):b=mod(709*X+8311*Y\,65536)
fate-filter-vibrance-zero-gbrp fate-filter-vibrance-zero-rgb24:   VIBRANCE_OUT = $(@:fate-filter-vibrance-zero-%=%)
fate-filter-vibrance-zero-gbrp16 fate-filter-vibrance-zero-rgb48: VIBRANCE_OUT = $(@:fate-filter-vibrance-zero-%=%)le
fate-filter-vibrance-zero-%: CMD = framecrc -filter_complex "nullsrc=s=64x48:r=1:d=1,$(VIBRANCE_SRC),scale,format=$(call FATE_TARGET_WORD,5),split[a][b];[a]scale,format=$(VIBRANCE_OUT)[in];[b]vibrance=0,scale,format=$(VIBRANCE_OUT)[out]" -map "[in]" -map "[out]" -flags +bitexact

FATE_VIBRANCE_SRC = nullsrc=s=64x48:r=5:d=1,format=$(1),geq=r=$(2)*(1+4*mod(floor(X/4)\,4)):g=$(2)*(1+4*mod(floor(Y/4)\,4)):b=$(2)*(1+4*mod(floor(X/16)+floor(Y/16)+N\,4)),scale
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE VIBRANCE) += fate-filter-vibrance-gbrp fate-filter-vibrance-gbrp16
fate-filter-vibrance-gbrp: CMD = framecrc -lavfi "$(call FATE_VIBRANCE_SRC,gbrp,16),format=gbrp,vibrance=1.28" -flags +bitexact
fate-filter-vibrance-gbrp16: CMD = framecrc -lavfi "$(call FATE_VIBRANCE_SRC,gbrp16,4112),format=gbrp16,vibrance=1.44,scale,format=gbrp16le" -flags +bitexact

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE SPLIT VIBRANCE) += fate-filter-vibrance-shared-rgb24 fate-filter-vibrance-shared-rgb48
fate-filter-vibrance-shared-rgb24: CMD = framecrc -filter_complex_threads 4 -filter_complex "$(call FATE_VIBRANCE_SRC,gbrp,16),format=rgb24,split[a][b];[b]vibrance=1.28[c]" -map "[a]" -map "[c]" -flags +bitexact
fate-filter-vibrance-shared-rgb48: CMD = framecrc -filter_complex_threads 4 -filter_complex "$(call FATE_VIBRANCE_SRC,gbrp16,4112),format=rgb48,split[b][a];[b]vibrance=1.44,scale,format=rgb48le[d];[a]scale,format=rgb48le[c]" -map "[c]" -map "[d]" -flags +bitexact

FATE_FILTER-$(call FILTERFRAMECRC, GRADIENTS FORMAT) += fate-filter-gradients-rgba
fate-filter-gradients-rgba: CMD = framecrc -lavfi "gradients=s=32x24:r=1:d=1:speed=0:seed=1:n=2:c0=0x10ff5080:x0=4:y0=0:x1=20:y1=0:c1=0x705020ff,format=rgba" -flags +bitexact
FATE_FILTER-$(call FILTERFRAMECRC, GRADIENTS FORMAT SCALE) += fate-filter-gradients-rgba64
fate-filter-gradients-rgba64: CMD = framecrc -lavfi "gradients=s=32x24:r=1:d=1:speed=0:seed=1:n=2:c0=0x10ff5080:x0=4:y0=0:x1=20:y1=0:c1=0x705020ff,format=rgba64,scale,format=rgba64le" -flags +bitexact

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT WAVEFORM) += fate-filter-waveform-alpha
fate-filter-waveform-alpha: CMD = framecrc -lavfi testsrc2=s=65x49:r=1:d=1,format=yuva444p,waveform=components=15:graticule=green,format=yuv444p -flags +bitexact

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_WAVEFORM_FILTER) += fate-filter-waveform_column
fate-filter-waveform_column: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf waveform -flags +bitexact -sws_flags +accurate_rnd+bitexact

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_WAVEFORM_FILTER) += fate-filter-waveform_row
fate-filter-waveform_row: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf waveform=m=row -flags +bitexact -sws_flags +accurate_rnd+bitexact

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT WAVEFORM) += fate-filter-waveform_row_low
fate-filter-waveform_row_low: CMD = framecrc -lavfi "color=s=64x20:r=1:d=1,format=yuv444p,waveform=m=row:c=7:d=parade:g=green:o=1;color=s=64x19:r=1:d=1,format=yuv444p,waveform=m=row:c=7:d=parade:g=green:o=1" -flags +bitexact

FATE_WAVEFORM_ROW_LOW10 = format=yuv444p10le,scale,format=yuv444p10,waveform=m=row:c=7:d=parade:g=green:o=1:b=0,scale=in_range=full:out_range=full,format=yuv444p10le
FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT SCALE WAVEFORM) += fate-filter-waveform_row_low10
fate-filter-waveform_row_low10: CMD = framecrc -lavfi "color=s=64x20:r=1:d=1,$(FATE_WAVEFORM_ROW_LOW10);color=s=64x19:r=1:d=1,$(FATE_WAVEFORM_ROW_LOW10)" -pix_fmt yuv444p10le -flags +bitexact

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_WAVEFORM_FILTER) += fate-filter-waveform_envelope
fate-filter-waveform_envelope: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf waveform=e=3 -flags +bitexact -sws_flags +accurate_rnd+bitexact

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_WAVEFORM_FILTER) += fate-filter-waveform_uv
fate-filter-waveform_uv: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf waveform=c=6 -flags +bitexact -sws_flags +accurate_rnd+bitexact

# column and row mode, mirrored and not, all four outputs are equal
WAVEFORM_IN   = testsrc2=s=46x34:r=5:d=0.6,scale=flags=accurate_rnd+bitexact,$(1),format=$(call FATE_NE,$(FMT)),waveform=c=7:i=0.1:d=parade:$(OPTS)
WAVEFORM_OUT  = format=$(call FATE_NE,$(subst 420,444,$(FMT))),$(1),scale,format=$(subst 420,444,$(FMT))
WAVEFORM_4WAY = $(call WAVEFORM_IN,null):m=column:r=1,$(call WAVEFORM_OUT,null);$\
                $(call WAVEFORM_IN,null):m=column:r=0,$(call WAVEFORM_OUT,vflip);$\
                $(call WAVEFORM_IN,transpose):m=row:r=1,$(call WAVEFORM_OUT,transpose);$\
                $(call WAVEFORM_IN,transpose):m=row:r=0,$(call WAVEFORM_OUT,transpose=cclock)
FATE_WAVEFORM = $(addprefix fate-filter-waveform-envelope-, yuv444p yuv444p10le)
fate-filter-waveform-envelope-%: OPTS = e=peak+instant
FATE_WAVEFORM_FILTERS = $(foreach F,lowpass flat aflat chroma color acolor xflat yflat,fate-filter-waveform-$(F)-yuv420p fate-filter-waveform-$(F)-yuv444p10le)
$(FATE_WAVEFORM_FILTERS): OPTS = f=$(call FATE_TARGET_WORD,4):e=instant
FATE_WAVEFORM += $(FATE_WAVEFORM_FILTERS)
FATE_WAVEFORM += $(addprefix fate-filter-waveform-tint-, yuv444p yuv444p10le)
fate-filter-waveform-tint-%: OPTS = t0=0.5:t1=-0.75
FATE_WAVEFORM += $(addprefix fate-filter-waveform-overlay-, gbrp gbrp12le yuv444p yuv444p9le gray gray12le)
fate-filter-waveform-overlay-%: OPTS = d=overlay
$(FATE_WAVEFORM): FMT = $(call FATE_TARGET_WORD,5)
# the default thread count runs out of address space on 32-bit machines
$(FATE_WAVEFORM): CMD = framecrc -filter_complex_threads 2 -lavfi "$(WAVEFORM_4WAY)" -threads 1
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE NULL FORMAT TRANSPOSE VFLIP WAVEFORM) += $(FATE_WAVEFORM)

WAVEFORM_GRAT_IN = $(call FATE_TSRC2,$(call FATE_NE,$(1))),waveform=c=7:$(OPTS)
FATE_WAVEFORM_GRATICULE = $(foreach G,green orange invert,fate-filter-waveform-graticule-$(G)-yuv444p fate-filter-waveform-graticule-$(G)-yuv444p10le)
fate-filter-waveform-graticule-%: FMT = $(call FATE_TARGET_WORD,6)
fate-filter-waveform-graticule-%: OPTS = g=$(call FATE_TARGET_WORD,5):d=parade
fate-filter-waveform-graticule-%: CMD = framecrc -lavfi "$(call WAVEFORM_GRAT_IN,$(FMT)):m=column,scale,format=$(FMT);$(call WAVEFORM_GRAT_IN,$(FMT)):m=row,scale,format=$(FMT)"

# one output for every bit depth
FATE_WAVEFORM_SCALE = $(foreach F,lowpass chroma aflat flat,$(foreach S,digital millivolts ire,fate-filter-waveform-scale-$(F)-$(S)))
fate-filter-waveform-scale-%: OPTS = f=$(call FATE_TARGET_WORD,5):s=$(call FATE_TARGET_WORD,6):g=green:o=1
fate-filter-waveform-scale-%: CMD = framecrc -filter_complex_threads 2 -lavfi "$(call WAVEFORM_GRAT_IN,yuv444p);$(call WAVEFORM_GRAT_IN,yuv444p9),scale,format=yuv444p9le;$(call WAVEFORM_GRAT_IN,yuv444p10),scale,format=yuv444p10le;$(call WAVEFORM_GRAT_IN,yuv444p12),scale,format=yuv444p12le" -threads 1
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT WAVEFORM) += $(FATE_WAVEFORM_GRATICULE) $(FATE_WAVEFORM_SCALE) fate-filter-waveform-fitmode
fate-filter-waveform-fitmode: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv444p),waveform=fm=size;$(call FATE_TSRC2,yuv444p),waveform=fm=size:m=row"

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_VECTORSCOPE_FILTER) += fate-filter-vectorscope_gray
fate-filter-vectorscope_gray: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf vectorscope=gray -sws_flags +accurate_rnd+bitexact -frames:v 3

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_VECTORSCOPE_FILTER) += fate-filter-vectorscope_color
fate-filter-vectorscope_color: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf vectorscope=color -sws_flags +accurate_rnd+bitexact -frames:v 3

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_VECTORSCOPE_FILTER) += fate-filter-vectorscope_color2
fate-filter-vectorscope_color2: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf vectorscope=color2 -sws_flags +accurate_rnd+bitexact -frames:v 3

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_VECTORSCOPE_FILTER) += fate-filter-vectorscope_color3
fate-filter-vectorscope_color3: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf vectorscope=color3 -sws_flags +accurate_rnd+bitexact -frames:v 3

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_VECTORSCOPE_FILTER) += fate-filter-vectorscope_color4
fate-filter-vectorscope_color4: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf vectorscope=color4 -sws_flags +accurate_rnd+bitexact -frames:v 3

FATE_FILTER_VSYNTH_PGMYUV-$(call ALLYES, VECTORSCOPE_FILTER SCALE_FILTER) += fate-filter-vectorscope_xy
fate-filter-vectorscope_xy: CMD = framecrc -auto_conversion_filters -c:v pgmyuv -i $(SRC) -vf vectorscope=x=0:y=1 -sws_flags +accurate_rnd+bitexact -frames:v 3

# swapping x and y mirrors the output along the diagonal, both outputs are equal
VECTORSCOPE_IN = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)),46x34,0.6),vectorscope=i=0.1
FATE_VECTORSCOPE_MODES = $(foreach M,tint color color2 color3 color4 color5,$(foreach F,yuva444p yuv444p9le gbrp gbrp9le,fate-filter-vectorscope-$(M)-$(F)))
$(FATE_VECTORSCOPE_MODES): OPTS = m=$(call FATE_TARGET_WORD,4):e=peak+instant
fate-filter-vectorscope-threshold-yuv444p fate-filter-vectorscope-threshold-yuv444p9le: OPTS = m=color3:l=0.25:h=0.5
fate-filter-vectorscope-color4-yuv420p: OPTS = m=color4
FATE_VECTORSCOPE = $(FATE_VECTORSCOPE_MODES) $(addprefix fate-filter-vectorscope-, threshold-yuv444p threshold-yuv444p9le color4-yuv420p)
$(FATE_VECTORSCOPE): FMT = $(call FATE_TARGET_WORD,5)
$(FATE_VECTORSCOPE): CMD = framecrc -lavfi "$(VECTORSCOPE_IN):$(OPTS):x=1:y=2,scale,format=$(subst 420,444,$(FMT));$(VECTORSCOPE_IN):$(OPTS):x=2:y=1,transpose=clock_flip,scale,format=$(subst 420,444,$(FMT))"
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT TRANSPOSE VECTORSCOPE) += $(FATE_VECTORSCOPE)

FATE_VECTORSCOPE_GRATICULE = $(foreach G,green color invert,$(foreach F,yuva444p yuva444p10le,fate-filter-vectorscope-graticule-$(G)-$(F)))
fate-filter-vectorscope-graticule-%: FMT = $(call FATE_TARGET_WORD,6)
fate-filter-vectorscope-graticule-%: OPTS = m=color3:g=$(call FATE_TARGET_WORD,5):f=white+black+name
fate-filter-vectorscope-graticule-%: CMD = framecrc -lavfi "$(VECTORSCOPE_IN):$(OPTS):c=601,scale,format=$(FMT);$(VECTORSCOPE_IN):$(OPTS):c=709,scale,format=$(FMT)"
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT VECTORSCOPE) += $(FATE_VECTORSCOPE_GRATICULE)

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_MERGEPLANES_FILTER) += fate-filter-mergeplanes
fate-filter-mergeplanes: tests/data/filtergraphs/mergeplanes
fate-filter-mergeplanes: CMD = framecrc -c:v pgmyuv -i $(SRC) -c:v pgmyuv -i $(SRC) -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/mergeplanes

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_HSTACK_FILTER) += fate-filter-hstack
fate-filter-hstack: tests/data/filtergraphs/hstack
fate-filter-hstack: CMD = framecrc -c:v pgmyuv -i $(SRC) -c:v pgmyuv -i $(SRC) -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/hstack

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_VSTACK_FILTER) += fate-filter-vstack
fate-filter-vstack: tests/data/filtergraphs/vstack
fate-filter-vstack: CMD = framecrc -c:v pgmyuv -i $(SRC) -c:v pgmyuv -i $(SRC) -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/vstack

# odd sizes in 4:2:0, the right and bottom inputs end at the frame edge in
# chroma; grid, layout and hstack/vstack give the same frames
XSTACK_SRC = testsrc2=s=128x14:r=5:d=0.4,format=yuv420p,crop=127:13:0:0:exact=1[a];testsrc2=s=130x14:r=5:d=0.4,format=yuv420p,crop=129:13:1:1:exact=1[b];testsrc2=s=200x10:r=5:d=0.4,format=yuv420p,crop=200:9:0:1:exact=1[c];testsrc2=s=56x10:r=5:d=0.4,format=yuv420p,crop=56:9:0:0:exact=1[d]
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP XSTACK) += fate-filter-xstack-grid fate-filter-xstack-layout
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP HSTACK VSTACK) += fate-filter-xstack-hvstack
fate-filter-xstack-grid:    CMD = framecrc -lavfi "$(XSTACK_SRC);[a][b][c][d]xstack=grid=2x2"
fate-filter-xstack-layout:  CMD = framecrc -lavfi "$(XSTACK_SRC);[a][b][c][d]xstack=inputs=4:layout=0_0|w0_0|0_h0|w2_h1"
fate-filter-xstack-hvstack: CMD = framecrc -lavfi "$(XSTACK_SRC);[a][b]hstack[t];[c][d]hstack[u];[t][u]vstack"
fate-filter-xstack-layout fate-filter-xstack-hvstack: REF = $(SRC_PATH)/tests/ref/fate/filter-xstack-grid

# the middle input has an odd y and height and is copied after the bottom
# one, so its chroma must stop where the chroma of the bottom one starts
XSTACK_ROWS_SRC = testsrc2=s=48x32:r=5:d=0.4,format=yuv420p,crop=48:10:0:4[a];testsrc2=s=48x32:r=5:d=0.4,format=yuv420p,crop=48:9:0:3:exact=1[b];testsrc2=s=48x32:r=5:d=0.4,format=yuv420p,crop=48:13:0:0:exact=1[c]
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP XSTACK) += fate-filter-xstack-rows
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP VSTACK) += fate-filter-xstack-rows-vstack
fate-filter-xstack-rows:        CMD = framecrc -lavfi "$(XSTACK_ROWS_SRC);[a][b][c]xstack=inputs=3:layout=0_h1+h2|0_h2|0_0"
fate-filter-xstack-rows-vstack: CMD = framecrc -lavfi "$(XSTACK_ROWS_SRC);[c][b][a]vstack=inputs=3"
fate-filter-xstack-rows-vstack: REF = $(SRC_PATH)/tests/ref/fate/filter-xstack-rows

# fill paints the area above and below the second input
XSTACK_FILL_SRC = testsrc2=s=48x32:r=5:d=0.4,format=yuv420p,crop=15:14:0:0:exact=1[a];testsrc2=s=48x32:r=5:d=0.4,format=yuv420p,crop=8:8:4:4[b]
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP XSTACK) += fate-filter-xstack-fill
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP PAD HSTACK) += fate-filter-xstack-fill-pad
fate-filter-xstack-fill:     CMD = framecrc -lavfi "$(XSTACK_FILL_SRC);[a][b]xstack=layout=0_0|w0_4:fill=red"
fate-filter-xstack-fill-pad: CMD = framecrc -lavfi "$(XSTACK_FILL_SRC);[b]pad=8:14:0:4:red[p];[a][p]hstack"
fate-filter-xstack-fill-pad: REF = $(SRC_PATH)/tests/ref/fate/filter-xstack-fill

# shortest stops after the 2 frames of the first input
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP XSTACK) += fate-filter-xstack-shortest
fate-filter-xstack-shortest: CMD = framecrc -lavfi "testsrc2=s=48x32:r=5:d=0.4,format=yuv420p,crop=16:16:0:0[a];testsrc2=s=48x32:r=5:d=1,format=yuv420p,crop=16:16:0:0[b];[a][b]xstack=layout=0_0|w0_0:shortest=1"

FATE_FILTER_OVERLAY-$(call FILTERDEMDEC, SCALE OVERLAY, IMAGE2, PGMYUV) += fate-filter-overlay
fate-filter-overlay: CMD = framecrc -c:v pgmyuv -i $(SRC) -c:v pgmyuv -i $(SRC) -/filter_complex $(FILTERGRAPH)

FATE_FILTER_OVERLAY-$(call FILTERDEMDEC, SPLIT SCALE PAD OVERLAY, IMAGE2, PGMYUV) += $(addprefix fate-filter-overlay_, rgb yuv420 yuv420p10 nv12 nv21 yuv422 yuv422p10 yuv444 yuv444p10)
fate-filter-overlay_%: CMD = framecrc -auto_conversion_filters -c:v pgmyuv -i $(SRC) -/filter_complex $(FILTERGRAPH)
fate-filter-overlay_yuv420: CMD = framecrc -c:v pgmyuv -i $(SRC) -/filter_complex $(FILTERGRAPH)
fate-filter-overlay_%p10: CMD = framecrc -auto_conversion_filters -c:v pgmyuv -i $(SRC) -/filter_complex $(FILTERGRAPH) -pix_fmt $(@:fate-filter-overlay_%=%)le -frames:v 3

$(addprefix fate-filter-overlay_, nv12 nv21): REF = $(SRC_PATH)/tests/ref/fate/filter-overlay_yuv420

FATE_FILTER_OVERLAY_SAMPLES-$(call FILTERDEMDEC, SCALE OVERLAY, MATROSKA, H264 DVDSUB) += fate-filter-overlay-dvdsub-2397
fate-filter-overlay-dvdsub-2397: CMD = framecrc -auto_conversion_filters -flags bitexact -i $(TARGET_SAMPLES)/filter/242_4.mkv -/filter_complex $(FILTERGRAPH) -c:a copy

FATE_FILTER_OVERLAY := $(FATE_FILTER_OVERLAY-yes) $(FATE_FILTER_OVERLAY_SAMPLES-yes)
$(FATE_FILTER_OVERLAY): FILTERGRAPH = $(TARGET_PATH)/tests/data/filtergraphs/$(@:fate-filter-%=%)
$(FATE_FILTER_OVERLAY): fate-filter-%: tests/data/filtergraphs/%
FATE_FILTER_VSYNTH-yes += $(FATE_FILTER_OVERLAY-yes)

FATE_FILTER_OVERLAY_ALPHA-$(call FILTERDEMDEC, COLOR FORMAT OVERLAY SCALE, IMAGE_PNG_PIPE, PNG) := yuv420_yuva420 yuv422_yuva422 yuv444_yuva444 gbrp_gbrap yuva420_yuva420 yuva422_yuva422 yuva444_yuva444 gbrap_gbrap
FATE_FILTER_OVERLAY_ALPHA-$(call FILTERDEMDEC, COLOR FORMAT OVERLAY, IMAGE_PNG_PIPE, PNG) += rgb_rgba rgba_rgba
FATE_FILTER_OVERLAY_ALPHA := $(addprefix fate-filter-overlay_, $(FATE_FILTER_OVERLAY_ALPHA-yes))
$(FATE_FILTER_OVERLAY_ALPHA): SRC = $(TARGET_SAMPLES)/png1/lena-rgba.png
$(FATE_FILTER_OVERLAY_ALPHA): CMD = framecrc -i $(SRC) -sws_flags +accurate_rnd+bitexact -vf $(FILTER) -frames:v 1

fate-filter-overlay_yuv420_yuva420:  FILTER = "scale,format=yuva420p[over];color=black:128x128,format=yuv420p[main];[main][over]overlay=format=yuv420"
fate-filter-overlay_yuv422_yuva422:  FILTER = "scale,format=yuva422p[over];color=black:128x128,format=yuv422p[main];[main][over]overlay=format=yuv422"
fate-filter-overlay_yuv444_yuva444:  FILTER = "scale,format=yuva444p[over];color=black:128x128,format=yuv444p[main];[main][over]overlay=format=yuv444"
fate-filter-overlay_rgb_rgba:        FILTER = "format=rgba[over];color=black:128x128,format=rgb24[main];[main][over]overlay=format=rgb"
fate-filter-overlay_gbrp_gbrap:      FILTER = "scale,format=gbrap[over];color=black:128x128,format=gbrp[main];[main][over]overlay=format=gbrp"

fate-filter-overlay_yuva420_yuva420: FILTER = "scale,format=yuva420p[over];color=black:128x128,format=yuva420p[main];[main][over]overlay=format=yuv420"
fate-filter-overlay_yuva422_yuva422: FILTER = "scale,format=yuva422p[over];color=black:128x128,format=yuva422p[main];[main][over]overlay=format=yuv422"
fate-filter-overlay_yuva444_yuva444: FILTER = "scale,format=yuva444p[over];color=black:128x128,format=yuva444p[main];[main][over]overlay=format=yuv444"
fate-filter-overlay_rgba_rgba:       FILTER = "format=rgba[over];color=black:128x128,format=rgba[main];[main][over]overlay=format=rgb"
fate-filter-overlay_gbrap_gbrap:     FILTER = "scale,format=gbrap[over];color=black:128x128,format=gbrap[main];[main][over]overlay=format=gbrp"

FATE_FILTER_SAMPLES-yes += $(FATE_FILTER_OVERLAY_SAMPLES-yes) $(FATE_FILTER_OVERLAY_ALPHA)

# The first letter describes the main input and the second the overlay.
# s=straight, p=premultiplied. We premultiply in 4:4:4 before subsampling.
FATE_OVERLAY_s = format=yuva444p:alpha_modes=straight
FATE_OVERLAY_p = $(FATE_OVERLAY_s),premultiply=inplace=1
FATE_OVERLAY_INPUT = $(FATE_OVERLAY_$(1)),scale=flags=accurate_rnd+bitexact,format=yuva420p
FATE_OVERLAY_MAIN = gradients=s=127x97:r=5:d=1:seed=9:speed=0:c0=0x19dddd19:c1=0xe54444e5,scale=flags=accurate_rnd+bitexact,$(call FATE_OVERLAY_INPUT,$(1))
FATE_OVERLAY_OVER = testsrc2=s=83x71:alpha=96:r=5:d=1,$(call FATE_OVERLAY_INPUT,$(1))
FATE_OVERLAY_CMD = framecrc -lavfi \
    "$(call FATE_OVERLAY_MAIN,$(1))[main];$(call FATE_OVERLAY_OVER,$(2))[over];[main][over]overlay=x=18:y=-4:format=yuv420:alpha=$(if $(filter p,$(2)),premultiplied,straight)"

FATE_FILTER_OVERLAY_SYNTH-$(call FILTERFRAMECRC, GRADIENTS TESTSRC2 FORMAT SCALE OVERLAY) += fate-filter-overlay-ss
FATE_FILTER_OVERLAY_SYNTH-$(call FILTERFRAMECRC, GRADIENTS TESTSRC2 FORMAT SCALE OVERLAY PREMULTIPLY) += $(addprefix fate-filter-overlay-, sp ps pp)
fate-filter-overlay-ss: CMD = $(call FATE_OVERLAY_CMD,s,s)
fate-filter-overlay-sp: CMD = $(call FATE_OVERLAY_CMD,s,p)
fate-filter-overlay-ps: CMD = $(call FATE_OVERLAY_CMD,p,s)
fate-filter-overlay-pp: CMD = $(call FATE_OVERLAY_CMD,p,p)

FATE_FILTER-yes += $(FATE_FILTER_OVERLAY_SYNTH-yes)
fate-filter-overlays: $(FATE_FILTER_OVERLAY) $(FATE_FILTER_OVERLAY_ALPHA) $(FATE_FILTER_OVERLAY_SYNTH-yes)

# framesync options through overlay, the second input covers the main one
# so each output frame is a frame of one of the two inputs
FATE_FRAMESYNC = $(addprefix fate-filter-framesync-, eof-repeat eof-endall eof-pass shortest norepeatlast main-short main-short-shortest)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE OVERLAY) += $(FATE_FRAMESYNC)
$(FATE_FRAMESYNC): CMD = framecrc -lavfi "testsrc2=s=32x32:r=5:d=$(MAIN_DUR),format=yuv420p[a];testsrc2=s=32x32:r=5:d=$(SECOND_DUR),format=yuva420p,negate[b];[a][b]overlay=$(FSYNC_OPTS)"
$(FATE_FRAMESYNC): MAIN_DUR = 1
$(FATE_FRAMESYNC): SECOND_DUR = 0.4
fate-filter-framesync-eof-repeat:   FSYNC_OPTS = eof_action=repeat
fate-filter-framesync-eof-endall:   FSYNC_OPTS = eof_action=endall
fate-filter-framesync-eof-pass:     FSYNC_OPTS = eof_action=pass
fate-filter-framesync-shortest:     FSYNC_OPTS = shortest=1
fate-filter-framesync-shortest:     REF = $(SRC_PATH)/tests/ref/fate/filter-framesync-eof-endall
fate-filter-framesync-norepeatlast: FSYNC_OPTS = repeatlast=0
fate-filter-framesync-norepeatlast: REF = $(SRC_PATH)/tests/ref/fate/filter-framesync-eof-pass
# a main input that ends first
fate-filter-framesync-main-short fate-filter-framesync-main-short-shortest: MAIN_DUR = 0.4
fate-filter-framesync-main-short fate-filter-framesync-main-short-shortest: SECOND_DUR = 1
# the overlay moves off the frame after 0.5 s to show which main frame is kept
fate-filter-framesync-main-short:          FSYNC_OPTS = eof_action=repeat:x=W*floor(2*t)
fate-filter-framesync-main-short-shortest: FSYNC_OPTS = shortest=1
fate-filter-framesync-main-short-shortest: REF = $(SRC_PATH)/tests/ref/fate/filter-framesync-eof-endall

# a second input that starts at 0.4 s, and one at 2 fps against 5 fps
FATE_FRAMESYNC_LATE = fate-filter-framesync-late fate-filter-framesync-late-pass
FATE_FRAMESYNC_RATE = fate-filter-framesync-rate fate-filter-framesync-rate-nearest
FATE_FRAMESYNC_TS = $(FATE_FRAMESYNC_LATE) $(FATE_FRAMESYNC_RATE)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE SETPTS OVERLAY) += $(FATE_FRAMESYNC_LATE)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE OVERLAY) += $(FATE_FRAMESYNC_RATE)
$(FATE_FRAMESYNC_TS): CMD = framecrc -lavfi "testsrc2=s=32x32:r=5:d=1,format=yuv420p[a];testsrc2=s=32x32:$(SECOND),format=yuva420p,negate[b];[a][b]overlay=$(FSYNC_OPTS)"
$(FATE_FRAMESYNC_LATE): SECOND = r=5:d=0.4,setpts=PTS+0.4/TB
fate-filter-framesync-late:         FSYNC_OPTS = eof_action=repeat
fate-filter-framesync-late-pass:    FSYNC_OPTS = eof_action=pass
$(FATE_FRAMESYNC_RATE): SECOND = r=2:d=1
fate-filter-framesync-rate:         FSYNC_OPTS = ts_sync_mode=default
fate-filter-framesync-rate-nearest: FSYNC_OPTS = ts_sync_mode=nearest

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_PHASE_FILTER) += fate-filter-phase
fate-filter-phase: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf phase

# reverse makes vflip flip frames it did not allocate itself, so that phase gets negative linesizes
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 REVERSE VFLIP PHASE) += fate-filter-phase-bottom-up fate-filter-phase-bottom-up-2rows
fate-filter-phase-bottom-up:       CMD = framecrc -lavfi "testsrc2=s=64x24:r=5:d=1,phase=t,reverse,vflip,phase"
fate-filter-phase-bottom-up-2rows: CMD = framecrc -lavfi "testsrc2=s=64x2:r=3:d=1,reverse,vflip,phase"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR CONCAT FORMAT PHOTOSENSITIVITY) += fate-filter-photosensitivity-blend
fate-filter-photosensitivity-blend: CMD = framecrc -lavfi "color=black:s=16x16:r=1:d=1[black];color=white:s=16x16:r=1:d=2[white];[black][white]concat=n=2:v=1:a=0,format=rgb24,photosensitivity=frames=2:threshold=95:blend=0.5" -pix_fmt rgb24

PHOTOSENSITIVITY_METADATA_DEPS = FFPROBE LAVFI_INDEV COLOR_FILTER CONCAT_FILTER FORMAT_FILTER \
                                 PHOTOSENSITIVITY_FILTER WRAPPED_AVFRAME_DECODER
FATE_FILTER_FFPROBE-$(call ALLYES, $(PHOTOSENSITIVITY_METADATA_DEPS)) += fate-filter-metadata-photosensitivity-blend0
fate-filter-metadata-photosensitivity-blend0: CMD = $(FILTER_METADATA_COMMAND) "color=black:s=16x16:r=1:d=1[black];color=white:s=16x16:r=1:d=1[white];[black][white]concat=n=2:v=1:a=0,format=rgb24,photosensitivity=frames=2:threshold=95:blend=0"

FATE_REMOVEGRAIN := 00 01 02 03 04 05 06 07 08 09 10 11 12 13 14 15 \
                    16 17 18 19 20 21 22 23 24
FATE_REMOVEGRAIN := $(addprefix fate-filter-removegrain-mode-, $(FATE_REMOVEGRAIN))
$(FATE_REMOVEGRAIN): MODE = $(word 5, $(subst -, ,$(@)))
$(FATE_REMOVEGRAIN): CMD = framecrc -c:v pgmyuv -i $(SRC) -frames:v 1 -vf removegrain=$(MODE):$(MODE):$(MODE)
FATE_REMOVEGRAIN-$(call FILTERDEMDEC, REMOVEGRAIN, IMAGE2, PGMYUV) += $(FATE_REMOVEGRAIN)
fate-filter-removegrain: $(FATE_REMOVEGRAIN-yes)
FATE_FILTER_VSYNTH-yes += $(FATE_REMOVEGRAIN-yes)

# planes without a whole SIMD block: 2 columns of luma, 1 column of chroma
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 REMOVEGRAIN) += fate-filter-removegrain-narrow
fate-filter-removegrain-narrow: CMD = framecrc -lavfi testsrc2=s=2x8:r=1:d=1,removegrain=1:1:1 -pix_fmt yuv420p

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_SEPARATEFIELDS_FILTER) += fate-filter-separatefields
fate-filter-separatefields: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf separatefields

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_WEAVE_FILTER) += fate-filter-weave
fate-filter-weave: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf weave=bottom

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_SELECT_FILTER) += fate-filter-select-alternate
fate-filter-select-alternate: tests/data/filtergraphs/select-alternate
fate-filter-select-alternate: CMD = framecrc -c:v pgmyuv -i $(SRC) -/filter $(TARGET_PATH)/tests/data/filtergraphs/select-alternate

FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE SELECT_FILTER SMPTEBARS_FILTER LAVFI_INDEV) += fate-filter-select-ffprobe
fate-filter-select-ffprobe: CMD = probe -print_format compact -show_entries packet=stream_index,pts,pts_time -f lavfi "smptebars=d=1,select=n=2:e=1[out0][out1]"

FATE_FILTER-$(call FILTERFRAMECRC, SMPTEBARS SELECT, LAVFI_INDEV WRAPPED_AVFRAME_ENCODER NULL_MUXER) += fate-filter-select-buffering
fate-filter-select-buffering: tests/data/filtergraphs/select-buffering
fate-filter-select-buffering: CMD = framecrc -filter_buffered_frames 1 -f lavfi -i "smptebars=d=21" -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/select-buffering -map "[o1]" -f null none -map "[o2]" -f null none -map "[o3]"

FATE_FILTER_VSYNTH_PGMYUV-$(call ALLYES, SETPTS_FILTER  SETTB_FILTER) += fate-filter-setpts
fate-filter-setpts: tests/data/filtergraphs/setpts
fate-filter-setpts: CMD = framecrc -c:v pgmyuv -i $(SRC) -/filter $(TARGET_PATH)/tests/data/filtergraphs/setpts

FATE_SHUFFLEFRAMES += fate-filter-shuffleframes
fate-filter-shuffleframes: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf shuffleframes="2|1|0"

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_SHUFFLEFRAMES_FILTER) += $(FATE_SHUFFLEFRAMES)

FATE_SHUFFLEPLANES-$(call ALLYES, SCALE_FILTER SHUFFLEPLANES_FILTER) += fate-filter-shuffleplanes-dup-luma
fate-filter-shuffleplanes-dup-luma: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=yuva444p,shuffleplanes=0:0:0:0

FATE_SHUFFLEPLANES-$(CONFIG_SHUFFLEPLANES_FILTER) += fate-filter-shuffleplanes-swapuv
fate-filter-shuffleplanes-swapuv: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf shuffleplanes=0:2:1:0

FATE_FILTER_VSYNTH_PGMYUV-yes += $(FATE_SHUFFLEPLANES-yes)

FATE_SWAPRECT += fate-filter-swaprect
fate-filter-swaprect: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf swaprect

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_SWAPRECT_FILTER) += $(FATE_SWAPRECT)

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_TBLEND_FILTER) += fate-filter-tblend
fate-filter-tblend: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf tblend=all_mode=difference128

# the same picture at two sizes has the same histogram, so the first input is unchanged
MIDEQ_SMALL = nullsrc=s=32x24:r=1:d=1,format=gray,geq=lum=X*7+Y
MIDEQ_LARGE = nullsrc=s=64x48:r=1:d=1,format=gray,geq=lum=floor(X/2)*7+floor(Y/2)
# two flat halves in both inputs, each meets its counterpart halfway
MIDEQ_HALVES = nullsrc=s=$(1)x256:r=1:d=1,format=gray10,geq=lum=if(lt(2*X\,W)\,$(2)\,$(3))
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ MIDEQUALIZER) += fate-filter-midequalizer-larger
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ) += fate-filter-midequalizer-larger-src
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ MIDEQUALIZER SCALE) += fate-filter-midequalizer-smaller
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE) += fate-filter-midequalizer-smaller-src
fate-filter-midequalizer-larger:      CMD = framecrc -lavfi "$(MIDEQ_SMALL)[a];$(MIDEQ_LARGE)[b];[a][b]midequalizer"
fate-filter-midequalizer-larger-src:  CMD = framecrc -lavfi "$(MIDEQ_SMALL)"
# the pixel counts don't scale to whole numbers, the output is 0, 150, 200
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ MIDEQUALIZER) += fate-filter-midequalizer-rounding
fate-filter-midequalizer-rounding: CMD = framecrc -lavfi "nullsrc=s=3x1:r=1:d=1,format=gray,geq=lum=X*100[a];nullsrc=s=2x1:r=1:d=1,format=gray,geq=lum=X*200[b];[a][b]midequalizer"
fate-filter-midequalizer-smaller:     CMD = framecrc -lavfi "$(call MIDEQ_HALVES,512,160,200)[a];$(call MIDEQ_HALVES,256,800,840)[b];[a][b]midequalizer,scale" -pix_fmt gray10le
fate-filter-midequalizer-smaller-src: CMD = framecrc -lavfi "$(call MIDEQ_HALVES,512,480,520),scale" -pix_fmt gray10le
fate-filter-midequalizer-larger-src:  REF = $(SRC_PATH)/tests/ref/fate/filter-midequalizer-larger
fate-filter-midequalizer-smaller-src: REF = $(SRC_PATH)/tests/ref/fate/filter-midequalizer-smaller

# planes with the same mean, so the output is the input
GREYEDGE_SRC = nullsrc=s=4x4:r=1:d=1,format=gbrp,geq=r=160*not(X+Y):g=10:b=10
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ GREYEDGE) += fate-filter-greyedge
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ) += fate-filter-greyedge-src
fate-filter-greyedge:     CMD = framecrc -lavfi "$(GREYEDGE_SRC),greyedge=difford=0:minknorm=1:sigma=0"
fate-filter-greyedge-src: CMD = framecrc -lavfi "$(GREYEDGE_SRC)"
fate-filter-greyedge-src: REF = $(SRC_PATH)/tests/ref/fate/filter-greyedge

# the same seed given per component and for all of them
NOISE_SRC = nullsrc=s=64x48:r=1:d=1,format=yuv444p,geq=lum=128:cb=128:cr=128
FATE_NOISE_SEED = fate-filter-noise-seed fate-filter-noise-seed-all
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ NOISE) += $(FATE_NOISE_SEED)
$(FATE_NOISE_SEED): REF = $(SRC_PATH)/tests/ref/fate/filter-noise-seed
fate-filter-noise-seed:     CMD = framecrc -lavfi "$(NOISE_SRC),noise=alls=20:allf=u:c0_seed=5:c1_seed=5:c2_seed=5"
fate-filter-noise-seed-all: CMD = framecrc -lavfi "$(NOISE_SRC),noise=alls=20:allf=u:all_seed=5"

FATE_FILTER-$(call FILTERFRAMECRC, BLEND FORMAT NULLSRC SCALE SPLIT) += fate-filter-blend-expr-clipping
fate-filter-blend-expr-clipping: CMD = framecrc -lavfi "nullsrc=s=1x1:d=1:r=1,format=gray10,split[a][b];[a][b]blend=c0_expr=1024,scale" -pix_fmt gray10le

# each mode matches its formula given as an expression
BLEND_CLIP_SRC = nullsrc=s=16x16:r=1:d=1,format=gbrp10,geq=r=$(1)*1023/15:g=$(1)*1023/15:b=$(1)*1023/15
FATE_BLEND_CLIP = fate-filter-blend-clip fate-filter-blend-clip-expr
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ BLEND SCALE) += $(FATE_BLEND_CLIP)
$(FATE_BLEND_CLIP): CMD = framecrc -lavfi "$(call BLEND_CLIP_SRC,X)[a];$(call BLEND_CLIP_SRC,Y)[b];[a][b]blend=$(MODES),scale" -pix_fmt gbrp10le
$(FATE_BLEND_CLIP): REF = $(SRC_PATH)/tests/ref/fate/filter-blend-clip
fate-filter-blend-clip:      MODES = c0_mode=bleach:c1_mode=stain
fate-filter-blend-clip-expr: MODES = c0_expr=max(1023-A-B\,0):c1_expr=min(2046-A-B\,1023)

BLEND_16BIT_SRC = nullsrc=s=16x16:r=1:d=1,format=gbrap16,geq=r=$(1)*65535/15:g=$(1)*65535/15:b=$(1)*65535/15:a=$(1)*65535/15
FATE_BLEND_16BIT = fate-filter-blend-16bit fate-filter-blend-16bit-expr
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ BLEND SCALE) += $(FATE_BLEND_16BIT)
$(FATE_BLEND_16BIT): CMD = framecrc -lavfi "$(call BLEND_16BIT_SRC,X)[a];$(call BLEND_16BIT_SRC,Y)[b];[a][b]blend=$(MODES),scale" -pix_fmt gbrap16le
$(FATE_BLEND_16BIT): REF = $(SRC_PATH)/tests/ref/fate/filter-blend-16bit
fate-filter-blend-16bit:      MODES = c0_mode=multiply:c1_mode=exclusion:c2_mode=divide:c3_mode=dodge
fate-filter-blend-16bit-expr: MODES = c0_expr=A*B/65535:c1_expr=A+B-floor(2*A*B/65535):c2_expr=if(B\,min(65535*A/B\,65535)\,65535):c3_expr=if(eq(A\,65535)\,A\,min(B*65536/(65535-A)\,65535))

# the frame kept for hstack is not writable, so the unprocessed right and bottom borders have to be copied
FATE_FILTER_DCTDNOIZ_BORDER = fate-filter-dctdnoiz-border-gbrp fate-filter-dctdnoiz-border-rgb24
$(FATE_FILTER_DCTDNOIZ_BORDER): CMD = framecrc -lavfi "testsrc2=s=64x64:r=1:d=2,format=$(@:fate-filter-dctdnoiz-border-%=%),split[a][b];[a]dctdnoiz=overlap=5[c];[b][c]hstack,split[d][e];[d]crop=2:64:126:0[right];[e]crop=64:2:64:62[bottom]" -map "[right]" -map "[bottom]"
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SPLIT DCTDNOIZ HSTACK CROP) += $(FATE_FILTER_DCTDNOIZ_BORDER)

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_TELECINE_FILTER) += fate-filter-telecine
fate-filter-telecine: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf telecine

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 TMEDIAN) += fate-filter-tmedian fate-filter-tmedian-enable
fate-filter-tmedian:        CMD = framecrc -lavfi testsrc2=d=1:r=10,tmedian=radius=2
fate-filter-tmedian-enable: CMD = framecrc -lavfi "testsrc2=d=1:r=10,tmedian=radius=2:enable=gte(t\,0.65)"

FATE_LIBAVFILTER-$(CONFIG_TMEDIAN_FILTER) += fate-filter-tmedian-video-hint
fate-filter-tmedian-video-hint: $(APITESTSDIR)/api-filter-tmedian-test$(EXESUF)
fate-filter-tmedian-video-hint: CMD = run $(APITESTSDIR)/api-filter-tmedian-test$(EXESUF)

# tpad needs a valid EOF timestamp from a movie without frames
FATE_FILTER-$(call FILTERFRAMECRC, MOVIE COLOR TPAD, LAVFI_INDEV WRAPPED_AVFRAME_DECODER) += fate-filter-movie-empty
fate-filter-movie-empty: CMD = framecrc -lavfi movie=filename=color=d=0:f=lavfi,tpad=stop_duration=0.08:color=gray

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP TINTERLACE VFLIP) += fate-filter-tinterlace-merge-odd fate-filter-tinterlace-mergex2-odd fate-filter-tinterlace-pad-odd
fate-filter-tinterlace-merge-odd:   CMD = framecrc -lavfi testsrc2=s=64x18:r=4:d=1,format=yuv420p,crop=64:17:0:0:exact=1,tinterlace=merge,vflip
fate-filter-tinterlace-mergex2-odd: CMD = framecrc -lavfi testsrc2=s=64x18:r=4:d=1,format=yuv420p,crop=64:17:0:0:exact=1,tinterlace=mergex2,vflip
fate-filter-tinterlace-pad-odd:     CMD = framecrc -lavfi testsrc2=s=64x18:r=4:d=1,format=yuv420p,crop=64:17:0:0:exact=1,tinterlace=pad,vflip

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 TPAD) += fate-filter-tpad-add fate-filter-tpad-clone fate-filter-tpad-add-duration
fate-filter-tpad-add:   CMD = framecrc -lavfi testsrc2=d=1:r=2,tpad=start=1:stop=3:color=gray
fate-filter-tpad-clone: CMD = framecrc -lavfi testsrc2=d=1:r=2,tpad=start=1:stop=2:stop_mode=clone:color=black
fate-filter-tpad-add-duration: CMD = framecrc -lavfi testsrc2=d=1:r=2,tpad=start_duration=0.5s:stop_duration=1.5s:color=gray

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_TRANSPOSE_FILTER) += fate-filter-transpose
fate-filter-transpose: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf transpose

# keep slices >= 8 rows tall so non-multiple-of-8 widths hit the right-edge strip
FATE_FILTER_TRANSPOSE_UNALIGNED := $(addprefix fate-filter-transpose-unaligned-, cclock_flip clock cclock clock_flip)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 TRANSPOSE) += $(FATE_FILTER_TRANSPOSE_UNALIGNED)
$(FATE_FILTER_TRANSPOSE_UNALIGNED): CMD = framecrc -filter_complex_threads 1 -lavfi testsrc2=s=38x26:r=1:d=1,transpose=dir=$(@:fate-filter-transpose-unaligned-%=%) -pix_fmt yuv420p

FATE_TRIM += fate-filter-trim-duration
fate-filter-trim-duration: CMD = framecrc -i $(SRC) -vf trim=start=0.4:duration=0.05

FATE_TRIM += fate-filter-trim-frame
fate-filter-trim-frame: CMD = framecrc -i $(SRC) -vf trim=start_frame=3:end_frame=10

FATE_TRIM += fate-filter-trim-mixed
fate-filter-trim-mixed: CMD = framecrc -i $(SRC) -vf trim=start=0.2:end=0.4:start_frame=1:end_frame=3

FATE_TRIM += fate-filter-trim-time
fate-filter-trim-time: CMD = framecrc -i $(SRC) -vf trim=0:0.09

FATE_FILTER_VSYNTH-$(call FILTERDEMDEC, TRIM, IMAGE2, PGM) += $(FATE_TRIM)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 UNTILE) += fate-filter-untile
fate-filter-untile: CMD = framecrc -lavfi testsrc2=d=1:r=2,untile=2x2

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 UNTILE) += fate-filter-untile-yuv422p
fate-filter-untile-yuv422p: CMD = framecrc -lavfi testsrc2=d=1:r=2,format=yuv422p,untile=2x2

FATE_FILTER_VSYNTH_PGMYUV-$(CONFIG_UNSHARP_FILTER) += fate-filter-unsharp
fate-filter-unsharp: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf unsharp=11:11:-1.5:11:11:-1.5

FATE_FILTER_VSYNTH-$(call FILTERFRAMECRC, TESTSRC2 SCALE UNSHARP) += fate-filter-unsharp-yuv420p10
fate-filter-unsharp-yuv420p10: CMD = framecrc -lavfi testsrc2=r=2:d=10,scale,format=yuv420p10,unsharp=11:11:-1.5:11:11:-1.5,scale -pix_fmt yuv420p10le -flags +bitexact -sws_flags +accurate_rnd+bitexact

FATE_FILTER_SAMPLES-$(call FILTERDEMDEC, PERMS HQDN3D, SMJPEG, MJPEG) += fate-filter-hqdn3d-sample
fate-filter-hqdn3d-sample: tests/data/filtergraphs/hqdn3d
fate-filter-hqdn3d-sample: CMD = framecrc -idct simple -i $(TARGET_SAMPLES)/smjpeg/scenwin.mjpg -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/hqdn3d -an

FATE_FILTER_EPX-$(call FILTERDEMDEC, SCALE EPX, IMAGE2, PNG) = fate-filter-ep2x fate-filter-ep3x
FATE_FILTER_SAMPLES-yes += $(FATE_FILTER_EPX-yes)
fate-filter-ep2x: CMD = framecrc -i $(TARGET_SAMPLES)/filter/pixelart%d.png -vf scale,format=rgb32,epx=2,scale,format=bgra
fate-filter-ep3x: CMD = framecrc -i $(TARGET_SAMPLES)/filter/pixelart%d.png -vf scale,format=rgb32,epx=3,scale,format=bgra
fate-filter-epx: $(FATE_FILTER_EPX-yes)

FATE_FILTER_HQX-$(call FILTERDEMDEC, SCALE HQX, IMAGE2, PNG) = fate-filter-hq2x fate-filter-hq3x fate-filter-hq4x
FATE_FILTER_SAMPLES-yes += $(FATE_FILTER_HQX-yes)
fate-filter-hq2x: CMD = framecrc -i $(TARGET_SAMPLES)/filter/pixelart%d.png -vf scale,format=rgb32,hqx=2,scale,format=bgra
fate-filter-hq3x: CMD = framecrc -i $(TARGET_SAMPLES)/filter/pixelart%d.png -vf scale,format=rgb32,hqx=3,scale,format=bgra
fate-filter-hq4x: CMD = framecrc -i $(TARGET_SAMPLES)/filter/pixelart%d.png -vf scale,format=rgb32,hqx=4,scale,format=bgra
fate-filter-hqx: $(FATE_FILTER_HQX-yes)

FATE_FILTER_XBR-$(call FILTERDEMDEC, SCALE XBR, IMAGE2, PNG) = fate-filter-2xbr fate-filter-3xbr fate-filter-4xbr
FATE_FILTER_SAMPLES-yes += $(FATE_FILTER_XBR-yes)
fate-filter-2xbr: CMD = framecrc -i $(TARGET_SAMPLES)/filter/pixelart%d.png -vf scale,xbr=2,scale -pix_fmt bgra
fate-filter-3xbr: CMD = framecrc -i $(TARGET_SAMPLES)/filter/pixelart%d.png -vf scale,xbr=3,scale -pix_fmt bgra
fate-filter-4xbr: CMD = framecrc -i $(TARGET_SAMPLES)/filter/pixelart%d.png -vf scale,xbr=4,scale -pix_fmt bgra
fate-filter-xbr: $(FATE_FILTER_XBR-yes)

FATE_FILTER_SAMPLES-$(call FILTERDEMDEC, PERMS CURVES, AVI, UTVIDEO) += fate-filter-curves
fate-filter-curves: CMD = framecrc -i $(TARGET_SAMPLES)/utvideo/utvideo_rgb_median.avi -vf perms=random,curves=vintage

FATE_FILTER_SAMPLES-$(call FILTERDEMDEC, FORMAT PERMS GRADFUN SCALE, VMD, VMDVIDEO) += fate-filter-gradfun-sample
fate-filter-gradfun-sample: tests/data/filtergraphs/gradfun
fate-filter-gradfun-sample: CMD = framecrc -auto_conversion_filters -i $(TARGET_SAMPLES)/vmd/12.vmd -/filter $(TARGET_PATH)/tests/data/filtergraphs/gradfun -an -frames:v 20

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 CONCAT SENDCMD, FILE_PROTOCOL) += fate-filter-concat-next-last
fate-filter-concat-next-last: tests/data/filtergraphs/concat-next-last
fate-filter-concat-next-last: CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/concat-next-last

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC SINE CONCAT, FILE_PROTOCOL) += fate-filter-concat fate-filter-concat-vfr
fate-filter-concat: tests/data/filtergraphs/concat
fate-filter-concat: CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/concat
fate-filter-concat-vfr: tests/data/filtergraphs/concat-vfr
fate-filter-concat-vfr: CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/concat-vfr

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 CHROMASHIFT) += fate-filter-chromashift-smear fate-filter-chromashift-wrap
fate-filter-chromashift-smear: CMD = framecrc -lavfi testsrc2=r=5:d=1,chromashift=cbh=-1:cbv=1:crh=2:crv=-2:edge=smear -pix_fmt yuv420p
fate-filter-chromashift-wrap:  CMD = framecrc -lavfi testsrc2=r=5:d=1,chromashift=cbh=-1:cbv=1:crh=2:crv=-2:edge=wrap  -pix_fmt yuv420p

# $(call FATE_TSRC2,pix_fmt[,size[,duration[,rate]]]): testsrc2 converted to pix_fmt, two frames by default
FATE_TSRC2 = testsrc2=s=$(or $(2),64x48):r=$(or $(4),5):d=$(or $(3),0.4),scale=flags=accurate_rnd+bitexact,format=$(1)
FATE_TARGET_WORD = $(word $(1),$(subst -, ,$(@)))
# native-endian name of a pix_fmt written with le, for filters that only take native formats
FATE_NE = $(patsubst %le,%,$(1))
# $(call FATE_TSRC2_T,pix_fmt): ten 48x32 frames, for temporal filters
FATE_TSRC2_T = testsrc2=s=48x32:r=10:d=1,scale=flags=accurate_rnd+bitexact,format=$(1)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT MORPHO) += $(addprefix fate-filter-morpho-, gradient-gray16le tophat-gray tophat-gray16le blackhat-gray erode-gbrap open-planes)
fate-filter-morpho-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-morpho-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT)))[a];$(call FATE_TSRC2,$(call FATE_NE,$(FMT)),8x8)[b];[a][b]morpho=mode=$(call FATE_TARGET_WORD,4),scale" -pix_fmt $(FMT)
fate-filter-morpho-open-planes: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv444p)[a];$(call FATE_TSRC2,yuv444p,32x32)[b];[a][b]morpho=mode=open:planes=1"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT ELBG) += fate-filter-elbg-rgb24 fate-filter-elbg-use-alpha-rgb24 fate-filter-elbg-pal8
fate-filter-elbg-rgb24: CMD = framecrc -lavfi "$(call FATE_TSRC2,rgb24),elbg=l=8:seed=1"
fate-filter-elbg-use-alpha-rgb24: CMD = framecrc -lavfi "$(call FATE_TSRC2,rgb24),elbg=l=8:seed=1:use_alpha=1"
# the default l=256 makes ELBG write the whole palette
fate-filter-elbg-pal8: CMD = framecrc -lavfi "$(call FATE_TSRC2,rgb24),elbg=seed=2:pal8=1"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT FILLBORDERS) += $(addprefix fate-filter-fillborders-, \
    smear-yuv420p mirror-yuv420p fade-yuv420p reflect-yuv420p wrap-yuv420p \
    smear-yuv444p16le mirror-yuv444p16le fixed-yuv444p16le reflect-yuv444p16le wrap-yuv444p16le fade-yuv444p16le margins-yuv444p16le)
fate-filter-fillborders-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-fillborders-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT))),fillborders=left=5:right=3:top=2:bottom=4:mode=$(call FATE_TARGET_WORD,4):color=red,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ FILLBORDERS) += fate-filter-fillborders-margins-gbrap
fate-filter-fillborders-margins-gbrap: CMD = framecrc -lavfi "nullsrc=s=64x48:r=5:d=0.4,format=gbrap,geq=r=X+N:g=Y:b=X+Y:a=3*X+Y+N,fillborders=left=5:right=3:top=2:bottom=4:mode=margins"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT DISPLACE HFLIP NEGATE) += $(addprefix fate-filter-displace-, blank smear wrap mirror wrap-rgb24)
fate-filter-displace-%: FMT = yuv420p
fate-filter-displace-wrap-rgb24: FMT = rgb24
fate-filter-displace-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(FMT))[a];$(call FATE_TSRC2,$(FMT)),hflip[b];$(call FATE_TSRC2,$(FMT)),negate[c];[a][b][c]displace=edge=$(call FATE_TARGET_WORD,4)"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT LUT2 NEGATE) += fate-filter-lut2-8to16bit
fate-filter-lut2-8to16bit: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p)[a];$(call FATE_TSRC2,yuv420p),negate[b];[a][b]lut2=c0=x*256+y:d=16,format=yuv420p16,scale" -pix_fmt yuv420p16le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT TLUT2) += fate-filter-tlut2
fate-filter-tlut2: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,0.6),tlut2=c0=(x+y)/2:c1=abs(x-y)"

# inputs of different depths, the 8-bit sums get clipped
LUT2_MIXED = nullsrc=s=64x64:r=1:d=1,format=$(1),geq=lum=$(2)[a];nullsrc=s=64x64:r=1:d=1,format=$(3),geq=lum=$(4)[b];[a][b]lut2
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ LUT2) += fate-filter-lut2-10-8-8bit
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE LUT2) += fate-filter-lut2-8-10-12bit
fate-filter-lut2-10-8-8bit: CMD = framecrc -lavfi "$(call LUT2_MIXED,gray10,15*X+Y,gray,4*Y)=c0=floor(x/4)+y:d=8"
fate-filter-lut2-8-10-12bit: CMD = framecrc -lavfi "$(call LUT2_MIXED,gray,4*X,gray10,15*Y+X)=c0=4*x+y:d=12,scale" -pix_fmt gray12le

FATE_FILTER_LUT2_BAD = $(addprefix fate-filter-lut2-bad-, depth size)
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER NULLSRC_FILTER FORMAT_FILTER LUT2_FILTER) += $(FATE_FILTER_LUT2_BAD)
$(FATE_FILTER_LUT2_BAD): CMP = grep
fate-filter-lut2-bad-depth: REF = Unsupported output bit depth 11
fate-filter-lut2-bad-depth: CMD = probe -f lavfi "nullsrc=s=16x16:r=1:d=1,format=gray[a];nullsrc=s=16x16:r=1:d=1,format=gray[b];[a][b]lut2=d=11"; test $$? -eq 1
fate-filter-lut2-bad-size: REF = size 16x16.*size 16x8
fate-filter-lut2-bad-size: CMD = probe -f lavfi "nullsrc=s=16x16:r=1:d=1,format=gray[a];nullsrc=s=16x8:r=1:d=1,format=gray[b];[a][b]lut2"; test $$? -eq 1

# negated from the second frame on
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SENDCMD LUT, FILE_PROTOCOL) += fate-filter-lut-command
fate-filter-lut-command: tests/data/filtergraphs/lut-command
fate-filter-lut-command: CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/lut-command

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT DATASCOPE) += $(addprefix fate-filter-datascope-, color-yuv420p color2-yuv420p color2-yuv444p10le dec)
fate-filter-datascope-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_TARGET_WORD,5)),datascope=s=256x192:x=4:y=4:mode=$(call FATE_TARGET_WORD,4):axis=1"
fate-filter-datascope-dec: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv444p10le),datascope=s=256x192:format=dec:components=5"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT PIXSCOPE) += $(addprefix fate-filter-pixscope-, gbrp yuv444p10le)
fate-filter-pixscope-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_TARGET_WORD,4),640x480),pixscope=x=0.3:y=0.6:w=9:h=9:wx=0.5:wy=0.5"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT OSCILLOSCOPE) += fate-filter-oscilloscope-gbrp
fate-filter-oscilloscope-gbrp: CMD = framecrc -lavfi "$(call FATE_TSRC2,gbrp,1152x240),oscilloscope=x=0.5:y=0.5:s=1:t=0.3:c=15:tw=1:g=1:st=1:sc=1"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CONVOLUTION) += $(addprefix fate-filter-convolution-, 3x3-yuv420p 3x3-yuv444p16le 5x5-yuv420p 5x5-yuv444p16le 7x7-yuv420p 7x7-yuv444p16le row-yuv420p row-yuv444p16le)
fate-filter-convolution-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-convolution-%: SRC = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)))
fate-filter-convolution-3x3-%: CMD = framecrc -lavfi "$(SRC),convolution=0m=1|2|1|2|4|2|1|2|1:0rdiv=1/16:1m=0|-1|0|-1|5|-1|0|-1|0:2m=1|1|1|1|1|1|1|1|1:2rdiv=1/9,scale" -pix_fmt $(FMT)
fate-filter-convolution-5x5-%: CMD = framecrc -lavfi "$(SRC),convolution=0m=1|4|6|4|1|4|16|24|16|4|6|24|36|24|6|4|16|24|16|4|1|4|6|4|1:0rdiv=1/256:0bias=8,scale" -pix_fmt $(FMT)
fate-filter-convolution-7x7-%: CMD = framecrc -lavfi "$(SRC),convolution=0m=1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1|1:0rdiv=1/49,scale" -pix_fmt $(FMT)
fate-filter-convolution-row-%: CMD = framecrc -lavfi "$(SRC),convolution=0m=1|2|3|2|1:0rdiv=1/9:0mode=row:1m=1|2|1:1mode=column:1rdiv=1/4,scale" -pix_fmt $(FMT)

FATE_EDGE_FILTERS-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT KIRSCH) += $(addprefix fate-filter-kirsch-, yuv420p yuv444p16le)
FATE_EDGE_FILTERS-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT PREWITT) += fate-filter-prewitt-yuv420p
FATE_EDGE_FILTERS-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT ROBERTS) += fate-filter-roberts-yuv420p
FATE_EDGE_FILTERS-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SCHARR) += fate-filter-scharr-yuv420p
FATE_FILTER-yes += $(FATE_EDGE_FILTERS-yes)
$(FATE_EDGE_FILTERS-yes): FMT = $(call FATE_TARGET_WORD,4)
$(FATE_EDGE_FILTERS-yes): CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT))),$(call FATE_TARGET_WORD,3)=planes=15:scale=2:delta=10,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT AMPLIFY) += $(addprefix fate-filter-amplify-, lim-yuv420p lim16-yuv420p16le lim-gbrap r1-yuv444p10le)
fate-filter-amplify-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-amplify-%: SRC = $(call FATE_TSRC2_T,$(call FATE_NE,$(FMT)))
fate-filter-amplify-lim-%:   CMD = framecrc -lavfi "$(SRC),amplify=radius=2:factor=3:threshold=20:tolerance=2:low=10:high=20,scale" -pix_fmt $(FMT)
fate-filter-amplify-lim16-%: CMD = framecrc -lavfi "$(SRC),amplify=radius=2:factor=3:threshold=5120:tolerance=512:low=2560:high=5120,scale" -pix_fmt $(FMT)
fate-filter-amplify-r1-%:    CMD = framecrc -lavfi "$(SRC),amplify=radius=1:factor=4:threshold=60:planes=1,scale" -pix_fmt $(FMT)

ATADENOISE_THR = 0a=0.3:0b=1:1a=0.3:1b=1:2a=0.3:2b=1
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT ATADENOISE) += $(addprefix fate-filter-atadenoise-, \
    p-yuv420p s-yuv420p sigp-yuv420p sigs-yuv420p \
    p-yuv444p16le s-yuv444p16le sigp-gbrap12le sigsl-gray10le)
fate-filter-atadenoise-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-atadenoise-%: SRC = $(call FATE_TSRC2_T,$(call FATE_NE,$(FMT)))
fate-filter-atadenoise-p-%:      CMD = framecrc -lavfi "$(SRC),atadenoise=$(ATADENOISE_THR),scale" -pix_fmt $(FMT)
fate-filter-atadenoise-s-%:      CMD = framecrc -lavfi "$(SRC),atadenoise=$(ATADENOISE_THR):a=s,scale" -pix_fmt $(FMT)
fate-filter-atadenoise-sigp-%:   CMD = framecrc -lavfi "$(SRC),atadenoise=$(ATADENOISE_THR):0s=1:1s=1:2s=1,scale" -pix_fmt $(FMT)
fate-filter-atadenoise-sigs-%:   CMD = framecrc -lavfi "$(SRC),atadenoise=$(ATADENOISE_THR):a=s:0s=1:1s=1:2s=1,scale" -pix_fmt $(FMT)
fate-filter-atadenoise-sigsl-%:  CMD = framecrc -lavfi "$(SRC),atadenoise=0a=0.05:0b=0.1:0s=1:a=s,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT BACKGROUNDKEY) += $(addprefix fate-filter-backgroundkey-, hard-yuva420p hard-yuva422p10le blend-yuva420p blend-yuva444p16le)
fate-filter-backgroundkey-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-backgroundkey-%: SRC = $(call FATE_TSRC2_T,$(call FATE_NE,$(FMT)))
fate-filter-backgroundkey-hard-%:  CMD = framecrc -lavfi "$(SRC),backgroundkey=threshold=0.005:similarity=0.05,scale" -pix_fmt $(FMT)
fate-filter-backgroundkey-blend-%: CMD = framecrc -lavfi "$(SRC),backgroundkey=threshold=0.005:similarity=0.05:blend=0.1,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT BILATERAL) += fate-filter-bilateral-yuv420p
fate-filter-bilateral-yuv420p: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p),bilateral=sigmaS=3:sigmaR=0.2:planes=15,scale" -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CHROMAKEY) += $(addprefix fate-filter-chromakey-, blend-yuva420p blend-yuva444p10le hard-yuva422p10le hard-yuva444p16le)
fate-filter-chromakey-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-chromakey-%: SRC = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)))
fate-filter-chromakey-blend-%: CMD = framecrc -lavfi "$(SRC),chromakey=color=0x00ff00:similarity=0.2:blend=0.05,scale" -pix_fmt $(FMT)
fate-filter-chromakey-hard-%:  CMD = framecrc -lavfi "$(SRC),chromakey=color=0x00ff00:similarity=0.4,scale" -pix_fmt $(FMT)
# flipping the picture has to flip the result, also at the edges and with slice threads
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT HFLIP VFLIP CHROMAKEY EXTRACTPLANES BLEND) += fate-filter-chromakey-flip
fate-filter-chromakey-flip: KEY = chromakey=color=0x00ff00:similarity=0.2:blend=0.3
fate-filter-chromakey-flip: CMD = framecrc -filter_complex_threads 3 -lavfi "nullsrc=s=32x32:r=5:d=0.4,format=yuva444p,geq=lum=0:cb=mod(37*X+91*Y+50*N\,256):cr=mod(53*X+29*Y\,256):a=0,split[a][b];[a]$(KEY),extractplanes=a[c];[b]hflip,vflip,$(KEY),hflip,vflip,extractplanes=a[d];[c][d]blend=all_expr=255*gt(abs(A-B)\,1)"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CHROMAHOLD) += $(addprefix fate-filter-chromahold-, hard-yuv444p hard-yuv444p16le blend-yuva420p yuv-yuv422p12le)
fate-filter-chromahold-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-chromahold-%: SRC = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)))
fate-filter-chromahold-hard-%:  CMD = framecrc -lavfi "$(SRC),chromahold=color=0x00ff00:similarity=0.4,scale" -pix_fmt $(FMT)
fate-filter-chromahold-blend-%: CMD = framecrc -lavfi "$(SRC),chromahold=color=0x00ff00:similarity=0.4:blend=0.2,scale" -pix_fmt $(FMT)
fate-filter-chromahold-yuv-%:   CMD = framecrc -lavfi "$(SRC),chromahold=color=0x80c050:similarity=0.4:yuv=1,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CHROMANR) += $(addprefix fate-filter-chromanr-, \
    thr-yuv444p thre-yuv420p thr-yuv420p16le thre-yuv444p16le std-yuv422p10le stde-yuva420p stde-yuv420p16le)
fate-filter-chromanr-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-chromanr-%: SRC = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)))
fate-filter-chromanr-thr-%:  CMD = framecrc -lavfi "$(SRC),chromanr=thres=60:threy=20:threu=20:threv=20:sizew=3:sizeh=3,scale" -pix_fmt $(FMT)
fate-filter-chromanr-thre-%: CMD = framecrc -lavfi "$(SRC),chromanr=thres=50:threy=20:threu=20:threv=30:sizew=3:sizeh=3:distance=1,scale" -pix_fmt $(FMT)
fate-filter-chromanr-std-%:  CMD = framecrc -lavfi "$(SRC),chromanr=thres=40:stepw=2:steph=2,scale" -pix_fmt $(FMT)
fate-filter-chromanr-stde-%: CMD = framecrc -lavfi "$(SRC),chromanr=thres=40:stepw=2:steph=2:distance=1,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT BITPLANENOISE) += $(addprefix fate-filter-bitplanenoise-, gbrp yuv420p10le)
fate-filter-bitplanenoise-%: FMT = $(call FATE_TARGET_WORD,4)
fate-filter-bitplanenoise-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT))),bitplanenoise=bitplane=3:filter=1,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT BM3D) += fate-filter-bm3d-fast-yuva420p
fate-filter-bm3d-fast-yuva420p: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuva420p,32x32),bm3d=sigma=10:block=8:bstep=8,scale" -pix_fmt yuva420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CIESCOPE) += $(addprefix fate-filter-ciescope-, luv-rgb24 ucs-rgba64 xyy-rgba xyy-rgb48)
fate-filter-ciescope-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_TARGET_WORD,5)),ciescope=fill=0:s=256:$(OPTS),scale" -pix_fmt rgba64le
fate-filter-ciescope-luv-rgb24:  OPTS = cie=luv:system=smpte:gamuts=uhdtv:showwhite=1
fate-filter-ciescope-ucs-rgba64: OPTS = cie=ucs:system=ebu:gamuts=hdtv
fate-filter-ciescope-xyy-rgba fate-filter-ciescope-xyy-rgb48: OPTS = system=widergb:gamuts=cie1931+apple

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT COLORBALANCE) += fate-filter-colorbalance-gbrap10le
fate-filter-colorbalance-gbrap10le: CMD = framecrc -lavfi "$(call FATE_TSRC2,gbrap10),colorbalance=rs=.3:gs=-.2:bs=.1:rm=-.3:gm=.2:bm=.4:rh=.2:gh=-.3:bh=.1:pl=1,scale" -pix_fmt gbrap10le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT COLORCHANNELMIXER) += $(addprefix fate-filter-colorchannelmixer-, gbrap gbrap10le rgb48le)
fate-filter-colorchannelmixer-%: FMT = $(call FATE_TARGET_WORD,4)
fate-filter-colorchannelmixer-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT))),colorchannelmixer=rr=.8:rg=.3:rb=-.1:gr=.2:gg=.7:gb=.1:br=-.2:bg=.3:bb=.9$(ALPHA),scale" -pix_fmt $(FMT)
fate-filter-colorchannelmixer-gbrap: ALPHA = :ar=.1:ag=.1:ab=.1:aa=.9

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT COLORCORRECT) += $(addprefix fate-filter-colorcorrect-median-, yuv420p yuv444p10le)
fate-filter-colorcorrect-median-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-colorcorrect-median-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT))),colorcorrect=analyze=median,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT COLORIZE) += $(addprefix fate-filter-colorize-, yuv420p yuv420p9le)
fate-filter-colorize-%: FMT = $(call FATE_TARGET_WORD,4)
fate-filter-colorize-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT))),colorize=hue=200:saturation=.7:lightness=.4:mix=.6,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT COLORMATRIX) += $(addprefix fate-filter-colormatrix-, yuv422p yuv444p uyvy422)
fate-filter-colormatrix-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_TARGET_WORD,4)),colormatrix=$(OPTS)"
fate-filter-colormatrix-yuv422p: OPTS = smpte170m:bt2020
fate-filter-colormatrix-yuv444p fate-filter-colormatrix-uyvy422: OPTS = bt709:fcc

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT COLORSPACE) += $(addprefix fate-filter-colorspace-, iprimaries range yuv444p10le)
fate-filter-colorspace-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p),colorspace=$(OPTS),scale" -pix_fmt $(or $(FMT),yuv420p)
fate-filter-colorspace-iprimaries: OPTS = all=bt709:iall=bt709:iprimaries=film
fate-filter-colorspace-range:      OPTS = range=pc:all=bt709:iall=bt709
fate-filter-colorspace-yuv444p10le: OPTS = format=yuv444p10:all=bt709:iall=bt601-6-625
fate-filter-colorspace-yuv444p10le: FMT = yuv444p10le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT NEGATE XCORRELATE) += fate-filter-xcorrelate-yuv420p
# negate only the first secondary frame so the two differ
fate-filter-xcorrelate-yuv420p: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p)[a];$(call FATE_TSRC2,yuv420p,8x8),negate=enable=not(n)[b];[a][b]xcorrelate"

FATE_CURVES_PRESETS = color_negative darker
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CURVES) += $(addprefix fate-filter-curves-preset-, $(FATE_CURVES_PRESETS))
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CURVES, FILE_PROTOCOL) += fate-filter-curves-natural-gbrp9le fate-filter-curves-pchip-rgb48le
fate-filter-curves-preset-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,gbrp),curves=preset=$(call FATE_TARGET_WORD,5),scale"
fate-filter-curves-natural-gbrp9le: tests/data/filtergraphs/curves-natural
fate-filter-curves-natural-gbrp9le: CMD = framecrc -/lavfi $(TARGET_PATH)/tests/data/filtergraphs/curves-natural -pix_fmt gbrp9le
fate-filter-curves-pchip-rgb48le: tests/data/filtergraphs/curves-pchip
fate-filter-curves-pchip-rgb48le: CMD = framecrc -/lavfi $(TARGET_PATH)/tests/data/filtergraphs/curves-pchip -pix_fmt rgb48le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT DBLUR) += fate-filter-dblur-yuv420p10le
fate-filter-dblur-yuv420p10le: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p10),dblur=angle=30:radius=3,scale" -pix_fmt yuv420p10le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT DEBAND) += $(addprefix fate-filter-deband-coupled-, yuv444p16le gbrap)
fate-filter-deband-coupled-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-deband-coupled-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT))),deband=1thr=0.2:2thr=0.2:3thr=0.2:coupling=1:range=-6:d=-1,scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT DEBLOCK) += fate-filter-deblock-strong-yuv444p16le fate-filter-deblock-weak-yuv420p
fate-filter-deblock-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-deblock-%: CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT))),deblock=filter=$(call FATE_TARGET_WORD,4):alpha=0.3:beta=0.2:gamma=0.2$(if $(filter strong,$(call FATE_TARGET_WORD,4)),:delta=0.2),scale" -pix_fmt $(FMT)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 TESTSRC SCALE FORMAT DECIMATE) += fate-filter-decimate-ppsrc
fate-filter-decimate-ppsrc: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,0.3,30)[a];testsrc=s=64x48:r=30:d=0.3,scale=flags=accurate_rnd+bitexact,format=yuv420p[b];[a][b]decimate=cycle=3:ppsrc=1"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT NEGATE DEDOT) += fate-filter-dedot
# chroma that alternates between frames is what the rainbows mode removes
fate-filter-dedot: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,1.2),negate=components=u+v:enable=mod(n\,2),dedot=lt=0.3:ct=0.3"

FATE_DEFLICKER = $(addprefix fate-filter-deflicker-, am-yuv420p gm-yuv420p hm-yuv420p qm-yuv420p cm-yuv420p pm-yuv420p pm-yuv444p16le)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT NEGATE DEFLICKER) += $(FATE_DEFLICKER)
$(FATE_DEFLICKER): FMT = $(call FATE_TARGET_WORD,5)
$(FATE_DEFLICKER): CMD = framecrc -lavfi "$(call FATE_TSRC2,$(call FATE_NE,$(FMT)),,1.2),negate=components=y:enable=not(mod(n\,3)),deflicker=s=4:m=$(call FATE_TARGET_WORD,4),scale" -frames:v 5 -pix_fmt $(FMT)

# the metadata of a black first frame
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER NULLSRC_FILTER FORMAT_FILTER GEQ_FILTER DEFLICKER_FILTER) += fate-filter-deflicker-black
fate-filter-deflicker-black: CMD = probe -of compact=p=0 -show_entries frame=pts:frame_tags -read_intervals "%+\#1" -f lavfi "nullsrc=s=16x16:r=5:d=1,format=yuv420p,geq=lum=if(eq(N\,0)\,0\,16):cb=128:cr=128,deflicker=s=4:m=pm"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT NEGATE DEFLICKER) += fate-filter-deflicker-short-median
# three frames in a window of seven
fate-filter-deflicker-short-median: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,0.6),negate=components=y:enable=eq(n\,1),deflicker=s=7:m=median"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT NEGATE DEFLICKER) += fate-filter-deflicker-median
fate-filter-deflicker-median: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,2),negate=components=y:enable=not(mod(n\,3)),deflicker=s=5:m=median" -frames:v 5

# a full window of luma 16, where 16^32 overflows a float
FATE_DEFLICKER_OVERFLOW = $(addprefix fate-filter-deflicker-overflow-, gm pm)
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ DEFLICKER) += $(FATE_DEFLICKER_OVERFLOW)
$(FATE_DEFLICKER_OVERFLOW): CMD = framecrc -lavfi "nullsrc=s=16x16:r=5:d=6.6,format=yuv420p,geq=lum=16:cb=128:cr=128,deflicker=s=32:m=$(call FATE_TARGET_WORD,5)" -frames:v 1
$(FATE_DEFLICKER_OVERFLOW): REF = $(SRC_PATH)/tests/ref/fate/filter-deflicker-overflow

# a black frame in the window, and powers of 1/255 that underflow a double
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ DEFLICKER) += fate-filter-deflicker-zero-gm fate-filter-deflicker-underflow-pm
fate-filter-deflicker-zero-gm: CMD = framecrc -lavfi "nullsrc=s=16x16:r=5:d=1,format=yuv420p,geq=lum=if(eq(N\,1)\,0\,16):cb=128:cr=128,deflicker=s=4:m=gm" -frames:v 1
fate-filter-deflicker-underflow-pm: CMD = framecrc -lavfi "nullsrc=s=16x16:r=25:d=6,format=yuv420p,geq=lum=if(eq(N\,0)\,255\,1):cb=128:cr=128,deflicker=s=129:m=pm" -frames:v 1

# three frames of luma 64 in a window of 21
FATE_DEFLICKER_SHORT = $(addprefix fate-filter-deflicker-short-, am gm hm qm cm pm)
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ DEFLICKER) += $(FATE_DEFLICKER_SHORT)
$(FATE_DEFLICKER_SHORT): CMD = framecrc -lavfi "nullsrc=s=16x16:r=5:d=0.6,format=yuv420p,geq=lum=64:cb=128:cr=128,deflicker=s=21:m=$(call FATE_TARGET_WORD,5)"
$(FATE_DEFLICKER_SHORT): REF = $(SRC_PATH)/tests/ref/fate/filter-deflicker-short

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SETPTS DEJUDDER) += fate-filter-dejudder
fate-filter-dejudder: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,1,12),setpts=N+floor(N/4),dejudder"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT DESPILL) += fate-filter-despill-green-rgba
fate-filter-despill-green-rgba: CMD = framecrc -lavfi "$(call FATE_TSRC2,rgba),despill=mix=0.3:expand=0.2:red=1:green=-0.5:blue=0.5:brightness=0.1,scale"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT DRAWBOX) += fate-filter-drawbox-replace
fate-filter-drawbox-replace: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuva420p),drawbox=x=8:y=6:w=30:h=20:color=0x2080c040:t=fill:replace=1"

# a rejected x leaves drawbox as it was, and the later w command applies
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SENDCMD DRAWBOX, FILE_PROTOCOL) += fate-filter-drawbox-commands
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SPLIT TRIM SETPTS DRAWBOX CONCAT) += fate-filter-drawbox-commands-static
fate-filter-drawbox-commands: tests/data/filtergraphs/drawbox-commands
fate-filter-drawbox-commands: CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/drawbox-commands
fate-filter-drawbox-commands-static: CMD = framecrc -lavfi "testsrc2=s=48x32:r=5:d=1,format=yuv420p,split[a][b];[a]trim=end_frame=2,drawbox=w=8:h=8:t=fill:c=red[c];[b]trim=start_frame=2,setpts=PTS-STARTPTS,drawbox=w=16:h=8:t=fill:c=red[d];[c][d]concat"
fate-filter-drawbox-commands-static: REF = $(SRC_PATH)/tests/ref/fate/filter-drawbox-commands

# rejected colours on packed RGB, which uses rgba_color directly, leave the
# colours of drawbox and drawgrid as they were
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SENDCMD DRAWBOX DRAWGRID, FILE_PROTOCOL) += fate-filter-drawbox-commands-rgb
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT DRAWBOX DRAWGRID) += fate-filter-drawbox-commands-rgb-static
fate-filter-drawbox-commands-rgb: tests/data/filtergraphs/drawbox-commands-rgb
fate-filter-drawbox-commands-rgb: CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/drawbox-commands-rgb
fate-filter-drawbox-commands-rgb-static: CMD = framecrc -lavfi "testsrc2=s=48x32:r=5:d=1,format=rgb24,drawbox=24:16:8:8:red:t=fill,drawgrid=w=16:h=16:t=1:c=green"
fate-filter-drawbox-commands-rgb-static: REF = $(SRC_PATH)/tests/ref/fate/filter-drawbox-commands-rgb

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT DRAWGRID) += $(addprefix fate-filter-drawgrid-, invert-bgr24 replace-rgba expr)
fate-filter-drawgrid-invert-bgr24: CMD = framecrc -lavfi "$(call FATE_TSRC2,bgr24),drawgrid=w=16:h=12:t=2:c=invert"
fate-filter-drawgrid-replace-rgba: CMD = framecrc -lavfi "$(call FATE_TSRC2,rgba),drawgrid=w=16:h=12:t=2:c=0x2080c040:replace=1"
fate-filter-drawgrid-expr: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p),drawgrid=w=iw/4:h=ih/4:t=max(1\,ih/24):x=-iw/8:y=-ih/8:c=green"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT ESTDIF) += fate-filter-estdif-parity-bff fate-filter-estdif-frame-yuv444p10le
fate-filter-estdif-parity-bff: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p),estdif=parity=bff"
fate-filter-estdif-frame-yuv444p10le: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv444p10),estdif=mode=frame,scale" -pix_fmt yuv444p10le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT EQ) += fate-filter-eq
fate-filter-eq: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuva420p),eq=contrast=1.3:brightness=0.1:saturation=1.5:gamma=1.4"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT EXPOSURE) += fate-filter-exposure
fate-filter-exposure: CMD = framecrc -lavfi "$(call FATE_TSRC2,gbrpf32),exposure=exposure=1:black=-0.05,scale=flags=accurate_rnd+bitexact,format=gbrp"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT EXTRACTPLANES) += fate-filter-extractplanes-gb-rgba64le
fate-filter-extractplanes-gb-rgba64le: CMD = framecrc -lavfi "$(call FATE_TSRC2,rgba64le),extractplanes=g+b"

# the second plane continues after the first one is closed
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT EXTRACTPLANES TRIM) += fate-filter-extractplanes-eof
fate-filter-extractplanes-eof: CMD = framecrc -filter_complex "testsrc2=s=64x48:r=5:d=1,format=yuv420p,extractplanes=y+u[y][u];[y]trim=end_frame=1[y1]" -map "[y1]" -map "[u]"

ENTROPY_METADATA_DEPS = FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER NULLSRC_FILTER \
                        FORMAT_FILTER GEQ_FILTER ENTROPY_FILTER
FATE_FILTER_FFPROBE-$(call ALLYES, $(ENTROPY_METADATA_DEPS)) += fate-filter-metadata-entropy
# power-of-two probabilities keep the sums exact. V keeps its normal entropy
# in frame 1 while its diff entropy rises
fate-filter-metadata-entropy: CMD = $(FILTER_METADATA_COMMAND) "nullsrc=s=8x8:r=5:d=0.4,format=yuv420p,geq=lum=16+32*mod(X\,2):cb=64+if(lt(X\,2)\,0\,X-1)*2:cr=128+X*(N+1),entropy,entropy=mode=diff"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT FADE) += $(addprefix fate-filter-fade-, color-rgb24 time-yuv420p in-yuv444p10le alpha-yuva420p alpha-yuva444p10le)
fate-filter-fade-color-rgb24: CMD = framecrc -lavfi "$(call FATE_TSRC2,rgb24,,1),fade=in:1:3:color=0xc08040"
fate-filter-fade-time-yuv420p: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,1),fade=st=0.2:d=0.4"
fate-filter-fade-in-yuv444p10le: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv444p10,,1),fade=in:1:3,scale" -pix_fmt yuv444p10le
fate-filter-fade-alpha-yuva420p: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuva420p,,1),fade=in:1:3:alpha=1"
fate-filter-fade-alpha-yuva444p10le: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuva444p10,,1),fade=in:1:3:alpha=1,scale" -pix_fmt yuva444p10le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT FFTDNOIZ) += fate-filter-fftdnoiz fate-filter-fftdnoiz-slice fate-filter-fftdnoiz-planes
fate-filter-fftdnoiz:       CMD = framecrc -filter_complex_threads 1 -lavfi "$(call FATE_TSRC2,yuv420p),fftdnoiz=sigma=20"
fate-filter-fftdnoiz-slice: CMD = framecrc -filter_complex_threads 3 -lavfi "$(call FATE_TSRC2,yuv420p),fftdnoiz=sigma=20"
fate-filter-fftdnoiz-slice: REF = $(SRC_PATH)/tests/ref/fate/filter-fftdnoiz
fate-filter-fftdnoiz-planes: CMD = framecrc -filter_complex_threads 1 -lavfi "$(call FATE_TSRC2,yuv420p),fftdnoiz=sigma=20:planes=2"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT FFTDNOIZ) += fate-filter-fftdnoiz-temporal
fate-filter-fftdnoiz-temporal: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,0.6),fftdnoiz=sigma=20:prev=1:next=1:overlap=0.7:block=16"

# one neighbour, the 2-point transform has SIMD that needs aligned buffers
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT FFTDNOIZ) += fate-filter-fftdnoiz-prev
fate-filter-fftdnoiz-prev: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,0.6),fftdnoiz=sigma=20:prev=1"

# EOF before any frame, no output expected
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SELECT FFTDNOIZ) += fate-filter-fftdnoiz-empty
fate-filter-fftdnoiz-empty: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p),select=0,fftdnoiz=next=1"

# frames 2 and 4 are denoised, the others pass through unchanged
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT FFTDNOIZ) += fate-filter-fftdnoiz-enable
fate-filter-fftdnoiz-enable: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,1),fftdnoiz=sigma=20:next=1:enable=eq(n\,2)+eq(n\,4)"

# ramps padded to [a,b,c,b] have no Nyquist term, so the output is
# gray10 120+144*X+48*Y+16*N, Y 26+4*N, U 36+4*X, V 94+12*X+4*Y
FFTFILT_WEIGHT = if(eq(X+Y\,0)\,0.5\,if(eq(Y\,0)\,0.75\,0.25))
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE FFTFILT) += fate-filter-fftfilt-gray10le
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ FFTFILT) += fate-filter-fftfilt-yuv420p
fate-filter-fftfilt-gray10le: CMD = framecrc -lavfi "nullsrc=s=3x3:r=5:d=0.4,format=gray10,geq=lum=200+192*X+192*Y+32*N,fftfilt=dc_Y=5:weight_Y=$(FFTFILT_WEIGHT),scale" -pix_fmt gray10le
fate-filter-fftfilt-yuv420p: CMD = framecrc -lavfi "nullsrc=s=6x6:r=5:d=0.4,format=yuv420p,geq=lum=32+8*N:cb=64+16*X:cr=128+16*X+16*Y,fftfilt=dc_Y=10:dc_U=20:dc_V=30:weight_Y=0.5:weight_U=0.25:weight_V=$(FFTFILT_WEIGHT)"

# Y alternates by column and U by row, halving only the Nyquist weight gives
# Y 176/80 and U 168/88, and weight 1 keeps the V checkerboard at 192/64
FFTFILT_NYQUIST = fftfilt=weight_Y=if(eq(X\,1)\,0.5\,1):weight_U=if(eq(Y\,1)\,0.5\,1):weight_V=1
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ FFTFILT) += fate-filter-fftfilt-nyquist-yuv444p
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE FFTFILT) += fate-filter-fftfilt-nyquist-yuv444p10le
fate-filter-fftfilt-nyquist-yuv444p: CMD = framecrc -lavfi "nullsrc=s=64x47:r=5:d=0.2,format=yuv444p,geq=lum=192-128*mod(X\,2):cb=192-128*mod(Y\,2):cr=192-128*mod(X+Y\,2),$(FFTFILT_NYQUIST)"
fate-filter-fftfilt-nyquist-yuv444p10le: CMD = framecrc -lavfi "nullsrc=s=64x47:r=5:d=0.2,format=yuv444p10,geq=lum=768-512*mod(X\,2):cb=768-512*mod(Y\,2):cr=768-512*mod(X+Y\,2),$(FFTFILT_NYQUIST),scale" -pix_fmt yuv444p10le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT TELECINE FIELDMATCH) += fate-filter-fieldmatch-band-bff fate-filter-fieldmatch-pcn-bottom
fate-filter-fieldmatch-band-bff: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,1),telecine,fieldmatch=mchroma=0:y0=10:y1=30:order=bff"
fate-filter-fieldmatch-pcn-bottom: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,0.6),telecine,fieldmatch=field=bottom:mode=pcn"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT TELECINE SPLIT NEGATE FIELDMATCH) += fate-filter-fieldmatch-ppsrc
fate-filter-fieldmatch-ppsrc: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,,1),telecine,split[a][b];[a]negate=enable=lt(n\,2)[m];[m][b]fieldmatch=ppsrc=1:mode=pcn_ub" -frames:v 4

FATE_FLOODFILL_YUV = $(addprefix fate-filter-floodfill-, yuv444p yuv444p10le yuva444p yuva444p10le)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT FLOODFILL) += fate-filter-floodfill-gray fate-filter-floodfill-gray10le
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE FLOODFILL) += $(FATE_FLOODFILL_YUV)
fate-filter-floodfill-%: FMT = $(call FATE_TARGET_WORD,4)
fate-filter-floodfill-%: FLOODFILL_SRC = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)))
# each border around the seed differs in one component only, by 256 in
# 10-bit to catch comparisons of the low 8 bits
$(FATE_FLOODFILL_YUV): FLOODFILL_SRC = nullsrc=s=64x48:r=5:d=0.4,format=$(call FATE_NE,$(FMT)),geq=lum=64+N+$(FLOODFILL_STEP)*eq(Y\,8):cb=100+$(FLOODFILL_STEP)*eq(Y\,39):cr=180+$(FLOODFILL_STEP)*eq(X\,12)$(FLOODFILL_ALPHA)
fate-filter-floodfill-yuv444p fate-filter-floodfill-yuva444p: FLOODFILL_STEP = 32
fate-filter-floodfill-yuv444p10le fate-filter-floodfill-yuva444p10le: FLOODFILL_STEP = 256
fate-filter-floodfill-yuva444p fate-filter-floodfill-yuva444p10le: FLOODFILL_ALPHA = :a=192+$(FLOODFILL_STEP)*eq(X\,51)
fate-filter-floodfill-%: CMD = framecrc -lavfi "$(FLOODFILL_SRC),floodfill=$(FLOODFILL_ARGS),scale" -pix_fmt $(FMT)
fate-filter-floodfill-gray: FLOODFILL_ARGS = x=2:y=2:s0=-1:d0=200
fate-filter-floodfill-gray10le: FLOODFILL_ARGS = x=2:y=2:s0=-1:d0=700
fate-filter-floodfill-yuv444p: FLOODFILL_ARGS = x=36:y=32:s0=-1:s1=-1:s2=-1:d0=200:d1=64:d2=128
fate-filter-floodfill-yuv444p10le: FLOODFILL_ARGS = x=36:y=32:s0=-1:s1=-1:s2=-1:d0=700:d1=64:d2=128
fate-filter-floodfill-yuva444p: FLOODFILL_ARGS = x=36:y=32:s0=-1:s1=-1:s2=-1:s3=-1:d0=200:d1=64:d2=128:d3=32
fate-filter-floodfill-yuva444p10le: FLOODFILL_ARGS = x=36:y=32:s0=-1:s1=-1:s2=-1:s3=-1:d0=700:d1=64:d2=128:d3=32

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT FRAMEPACK) += fate-filter-framepack-columns-yuv420p16le
fate-filter-framepack-columns-yuv420p16le: LEFT  = $(call FATE_TSRC2,yuv420p16)
fate-filter-framepack-columns-yuv420p16le: RIGHT = $(call FATE_TSRC2,yuv420p16,32x24),scale=64:48:flags=neighbor+bitexact
fate-filter-framepack-columns-yuv420p16le: CMD = framecrc -lavfi "$(LEFT)[a];$(RIGHT)[b];[a][b]framepack=columns,scale" -pix_fmt yuv420p16le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT GBLUR) += fate-filter-gblur-horizontal-gbrap16le fate-filter-gblur-anisotropic-yuv420p
fate-filter-gblur-horizontal-gbrap16le: CMD = framecrc -lavfi "$(call FATE_TSRC2,gbrap16,64x32),gblur=sigma=1:sigmaV=0:planes=1,scale" -pix_fmt gbrap16le
fate-filter-gblur-anisotropic-yuv420p:   CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,64x32),gblur=sigma=2:sigmaV=1:planes=1"

# more slice threads than chroma rows
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT GBLUR) += fate-filter-gblur-threads
fate-filter-gblur-threads: CMD = framecrc -filter_complex_threads 5 -lavfi "$(call FATE_TSRC2,yuv420p,96x8),gblur=sigma=2"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT GEQ) += $(addprefix fate-filter-geq-, bilinear-gbrap16le nearest-yuv420p)
FATE_GEQ_MEAN = (psum(X+1\,Y+1)-psum(X-2\,Y+1)-psum(X+1\,Y-2)+psum(X-2\,Y-2))/9
fate-filter-geq-bilinear-gbrap16le: SRC = testsrc2=s=64x48:r=5:d=0.4:alpha=128,format=gbrap16le,scale,format=gbrap16
fate-filter-geq-bilinear-gbrap16le: CMD = framecrc -lavfi "$(SRC),geq=r=$(FATE_GEQ_MEAN):g=p(X+0.5\,Y):a=p(W-1-X\,Y),scale" -pix_fmt gbrap16le
fate-filter-geq-nearest-yuv420p: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p),geq=lum=$(FATE_GEQ_MEAN):cb=p(X+0.5\,Y):i=nearest"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT HISTOGRAM) += fate-filter-histogram-coloronwhite-gbrap12le
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT THISTOGRAM) += fate-filter-thistogram-picture-yuv420p10le
fate-filter-histogram-coloronwhite-gbrap12le: CMD = framecrc -lavfi "$(call FATE_TSRC2,gbrap12),histogram=colors_mode=coloronwhite:level_height=50:components=1,format=gbrap12,scale" -pix_fmt gbrap12le
fate-filter-thistogram-picture-yuv420p10le: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p10),thistogram=width=2:slide=picture:envelope=1:components=1,format=yuva444p10,scale" -pix_fmt yuva444p10le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT HQDN3D) += fate-filter-hqdn3d-yuv422p12le
fate-filter-hqdn3d-yuv422p12le: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv422p12),hqdn3d=6:4:8:6,scale" -pix_fmt yuv422p12le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT HUE) += fate-filter-hue-clip-yuva420p10le
fate-filter-hue-clip-yuva420p10le: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuva420p10),hue=H=PI/2:b=9+2*n:s=9+2*n,scale" -pix_fmt yuva420p10le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT HUESATURATION) += $(addprefix fate-filter-huesaturation-, lightness-rgba64le selected-rgb24)
fate-filter-huesaturation-lightness-rgba64le: CMD = framecrc -lavfi "$(call FATE_TSRC2,rgba64),huesaturation=hue=30:colors=r+y+g:lightness=1:saturation=0.25,scale" -pix_fmt rgba64le
fate-filter-huesaturation-selected-rgb24: CMD = framecrc -lavfi "$(call FATE_TSRC2,rgb24),huesaturation=hue=30:colors=c+b+m:saturation=0.25"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT HYSTERESIS HFLIP) += fate-filter-hysteresis-planes
fate-filter-hysteresis-planes: SRC = $(call FATE_TSRC2,yuv420p)
fate-filter-hysteresis-planes: CMD = framecrc -lavfi "$(SRC)[a];$(SRC),hflip[b];[a][b]hysteresis=threshold=96:planes=1"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CROP LENSCORRECTION) += fate-filter-lenscorrection-nearest-yuv420p
fate-filter-lenscorrection-nearest-yuv420p: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p),crop=61:47:0:0:exact=1,lenscorrection=cx=0.375:cy=0.625:k1=0.25:k2=0.125:fc=red"

# full-range ramps tagged limited, so the selected planes come out clipped to the limited range
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SETPARAMS LIMITER) += fate-filter-limiter-auto-yuva444p
fate-filter-limiter-auto-yuva444p: CMD = framecrc -lavfi "nullsrc=s=261x9:r=1:d=1,format=yuva444p,geq=lum=mod(X+29*Y\,256):cb=255-mod(X+13*Y\,256):cr=mod(3*X+7*Y\,256):a=mod(X+101*Y\,256),setparams=range=limited,limiter=min=auto:max=auto"

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SETPARAMS LIMITER SCALE) += fate-filter-limiter-auto-planes-yuv444p16le
fate-filter-limiter-auto-planes-yuv444p16le: CMD = framecrc -lavfi "nullsrc=s=261x9:r=1:d=1,format=yuv444p16,geq=lum=mod(257*X+1009*Y\,65536):cb=mod(263*X+4099*Y\,65536):cr=65535-mod(251*X+2003*Y\,65536),setparams=range=limited,limiter=min=auto:max=auto:planes=5,scale" -pix_fmt yuv444p16le

# red has every 8-bit code, green and blue are sub-ranges with other sums, so a swapped plane changes the crc
LUT3D_RAMP = nullsrc=s=256x1:r=1:d=1,format=gbrp,geq=r=X:g=floor(X/2):b=255-floor(X/4)

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE LUT1D) += fate-filter-lut1d-cosine-rgb24
fate-filter-lut1d-cosine-rgb24: CMD = framecrc -lavfi "$(LUT3D_RAMP),scale=flags=accurate_rnd+bitexact,format=rgb24,lut1d=interp=cosine"

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ LUT3D) += fate-filter-lut3d-nearest-gbrp
fate-filter-lut3d-nearest-gbrp: CMD = framecrc -lavfi "$(LUT3D_RAMP),lut3d=interp=nearest"

# a wrapper may start in another directory
LUT_DIR = $(if $(TARGET_EXEC),$(TARGET_PATH)/)tests/data/luts

# the same mapping in three formats, so the checksums are equal
# all tables in tests/luts are 0.002 too high, which keeps the results off the rounding steps
FATE_FILTER_LUT3D_FILE = $(addprefix fate-filter-lut3d-file-, cube dat m3d)
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ LUT3D) += $(FATE_FILTER_LUT3D_FILE)
$(FATE_FILTER_LUT3D_FILE): fate-filter-lut3d-file-%: tests/data/luts/gbr.%
$(FATE_FILTER_LUT3D_FILE): CMD = framecrc -lavfi "$(LUT3D_RAMP),lut3d=$(LUT_DIR)/gbr.$(@:fate-filter-lut3d-file-%=%)"

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ LUT3D) += fate-filter-lut3d-prelut
fate-filter-lut3d-prelut: tests/data/luts/prelut.csp
fate-filter-lut3d-prelut: CMD = framecrc -lavfi "$(LUT3D_RAMP),lut3d=$(LUT_DIR)/prelut.csp"

# six values per channel between the corners of a 2x2x2 table
FATE_FILTER_LUT3D_INTERP = $(addprefix fate-filter-lut3d-, trilinear tetrahedral pyramid prism)
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ LUT3D) += $(FATE_FILTER_LUT3D_INTERP)
$(FATE_FILTER_LUT3D_INTERP): tests/data/luts/corners.cube
$(FATE_FILTER_LUT3D_INTERP): CMD = framecrc -lavfi "nullsrc=s=36x6:r=1:d=1,format=gbrp,geq=r=51*mod(X\,6):g=51*floor(X/6):b=51*Y,lut3d=$(LUT_DIR)/corners.cube:interp=$(@:fate-filter-lut3d-%=%)"

# the channels have different sums, so swapping two of them changes the crc
# 0+ turns a -0 from mod() into 0
LUT_RAMP = nullsrc=s=8x32:r=1:d=1,format=$(1),geq=r=$(2)*(X+8*Y):g=$(2)*(0+mod(3*(X+8*Y)\,200)):b=$(2)*(56+mod(5*(X+8*Y)\,200)):a=$(2)*(0+mod(7*(X+8*Y)\,240))
# fps keeps a reference, so the filter after it has to copy the frame
FATE_FILTER_LUT3D_FORMAT = $(addprefix fate-filter-lut3d-, gbrap10le gbrp14le gbrap16le gbrapf32le argb)
FATE_FILTER_LUT_FORMAT-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ FPS SCALE LUT3D) += $(FATE_FILTER_LUT3D_FORMAT)
FATE_FILTER_LUT_FORMAT-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ FPS SCALE LUT1D) += $(addprefix fate-filter-lut1d-, gbrap12le gbrapf32le)
FATE_FILTER-yes += $(FATE_FILTER_LUT_FORMAT-yes)
$(FATE_FILTER_LUT3D_FORMAT): tests/data/luts/gbr.cube
fate-filter-lut3d-gbrap10le: CMD = framecrc -lavfi "$(call LUT_RAMP,gbrap10,4),fps=2,lut3d=$(LUT_DIR)/gbr.cube,scale" -pix_fmt gbrap10le
fate-filter-lut3d-gbrp14le: CMD = framecrc -lavfi "$(call LUT_RAMP,gbrp14,64),fps=2,lut3d=$(LUT_DIR)/gbr.cube,scale" -pix_fmt gbrp14le
fate-filter-lut3d-gbrap16le: CMD = framecrc -lavfi "$(call LUT_RAMP,gbrap16,257),fps=2,lut3d=$(LUT_DIR)/gbr.cube,scale" -pix_fmt gbrap16le
# the last bits depend on FMA, so round to 8 bits
fate-filter-lut3d-gbrapf32le: CMD = framecrc -lavfi "$(call LUT_RAMP,gbrapf32,1/255),fps=2,lut3d=$(LUT_DIR)/gbr.cube,geq=r=floor(255*r(X\,Y)):g=floor(255*g(X\,Y)):b=floor(255*b(X\,Y)):a=alpha(X\,Y),scale" -pix_fmt gbrapf32le
fate-filter-lut3d-argb: CMD = framecrc -lavfi "$(call LUT_RAMP,gbrap,1),scale,format=argb,fps=2,lut3d=$(LUT_DIR)/gbr.cube"
fate-filter-lut1d-gbrap12le: tests/data/luts/curves.cube
fate-filter-lut1d-gbrap12le: CMD = framecrc -lavfi "$(call LUT_RAMP,gbrap12,16),fps=2,lut1d=$(LUT_DIR)/curves.cube,scale" -pix_fmt gbrap12le
fate-filter-lut1d-gbrapf32le: CMD = framecrc -lavfi "$(call LUT_RAMP,gbrapf32,1/255),fps=2,lut1d=interp=nearest,scale" -pix_fmt gbrapf32le

FATE_FILTER_LUT1D_INTERP = $(addprefix fate-filter-lut1d-, cubic spline)
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ LUT1D) += $(FATE_FILTER_LUT1D_INTERP)
$(FATE_FILTER_LUT1D_INTERP): tests/data/luts/curves.cube
$(FATE_FILTER_LUT1D_INTERP): CMD = framecrc -lavfi "nullsrc=s=6x1:r=1:d=1,format=gbrp,geq=r=51*X:g=51*X:b=51*X,lut1d=$(LUT_DIR)/curves.cube:interp=$(@:fate-filter-lut1d-%=%)"

# the CLUT is a 4x4x4 negative and the codes are its entries, so the output is the negated input
HALDCLUT_IN = nullsrc=s=4x4:r=1:d=1,format=$(1),geq=r=$(STEP)*X:g=$(STEP)*gte(Y\,3):b=$(STEP)*gte(X+Y\,3)
HALDCLUT_NEGATE = nullsrc=s=8x8:r=1:d=1,format=$(1),geq=r=$(STEP)*(3-mod(X\,4)):g=$(STEP)*(3-floor(X/4)-2*mod(Y\,2)):b=$(STEP)*(3-floor(Y/2))
FATE_FILTER_HALDCLUT-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SCALE HALDCLUT) += $(addprefix fate-filter-haldclut-, gbrp gbrp16le gbrpf32le)
fate-filter-haldclut-gbrp fate-filter-haldclut-argb: STEP = 85
fate-filter-haldclut-gbrp16le: STEP = 21845
fate-filter-haldclut-gbrpf32le: STEP = 1/3
fate-filter-haldclut-%: FMT = $(@:fate-filter-haldclut-%=%)
fate-filter-haldclut-%: CMD = framecrc -lavfi "$(call HALDCLUT_IN,$(call FATE_NE,$(FMT)))[a];$(call HALDCLUT_NEGATE,$(call FATE_NE,$(FMT)))[b];[a][b]haldclut=interp=nearest,scale" -pix_fmt $(FMT)
# only the 8x8 square on the left of the CLUT counts
FATE_FILTER_HALDCLUT-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ PAD SCALE HALDCLUT) += fate-filter-haldclut-argb
fate-filter-haldclut-argb: CMD = framecrc -lavfi "$(call HALDCLUT_IN,gbrap):a=85*mod(Y\,2),scale,format=argb[a];$(call HALDCLUT_NEGATE,gbrap),pad=13:8:color=red,scale,format=argb[b];[a][b]haldclut=interp=nearest"
FATE_FILTER-yes += $(FATE_FILTER_HALDCLUT-yes)

FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER NULLSRC_FILTER FORMAT_FILTER HALDCLUT_FILTER) += fate-filter-haldclut-bad-size
fate-filter-haldclut-bad-size: CMP = grep
fate-filter-haldclut-bad-size: REF = Hald CLUT width does not match the level
fate-filter-haldclut-bad-size: CMD = probe -f lavfi "nullsrc=s=4x4:r=1:d=1,format=gbrp[a];nullsrc=s=9x9:r=1:d=1,format=gbrp[b];[a][b]haldclut"; test $$? -eq 1

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS DECIMATE) += fate-filter-decimate
fate-filter-decimate: CMD = framecrc -lavfi testsrc2=r=24:d=10,fps=60,decimate=5,decimate=4,decimate=3 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT FPS NEGATE DECIMATE) += fate-filter-decimate-ppsrc-fps
fate-filter-decimate-ppsrc-fps: CMD = framecrc -lavfi "testsrc2=s=160x120:r=10:d=0.3,format=yuv420p,fps=30[a];testsrc2=s=160x120:r=30:d=0.3,format=yuv420p,negate[b];[a][b]decimate=cycle=3:ppsrc=1"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE DECIMATE) += fate-filter-decimate-ppsrc-short
fate-filter-decimate-ppsrc-short: CMD = framecrc -lavfi "testsrc2=s=160x120:r=30:d=0.5,format=yuv420p[a];testsrc2=s=160x120:r=30:d=0.3,format=yuv420p,negate[b];[a][b]decimate=cycle=3:ppsrc=1"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT VIGNETTE) += fate-filter-vignette-backward-yuv444p fate-filter-vignette-backward-rgb24
fate-filter-vignette-backward-%: CMD = framecrc -lavfi testsrc2=s=64x64:r=1:d=1,format=$(@:fate-filter-vignette-backward-%=%),vignette=a=0:x0=0:y0=0:mode=backward -pix_fmt $(@:fate-filter-vignette-backward-%=%)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT FPS NEGATE FIELDMATCH) += fate-filter-fieldmatch-ppsrc-fps
fate-filter-fieldmatch-ppsrc-fps: CMD = framecrc -lavfi "testsrc2=s=160x120:r=10:d=0.3,format=yuv420p,fps=30[a];testsrc2=s=160x120:r=30:d=0.3,format=yuv420p,negate[b];[a][b]fieldmatch=ppsrc=1"

FATE_FIELDMATCH_PPSRC = fate-filter-fieldmatch-ppsrc-eof fate-filter-fieldmatch-ppsrc-short fate-filter-fieldmatch-ppsrc-single
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE FIELDMATCH) += $(FATE_FIELDMATCH_PPSRC)
$(FATE_FIELDMATCH_PPSRC): CMD = framecrc -lavfi "testsrc2=s=160x120:r=30:d=$(MAIN_DUR),format=yuv420p[a];testsrc2=s=160x120:r=30:d=$(CLEAN_DUR),format=yuv420p,negate[b];[a][b]fieldmatch=ppsrc=1"
fate-filter-fieldmatch-ppsrc-eof:    MAIN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-eof:    CLEAN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-eof:    REF = $(SRC_PATH)/tests/ref/fate/filter-fieldmatch-ppsrc-fps
fate-filter-fieldmatch-ppsrc-short:  MAIN_DUR = 0.2
fate-filter-fieldmatch-ppsrc-short:  CLEAN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-single: MAIN_DUR = 0.03
fate-filter-fieldmatch-ppsrc-single: CLEAN_DUR = 0.1

# thumbnail sends its only frame together with EOF
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT THUMBNAIL NEGATE FIELDMATCH) += fate-filter-fieldmatch-ppsrc-thumbnail
fate-filter-fieldmatch-ppsrc-thumbnail: CMD = framecrc -lavfi "testsrc2=s=160x120:r=30:d=0.03,format=yuv420p,thumbnail=9[a];testsrc2=s=160x120:r=30:d=0.03,format=yuv420p,negate[b];[a][b]fieldmatch=ppsrc=1"
fate-filter-fieldmatch-ppsrc-thumbnail: REF = $(SRC_PATH)/tests/ref/fate/filter-fieldmatch-ppsrc-single

# the output ends on the clean timeline, after its last frame, whatever the
# main time base, the clean durations or the clean frames left without a pair
FATE_FIELDMATCH_TB = fate-filter-fieldmatch-ppsrc-tb fate-filter-fieldmatch-ppsrc-tb-coarse fate-filter-fieldmatch-ppsrc-tb-eof
FATE_FIELDMATCH_TB_PTS = fate-filter-fieldmatch-ppsrc-tb-gap fate-filter-fieldmatch-ppsrc-tb-nopts \
                         fate-filter-fieldmatch-ppsrc-tb-eof-nopts fate-filter-fieldmatch-ppsrc-tb-eof-early \
                         fate-filter-fieldmatch-ppsrc-tb-eof-early-ms \
                         fate-filter-fieldmatch-ppsrc-tb-unknown-duration fate-filter-fieldmatch-ppsrc-tb-unknown-duration-ms \
                         fate-filter-fieldmatch-ppsrc-tb-nopts-last fate-filter-fieldmatch-ppsrc-tb-nopts-end
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SETTB NEGATE FIELDMATCH FPS) += $(FATE_FIELDMATCH_TB)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SETTB NEGATE SETPTS FIELDMATCH FPS) += $(FATE_FIELDMATCH_TB_PTS)
$(FATE_FIELDMATCH_TB) $(FATE_FIELDMATCH_TB_PTS): CMD = framecrc -lavfi "testsrc2=s=160x120:r=30:d=0.2,format=yuv420p,settb=$(MAIN_TB)[a];testsrc2=s=160x120:r=30:d=$(CLEAN_DUR),format=yuv420p,negate$(CLEAN_PTS)[b];[a][b]fieldmatch=ppsrc=1,fps=30"
$(FATE_FIELDMATCH_TB) $(FATE_FIELDMATCH_TB_PTS): REF = $(SRC_PATH)/tests/ref/fate/filter-fieldmatch-ppsrc-short
fate-filter-fieldmatch-ppsrc-tb:        MAIN_TB = 1/60
fate-filter-fieldmatch-ppsrc-tb:        CLEAN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-tb-coarse: MAIN_TB = 1/12
fate-filter-fieldmatch-ppsrc-tb-coarse: CLEAN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-tb-eof:    MAIN_TB = 1/12
fate-filter-fieldmatch-ppsrc-tb-eof:    CLEAN_DUR = 0.2
fate-filter-fieldmatch-ppsrc-tb-gap:    MAIN_TB = 1/12
fate-filter-fieldmatch-ppsrc-tb-gap:    CLEAN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-tb-gap:    CLEAN_PTS = ,setpts=PTS+gte(N\,6)
fate-filter-fieldmatch-ppsrc-tb-nopts:  MAIN_TB = 1/12
fate-filter-fieldmatch-ppsrc-tb-nopts:  CLEAN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-tb-nopts:  CLEAN_PTS = ,setpts=if(eq(N\,6)\,NAN\,PTS)
fate-filter-fieldmatch-ppsrc-tb-nopts-last: MAIN_TB = 1/12
fate-filter-fieldmatch-ppsrc-tb-nopts-last: CLEAN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-tb-nopts-last: CLEAN_PTS = ,setpts=strip_fps=1:expr=if(eq(N\,5)\,NAN\,PTS)
fate-filter-fieldmatch-ppsrc-tb-nopts-last: REF = $(SRC_PATH)/tests/ref/fate/filter-fieldmatch-ppsrc-tb-nopts-last
fate-filter-fieldmatch-ppsrc-tb-nopts-end: MAIN_TB = 1/60
fate-filter-fieldmatch-ppsrc-tb-nopts-end: CLEAN_DUR = 0.2
fate-filter-fieldmatch-ppsrc-tb-nopts-end: CLEAN_PTS = ,setpts=strip_fps=1:expr=if(gte(N\,5)\,NAN\,PTS)
fate-filter-fieldmatch-ppsrc-tb-nopts-end: REF = $(SRC_PATH)/tests/ref/fate/filter-fieldmatch-ppsrc-tb-nopts-last
fate-filter-fieldmatch-ppsrc-tb-eof-nopts: MAIN_TB = 1/12
fate-filter-fieldmatch-ppsrc-tb-eof-nopts: CLEAN_DUR = 0.2
fate-filter-fieldmatch-ppsrc-tb-eof-nopts: CLEAN_PTS = ,setpts=if(eq(N\,6)\,NAN\,PTS)
fate-filter-fieldmatch-ppsrc-tb-eof-early: MAIN_TB = 1/12
fate-filter-fieldmatch-ppsrc-tb-eof-early: CLEAN_DUR = 0.2
fate-filter-fieldmatch-ppsrc-tb-eof-early: CLEAN_PTS = ,setpts=strip_fps=1:expr=PTS-eq(N\,6)
fate-filter-fieldmatch-ppsrc-tb-eof-early-ms: MAIN_TB = 1/60
fate-filter-fieldmatch-ppsrc-tb-eof-early-ms: CLEAN_DUR = 0.2
fate-filter-fieldmatch-ppsrc-tb-eof-early-ms: CLEAN_PTS = ,settb=1/1000,setpts=strip_fps=1:expr=PTS-33*eq(N\,6)
fate-filter-fieldmatch-ppsrc-tb-unknown-duration: MAIN_TB = 1/12
fate-filter-fieldmatch-ppsrc-tb-unknown-duration: CLEAN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-tb-unknown-duration: CLEAN_PTS = ,setpts=strip_fps=1:expr=PTS-eq(N\,6)
fate-filter-fieldmatch-ppsrc-tb-unknown-duration-ms: MAIN_TB = 1/60
fate-filter-fieldmatch-ppsrc-tb-unknown-duration-ms: CLEAN_DUR = 0.3
fate-filter-fieldmatch-ppsrc-tb-unknown-duration-ms: CLEAN_PTS = ,settb=1/1000,setpts=strip_fps=1:expr=PTS-33*eq(N\,6)

# setpts halves the timestamps and the EOF but keeps the durations
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SETTB SETPTS SPLIT NEGATE FIELDMATCH FPS) += fate-filter-fieldmatch-ppsrc-tb-cutoff
fate-filter-fieldmatch-ppsrc-tb-cutoff: CMD = framecrc -lavfi "testsrc2=s=160x120:r=30:d=0.2,format=yuv420p,settb=1/60,setpts=PTS/2,split[a][b];[b]negate[c];[a][c]fieldmatch=ppsrc=1,fps=60"

# as above with three more clean frames, the first of them ends the last output frame
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SETTB SETPTS SPLIT TRIM NEGATE FIELDMATCH FPS) += fate-filter-fieldmatch-ppsrc-tb-cutoff-next
fate-filter-fieldmatch-ppsrc-tb-cutoff-next: CMD = framecrc -lavfi "testsrc2=s=160x120:r=30:d=0.3,format=yuv420p,settb=1/60,setpts=PTS/2,split[a][b];[a]trim=end_frame=6[m];[b]negate[c];[m][c]fieldmatch=ppsrc=1,fps=60"
fate-filter-fieldmatch-ppsrc-tb-cutoff-next: REF = $(SRC_PATH)/tests/ref/fate/filter-fieldmatch-ppsrc-tb-cutoff

# a full-scale negative sample every other 48 samples, for heights where the
# row of the previous sample does not fit into 16 bits (p2p) and where the
# centered line of a -32768 sample is one row longer than the height (cline)
FATE_FILTER-$(call FILTERFRAMECRC, AEVALSRC ARESAMPLE SHOWWAVES, LAVFI_INDEV WRAPPED_AVFRAME_DECODER) += fate-filter-showwaves-p2p-tall fate-filter-showwaves-cline-tall
fate-filter-showwaves-p2p-tall:   CMD = framecrc -auto_conversion_filters -f lavfi -i "aevalsrc=-lt(mod(n\,96)\,48):s=48000:d=0.08,showwaves=s=8x32768:mode=p2p" -frames:v 2
fate-filter-showwaves-cline-tall: CMD = framecrc -auto_conversion_filters -f lavfi -i "aevalsrc=-lt(mod(n\,96)\,48):s=48000:d=0.08,showwaves=s=64x16384:mode=cline" -frames:v 2

# the volume colors and the opaque background differ in the two byte orders
FATE_FILTER-$(call FILTERFRAMECRC, AEVALSRC ARESAMPLE SHOWVOLUME) += fate-filter-showvolume-h fate-filter-showvolume-v
fate-filter-showvolume-%: CMD = framecrc -lavfi "aevalsrc=(3-floor(n/320))/8|(3-floor(n/320))/16:s=8000:d=0.12,aresample,showvolume=w=80:h=4:f=0:p=1:o=$(call FATE_TARGET_WORD,4)"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS MPDECIMATE) += fate-filter-mpdecimate
fate-filter-mpdecimate: CMD = framecrc -lavfi testsrc2=r=2:d=10,fps=3,mpdecimate -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS MPDECIMATE) += fate-filter-mpdecimate-keep
fate-filter-mpdecimate-keep: CMD = framecrc -lavfi testsrc2=r=2:d=5,fps=4,mpdecimate=keep=3 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS MPDECIMATE) += fate-filter-mpdecimate-keep1
fate-filter-mpdecimate-keep1: CMD = framecrc -lavfi testsrc2=r=2:d=5,fps=8,mpdecimate=keep=1 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS MPDECIMATE) += fate-filter-mpdecimate-maxdrop-pos
fate-filter-mpdecimate-maxdrop-pos: CMD = framecrc -lavfi testsrc2=r=1:d=5,fps=10,mpdecimate=max=3 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS MPDECIMATE) += fate-filter-mpdecimate-maxdrop-neg
fate-filter-mpdecimate-maxdrop-neg: CMD = framecrc -lavfi testsrc2=r=1:d=5,fps=10,mpdecimate=max=-3 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS MPDECIMATE) += fate-filter-mpdecimate-mode-1
fate-filter-mpdecimate-mode-1: CMD = framecrc -lavfi testsrc2=r=4:d=5,fps=5,mpdecimate=mode=1 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS MPDECIMATE) += fate-filter-mpdecimate-mode-1-min-3
fate-filter-mpdecimate-mode-1-min-3: CMD = framecrc -lavfi testsrc2=r=2:d=7,fps=7,mpdecimate=mode=1:min=3 -pix_fmt yuv420p

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS FORMAT SCALE MPDECIMATE) += fate-filter-mpdecimate-yuv422p10le
fate-filter-mpdecimate-yuv422p10le: CMD = framecrc -lavfi testsrc2=r=2:d=10,fps=3,format=yuv422p10le,scale,mpdecimate,scale -pix_fmt yuv422p10le

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FPS FORMAT SCALE MPDECIMATE) += fate-filter-mpdecimate-yuv444p16le
fate-filter-mpdecimate-yuv444p16le: CMD = framecrc -lavfi testsrc2=r=2:d=7,fps=7,format=yuv444p16le,scale,mpdecimate=mode=1:min=3,scale -pix_fmt yuv444p16le

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC SCALE FORMAT GEQ MPDECIMATE) += fate-filter-mpdecimate-hi-10bit
fate-filter-mpdecimate-hi-10bit: CMD = framecrc -lavfi nullsrc=s=32x16:r=1:d=6,scale,format=yuv444p10,geq=lum=400+24*N:cb=512:cr=512,mpdecimate=hi=768:lo=2147483647,scale -pix_fmt yuv444p10le

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC SCALE FORMAT GEQ MPDECIMATE) += fate-filter-mpdecimate-lo-10bit
fate-filter-mpdecimate-lo-10bit: CMD = framecrc -lavfi nullsrc=s=32x16:r=1:d=6,scale,format=yuv444p10,geq=lum=400+20*N:cb=512:cr=512,mpdecimate=hi=2147483647:lo=320,scale -pix_fmt yuv444p10le

FATE_FILTER-$(call FILTERFRAMECRC, FPS TESTSRC2) += $(addprefix fate-filter-fps-, up up-round-down up-round-up down down-round-down down-round-up down-eof-pass start-drop start-fill single)
fate-filter-fps-up: CMD = framecrc -lavfi testsrc2=r=3:d=2,fps=7
fate-filter-fps-up-round-down: CMD = framecrc -lavfi testsrc2=r=3:d=2,fps=7:round=down
fate-filter-fps-up-round-up: CMD = framecrc -lavfi testsrc2=r=3:d=2,fps=7:round=up
fate-filter-fps-down: CMD = framecrc -lavfi testsrc2=r=7:d=3.5,fps=3
fate-filter-fps-down-round-down: CMD = framecrc -lavfi testsrc2=r=7:d=3.5,fps=3:round=down
fate-filter-fps-down-round-up: CMD = framecrc -lavfi testsrc2=r=7:d=3.5,fps=3:round=up
fate-filter-fps-down-eof-pass: CMD = framecrc -lavfi testsrc2=r=7:d=3.5,fps=3:eof_action=pass
fate-filter-fps-start-drop: CMD = framecrc -lavfi testsrc2=r=7:d=3.5,fps=3:start_time=1.5
fate-filter-fps-start-fill: CMD = framecrc -lavfi testsrc2=r=7:d=1.5,setpts=PTS+14,fps=3:start_time=1.5
fate-filter-fps-single: CMD = framecrc -lavfi testsrc2=s=16x16:r=25:d=0.04,fps=1

FATE_FILTER-$(call FILTERFRAMECRC, FPS TESTSRC2 SETPTS) += fate-filter-fps-single-before-start fate-filter-fps-single-end-at-start fate-filter-fps-single-zero-duration
fate-filter-fps-single-before-start: CMD = framecrc -lavfi testsrc2=s=16x16:r=25:d=0.04,setpts=PTS-2,fps=1:start_time=0
fate-filter-fps-single-end-at-start: CMD = framecrc -lavfi testsrc2=s=16x16:r=25:d=0.04,setpts=PTS-1,fps=1:start_time=0
fate-filter-fps-single-zero-duration: CMD = framecrc -lavfi testsrc2=s=16x16:r=25:d=0.04,setpts=0:strip_fps=1,fps=1:start_time=0
fate-filter-fps-single-zero-duration: REF = $(SRC_PATH)/tests/ref/fate/filter-fps-single

FATE_FILTER-$(call FILTERFRAMECRC, FPS TESTSRC2 SETPTS SETTB) += fate-filter-fps-single-cross-start
fate-filter-fps-single-cross-start: CMD = framecrc -lavfi testsrc2=s=16x16:r=25/2:d=0.08,settb=1/25,setpts=PTS-1,fps=1:start_time=0
fate-filter-fps-single-cross-start: REF = $(SRC_PATH)/tests/ref/fate/filter-fps-single

FATE_LIBAVFILTER-yes += fate-filter-drawutils
fate-filter-drawutils: libavfilter/tests/drawutils$(EXESUF)
fate-filter-drawutils: CMD = run libavfilter/tests/drawutils$(EXESUF)

FATE_LIBAVFILTER-$(CONFIG_NLMEANS_FILTER) += fate-filter-nlmeans-integral
fate-filter-nlmeans-integral: libavfilter/tests/integral$(EXESUF)
fate-filter-nlmeans-integral: CMD = run libavfilter/tests/integral$(EXESUF)
fate-filter-nlmeans-integral: CMP = null

DRAWVG_SCRIPT_ALL = $(SRC_PATH)/tests/ref/lavf/drawvg.all

FATE_FILTER-$(CONFIG_DRAWVG_FILTER) += fate-filter-drawvg-interpreter
fate-filter-drawvg-interpreter: $(DRAWVG_SCRIPT_ALL)
fate-filter-drawvg-interpreter: libavfilter/tests/drawvg$(EXESUF)
fate-filter-drawvg-interpreter: CMD = run libavfilter/tests/drawvg$(EXESUF) $(DRAWVG_SCRIPT_ALL)

FATE_FILTER_SAMPLES-$(call FILTERDEMDEC, FPS SCALE, MOV, QTRLE) += fate-filter-fps-cfr fate-filter-fps
fate-filter-fps-cfr: CMD = framecrc -auto_conversion_filters -i $(TARGET_SAMPLES)/qtrle/apple-animation-variable-fps-bug.mov -r 30 -fps_mode cfr -pix_fmt yuv420p
fate-filter-fps:     CMD = framecrc -auto_conversion_filters -i $(TARGET_SAMPLES)/qtrle/apple-animation-variable-fps-bug.mov -vf fps=30 -pix_fmt yuv420p

FATE_FILTER_SAMPLES-$(call FILTERFRAMECRC, TESTSRC2 FSYNC) += fate-filter-fsync-up fate-filter-fsync-down
fate-filter-fsync-up: tests/data/maps/fsync-up
fate-filter-fsync-up: CMD = framecrc -lavfi testsrc2=r=25:d=1,fsync=f=tests/data/maps/fsync-up
fate-filter-fsync-down: tests/data/maps/fsync-down
fate-filter-fsync-down: CMD = framecrc -lavfi testsrc2=r=25:d=1,fsync=f=tests/data/maps/fsync-down

FATE_FILTER_ALPHAEXTRACT_ALPHAMERGE := $(addprefix fate-filter-alphaextract_alphamerge_, rgb yuv)
FATE_FILTER_VSYNTH_PGMYUV-$(call ALLYES, SCALE_FILTER FORMAT_FILTER SPLIT_FILTER ALPHAEXTRACT_FILTER ALPHAMERGE_FILTER) += $(FATE_FILTER_ALPHAEXTRACT_ALPHAMERGE)
$(FATE_FILTER_ALPHAEXTRACT_ALPHAMERGE): fate-filter-alphaextract_alphamerge_%: tests/data/filtergraphs/alphamerge_alphaextract_%
$(FATE_FILTER_ALPHAEXTRACT_ALPHAMERGE): CMD = framecrc -auto_conversion_filters -c:v pgmyuv -i $(SRC) -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/alphamerge_alphaextract$(@:fate-filter-alphaextract_alphamerge%=%)

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_CROP_FILTER) += fate-filter-crop
fate-filter-crop: CMD = video_filter "crop=iw-100:ih-100:100:100"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call ALLYES, CROP_FILTER SCALE_FILTER) += fate-filter-crop_scale
fate-filter-crop_scale: CMD = video_filter "crop=iw-100:ih-100:100:100,scale=w=400:h=-1"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call ALLYES, CROP_FILTER SCALE_FILTER VFLIP_FILTER) += fate-filter-crop_scale_vflip
fate-filter-crop_scale_vflip: CMD = video_filter "null,null,crop=iw-200:ih-200:200:200,crop=iw-20:ih-20:20:20,scale=w=200:h=200,scale=w=250:h=250,vflip,vflip,null,scale=w=200:h=200,crop=iw-100:ih-100:100:100,vflip,scale=w=200:h=200,null,vflip,crop=iw-100:ih-100:100:100,null"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call ALLYES, CROP_FILTER VFLIP_FILTER) += fate-filter-crop_vflip
fate-filter-crop_vflip: CMD = video_filter "crop=iw-100:ih-100:100:100,vflip"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SENDCMD CROP, FILE_PROTOCOL) += fate-filter-crop-cmd
fate-filter-crop-cmd: tests/data/filtergraphs/crop-cmd
fate-filter-crop-cmd: CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/crop-cmd -frames:v 5

# the first segment closes early, the second one still gets its frames
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SEGMENT TRIM) += fate-filter-segment-early-eof
fate-filter-segment-early-eof: CMD = framecrc -filter_complex "testsrc2=s=64x48:r=5:d=2,segment=frames=4[a0][b];[a0]trim=end_frame=1[a]" -map "[a]" -map "[b]"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_NULL_FILTER) += fate-filter-null
fate-filter-null: CMD = video_filter "null"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_SCALE_FILTER) += fate-filter-scale200
fate-filter-scale200: CMD = video_filter "scale=w=200:h=200"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_SCALE_FILTER) += fate-filter-scale500
fate-filter-scale500: CMD = video_filter "scale=w=500:h=500"

FATE_FILTER_VSYNTH-$(call ALLYES, TESTSRC_FILTER SCALE_FILTER NULLSINK_FILTER FRAMEMD5_MUXER FILE_PROTOCOL PIPE_PROTOCOL) += fate-filter-scale2ref_keep_aspect
fate-filter-scale2ref_keep_aspect: tests/data/filtergraphs/scale2ref_keep_aspect
fate-filter-scale2ref_keep_aspect: CMD = framemd5 -frames:v 5 -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/scale2ref_keep_aspect -map "[main]"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SCALE) += fate-filter-scalechroma-yuyv422 fate-filter-scalechroma-uyvy422 fate-filter-scalechroma-yuyv422-topleft fate-filter-scalechroma-nv24
fate-filter-scalechroma-yuyv422: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,scale=flags=accurate_rnd+bitexact,format=yuyv422,scale=in_chroma_loc=left:out_chroma_loc=center:flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1
fate-filter-scalechroma-uyvy422: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,scale=flags=accurate_rnd+bitexact,format=uyvy422,scale=in_chroma_loc=left:out_chroma_loc=center:flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1
fate-filter-scalechroma-yuyv422-topleft: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,scale=flags=accurate_rnd+bitexact,format=yuyv422,scale=in_chroma_loc=left:out_chroma_loc=topleft:flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1
fate-filter-scalechroma-nv24: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,scale=flags=accurate_rnd+bitexact,format=nv24,scale=out_chroma_loc=left:flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SCALE) += fate-filter-scalechroma-infer
fate-filter-scalechroma-infer: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,format=yuv420p,scale=96:80:out_chroma_loc=left:flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1

FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER FORMAT_FILTER SCALE_FILTER) += fate-filter-scalechroma-infer-noop
fate-filter-scalechroma-infer-noop: CMD = probe -print_format compact -show_entries frame=chroma_location -f lavfi "testsrc2=s=64x64:r=1:d=1,format=yuv420p,scale=out_chroma_loc=left"

FATE_FILTER_VSYNTH-$(call FILTERDEMDEC, SCALE, RAWVIDEO, RAWVIDEO) += fate-filter-scalechroma
fate-filter-scalechroma: tests/data/vsynth1.yuv
fate-filter-scalechroma: CMD = framecrc -flags bitexact -s 352x288 -pix_fmt yuv444p -i $(TARGET_PATH)/tests/data/vsynth1.yuv -pix_fmt yuv420p -sws_flags +bitexact -vf scale=out_chroma_loc=bottomleft

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SCALE, SWSCALE_ALPHA) += fate-filter-scalechroma-alphablend fate-filter-scalechroma-alphablend-scaled
fate-filter-scalechroma-alphablend: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1:alpha=128,format=yuva420p,scale=in_chroma_loc=topleft:out_chroma_loc=center:alphablend=uniform_color:flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1
fate-filter-scalechroma-alphablend-scaled: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1:alpha=128,format=yuva420p,scale=96:80:in_chroma_loc=topleft:out_chroma_loc=center:alphablend=uniform_color:flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC SCALE GEQ FORMAT ALPHABLEED) += fate-filter-alphableed fate-filter-alphableed-reset
fate-filter-alphableed: CMD = framecrc -flags +bitexact -lavfi "nullsrc=s=128x128:r=1:d=1,format=gbrap,geq=r=if(between(Y\,60\,63)*between(X\,16\,111)\,255\,0):g=0:b=if(between(X\,60\,63)*between(Y\,16\,111)\,255\,0):a=if(between(Y\,60\,63)*between(X\,16\,111)\,255\,if(between(X\,60\,63)*between(Y\,16\,111)\,128\,0)),scale,format=rgba,alphableed=radius=16:threshold=0" -frames:v 1 -pix_fmt rgba
fate-filter-alphableed-reset: CMD = framecrc -flags +bitexact -lavfi "nullsrc=s=128x128:r=1:d=1,format=gbrap,geq=r=if(between(Y\,60\,63)*between(X\,16\,111)\,255\,0):g=0:b=if(between(X\,60\,63)*between(Y\,16\,111)\,255\,0):a=if(between(Y\,60\,63)*between(X\,16\,111)\,255\,if(between(X\,60\,63)*between(Y\,16\,111)\,128\,0)),scale,format=rgba,alphableed=radius=2:threshold=0.502:reset_alpha=1:fill_color=0x102030@0x40" -frames:v 1 -pix_fmt rgba

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SCALE) += fate-filter-scalechroma-matrix fate-filter-scalechroma-downscale
fate-filter-scalechroma-matrix: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,format=yuv420p,scale=96:80:in_color_matrix=bt709:out_color_matrix=bt470bg:in_range=tv:out_range=tv:in_chroma_loc=topleft:out_chroma_loc=center:flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1
fate-filter-scalechroma-downscale: CMD = framecrc -flags bitexact -lavfi testsrc2=s=2048x2048:r=1:d=1,format=yuv420p,scale=8:8:in_chroma_loc=topleft:out_chroma_loc=center:flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SETPARAMS SCALE) += fate-filter-scalechroma-setparams
fate-filter-scalechroma-setparams: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,format=yuv420p,format=chroma_locations=left,setparams=chroma_location=center,scale=flags=accurate_rnd+bitexact,format=yuv420p -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SCALE) += fate-filter-scalechroma-ref
fate-filter-scalechroma-ref: CMD = framecrc -flags bitexact -lavfi "testsrc2=s=64x64:r=1:d=1,format=yuv420p,format=chroma_locations=left[m];testsrc2=s=32x48:r=1:d=1,format=yuv420p,format=chroma_locations=center[r];[m][r]scale=w=rw:h=rh:flags=accurate_rnd+bitexact,format=yuv420p" -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SCALE) += fate-filter-scalechroma-untagged fate-filter-scalechroma-untagged-422
fate-filter-scalechroma-untagged: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,format=yuv420p,scale=96:80:flags=accurate_rnd+bitexact,format=pix_fmts=yuv420p:chroma_locations=left -frames:v 1
fate-filter-scalechroma-untagged-422: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,format=yuv420p,scale=flags=accurate_rnd+bitexact,format=pix_fmts=yuv422p:chroma_locations=topleft -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SETPARAMS SCALE NOFORMAT) += fate-filter-noformat-chroma
fate-filter-noformat-chroma: CMD = framecrc -flags bitexact -lavfi testsrc2=s=64x64:r=1:d=1,format=yuv420p,setparams=chroma_location=left,scale=flags=accurate_rnd+bitexact,noformat=chroma_locations=left -frames:v 1

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SETPARAMS ZSCALE SCALE, LAVFI_INDEV WRAPPED_AVFRAME_DECODER) += fate-filter-zscale-chroma-input-override
fate-filter-zscale-chroma-input-override: CMD = framecrc -flags bitexact -f lavfi -i testsrc2=s=64x64:r=2:d=2,setparams=chroma_location=left -vf zscale=chromalin=center,format=chroma_locations=center,scale=flags=accurate_rnd+bitexact -frames:v 4

FATE_FILTER-$(call ALLYES, SCALE_FILTER TESTSRC2_FILTER LAVFI_INDEV \
                           WRAPPED_AVFRAME_DECODER WRAPPED_AVFRAME_ENCODER \
                           NULL_MUXER) += fate-filter-scale-print-info \
                                          fate-filter-scale-print-info-sub
fate-filter-scale-print-info: CMD = run $(FFMPEG) -nostdin -hide_banner -filter_threads 1 -f lavfi -i "testsrc2=s=16x16:d=0.04" -vf "scale=32:32:flags=+print_info:scaler=lanczos" -frames:v 1 -f null -
fate-filter-scale-print-info: CMP = grep
fate-filter-scale-print-info: REF = Lanczos scaler
fate-filter-scale-print-info-sub: CMD = run $(FFMPEG) -nostdin -hide_banner -filter_threads 1 -f lavfi -i "testsrc2=s=16x16:d=0.04" -vf "scale=32:32:flags=bicublin+print_info:scaler_sub=lanczos" -frames:v 1 -f null -
fate-filter-scale-print-info-sub: CMP = grep
fate-filter-scale-print-info-sub: REF = bicubic scaler

# Regression test: cascaded scale=...:-2 on extreme aspect ratios could
# previously produce zero output dimensions, silently accepted by scale
# filter and potentially hanging downstream encoders (issue #22817).
# Verify that such invalid dimensions are now rejected explicitly.
FATE_FILTER-$(call ALLYES, SCALE_FILTER COLOR_FILTER LAVFI_INDEV WRAPPED_AVFRAME_ENCODER NULL_MUXER) += fate-filter-scale-zero-dim
fate-filter-scale-zero-dim: CMD = ! run $(FFMPEG) -nostdin -hide_banner -f lavfi -i "color=c=red:s=3000x2:d=1" -vf "scale=iw/2:-2,scale=iw/3:-2,scale=iw/2:-2" -f null none
fate-filter-scale-zero-dim: CMP = null

# An oversized link must be rejected before the destination filter's
# config_props() runs: shufflepixels allocates w*h buffers there, which
# overflowed signed int for pad=65536:65536 before graph_check_links()
# validated it.
FATE_FILTER-$(call ALLYES, PAD_FILTER SHUFFLEPIXELS_FILTER COLOR_FILTER LAVFI_INDEV WRAPPED_AVFRAME_ENCODER NULL_MUXER) += fate-filter-oversize-link
fate-filter-oversize-link: CMD = ! run $(FFMPEG) -nostdin -hide_banner -f lavfi -i "color=s=16x16:d=1,pad=65536:65536,shufflepixels" -frames:v 1 -f null -
fate-filter-oversize-link: CMP = grep
fate-filter-oversize-link: REF = Picture size 65536x65536 is invalid

# output sizes of a 160x90 input, one output stream per case
FATE_SCALE_SIZE = $(addprefix fate-filter-scale-size-, negative aspect expr)
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SPLIT_FILTER SCALE_FILTER) += $(FATE_SCALE_SIZE)
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SETSAR_FILTER SPLIT_FILTER SCALE_FILTER) += fate-filter-scale-size-sar
SCALE_SIZE_PROBE = probe -of compact=p=0 -show_entries stream=width,height,sample_aspect_ratio -f lavfi
# -1 keeps the aspect ratio, -n also rounds to a multiple of n,
# two negative values keep the input size
fate-filter-scale-size-negative: CMD = $(SCALE_SIZE_PROBE) "testsrc2=s=160x90:r=1:d=1,split=5[a][b][c][d][e];[a]scale=-1:60[out0];[b]scale=-2:60[out1];[c]scale=100:-16[out2];[d]scale=-1:-1[out3];[e]scale=-7:-8[out4]"
fate-filter-scale-size-aspect: CMD = $(SCALE_SIZE_PROBE) "testsrc2=s=160x90:r=1:d=1,split=7[a][b][c][d][e][f][g];[a]scale=100:100:force_original_aspect_ratio=decrease[out0];[b]scale=100:100:force_original_aspect_ratio=decrease:force_divisible_by=16[out1];[c]scale=100:100:force_original_aspect_ratio=increase[out2];[d]scale=100:100:force_original_aspect_ratio=increase:force_divisible_by=16[out3];[e]scale=90:70:force_original_aspect_ratio=decrease:force_divisible_by=4[out4];[f]scale=90:70:force_original_aspect_ratio=increase:force_divisible_by=4[out5];[g]scale=200:50:force_original_aspect_ratio=decrease:force_divisible_by=16[out6]"
fate-filter-scale-size-expr: CMD = $(SCALE_SIZE_PROBE) "testsrc2=s=160x90:r=1:d=1,split=5[a][b][c][d][e];[a]scale=50*a:50[out0];[b]scale=100:ow/2[out1];[c]scale=0:45[out2];[d]scale=iw/hsub:ih/vsub[out3];[e]scale=in_w/2:out_w*2[out4]"
# reset_sar scales the width by the input sample aspect ratio
fate-filter-scale-size-sar: CMD = $(SCALE_SIZE_PROBE) "testsrc2=s=160x90:r=1:d=1,setsar=4/3,split=5[a][b][c][d][e];[a]scale=-1:90:reset_sar=1[out0];[b]scale=-1:90[out1];[c]scale=-2:45:reset_sar=1[out2];[d]scale=ih*dar:100*sar[out3];[e]scale=100:100:force_original_aspect_ratio=decrease:reset_sar=1[out4]"

# frame sizes of a 160x90 input at 4 fps
SCALE_FRAME_PROBE = probe -of compact=p=0 -show_entries frame=stream_index,width,height -f lavfi
# 2 fps ref input, the size is evaluated for every 4 fps main frame
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SCALE_FILTER) += fate-filter-scale-ref-rate
fate-filter-scale-ref-rate: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=2[m];testsrc2=s=64x48:r=2:d=2[r];[m][r]scale=eval=frame:w=rw+8*t:h=rh"
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SPLIT_FILTER SCALE_FILTER) += fate-filter-scale-ref-time
fate-filter-scale-ref-time: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=1,split[m0][m1];testsrc2=s=64x48:r=4:d=1,split[r0][r1];[m0][r0]scale=eval=frame:w=rw+8*ref_t:h=rh[out0];[m1][r1]scale=eval=frame:w=rw:h=rh+16*ref_t[out1]"
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SCALE_FILTER) += fate-filter-scale-ref-timebase
fate-filter-scale-ref-timebase: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=2[m];testsrc2=s=64x48:r=2:d=2[r];[m][r]scale=eval=frame:w=rw+8*ref_t:h=rh"

# n and ref_n start at 0, ref_n is the number of the ref frame in use
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SCALE_FILTER) += fate-filter-scale-frame-num
fate-filter-scale-frame-num: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=2[m];testsrc2=s=64x48:r=2:d=2[r];[m][r]scale=eval=frame:w=100+n:h=50+ref_n"
# the command runs when the inputs are resized, iw and rw are never equal in one frame pair
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SENDCMD_FILTER SPLIT_FILTER SCALE_FILTER) += fate-filter-scale-ref-cmd-resize
fate-filter-scale-ref-cmd-resize: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=128x96:r=4:d=1,sendcmd=c=0.5\ scale@a\ w\ 64\,scale@b\ w\ 32\,scale@o\ h\ 24,split[a][b];[a]scale@a=128:96[m];[b]scale@b=64:48[r];[m][r]scale@o=2048/(iw-rw):48"
# the main size and sample aspect ratio change together with the command
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SENDCMD_FILTER SCALE_FILTER) += fate-filter-scale-ref-cmd-resize-sar
fate-filter-scale-ref-cmd-resize-sar: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=128x96:r=2:d=1,sendcmd=c=0.5\ scale@a\ w\ 32\,scale@o\ w\ -16,scale@a[m];testsrc2=s=64x16:r=2:d=1[r];[m][r]scale@o=32:rh:reset_sar=1"
# the main frame is queued with its old size when the command drops the ref variable
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SENDCMD_FILTER CROP_FILTER SCALE_FILTER) += fate-filter-scale-ref-cmd-queued
fate-filter-scale-ref-cmd-queued: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=128x96:r=1:d=1,crop@a[m];testsrc2=s=64x48:r=1:d=1,sendcmd=c=0\ crop@a\ w\ 64\,scale@o\ w\ iw[r];[m][r]scale@o=rw:ih:eval=frame"

# sizes that do not evaluate to an int are rejected, ffprobe exits with 1
FATE_SCALE_SIZE_INVALID = $(addprefix fate-filter-scale-size-, circular range range-width nan-width)
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SCALE_FILTER) += $(FATE_SCALE_SIZE_INVALID)
$(FATE_SCALE_SIZE_INVALID): CMP = grep
fate-filter-scale-size-circular: CMD = probe -f lavfi testsrc2=s=160x90:r=1:d=1,scale=oh:ow; test $$? -eq 1
fate-filter-scale-size-circular: REF = Error when evaluating the size .oh:ow.
fate-filter-scale-size-range: CMD = probe -f lavfi testsrc2=s=160x90:r=1:d=1,scale=1e10:1e10; test $$? -eq 1
fate-filter-scale-size-range: REF = Error when evaluating the size .1e10:1e10.
# only the width is out of range or NaN
fate-filter-scale-size-range-width: CMD = probe -f lavfi testsrc2=s=160x90:r=1:d=1,scale=1e10:ow; test $$? -eq 1
fate-filter-scale-size-range-width: REF = Error when evaluating the size .1e10:ow.
fate-filter-scale-size-nan-width: CMD = probe -f lavfi testsrc2=s=160x90:r=1:d=1,scale=0/0:ow; test $$? -eq 1
fate-filter-scale-size-nan-width: REF = Error when evaluating the size .0/0:ow.

# rejected commands keep the size (parse error, self reference, ref
# variable without a ref input, NaN, zero width)
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SENDCMD_FILTER SCALE_FILTER) += fate-filter-scale-cmd-reject
fate-filter-scale-cmd-reject: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=2,sendcmd=c=0.25\ scale\ w\ foo(\\;0.5\ scale\ w\ ow*2\\;0.75\ scale\ h\ rh\\;1\ scale\ h\ 0/0\\;1.25\ scale\ w\ -1000\\;1.75\ scale\ w\ 80,scale=40:30"

# a width that reads oh is evaluated once the height is known
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SPLIT_FILTER SCALE_FILTER) += fate-filter-scale-size-forward
fate-filter-scale-size-forward: CMD = $(SCALE_SIZE_PROBE) "testsrc2=s=160x90:r=1:d=1,split[a][b];[a]scale=oh*2:50[out0];[b]scale=if(gt(a\,1)\,oh*16/9\,64):if(gt(a\,1)\,45\,ow*9/16)[out1]"

FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SENDCMD_FILTER SCALE_FILTER) += fate-filter-scale-cmd-size fate-filter-scale-cmd-ref
fate-filter-scale-cmd-size: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=1,sendcmd=c=0.25\ scale\ w\ 80\\;0.75\ scale\ height\ ow/2,scale=40:30"
fate-filter-scale-cmd-ref: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=1,sendcmd=c=0.5\ scale\ w\ rw/2[m];testsrc2=s=64x48:r=4:d=1[r];[m][r]scale=rw:rh"

# output continues after the ref input ends
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SCALE_FILTER) += fate-filter-scale-ref-eof
fate-filter-scale-ref-eof: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=1[m];testsrc2=s=64x48:r=4:d=0.5[r];[m][r]scale=rw:rh"

# input size halves after the first frame, only eval=frame follows it
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SPLIT_FILTER SCALE_FILTER) += fate-filter-scale-reinit
fate-filter-scale-reinit: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=1,scale=eval=frame:w=if(lt(t\,0.25)\,160\,80):h=-1,split[a][b];[a]scale=iw/2:ih/2[out0];[b]scale=iw/2:ih/2:eval=frame[out1]"

# crop@b takes a width that only fits once crop@a has grown
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SENDCMD_FILTER CROP_FILTER) += fate-filter-crop-cmd-chain
fate-filter-crop-cmd-chain: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x120:r=4:d=1,sendcmd=c=0.5\ crop@a\ w\ 120\\;0.5\ crop@b\ w\ 100,crop@a=80:100:0:0,crop@b=64:60:0:0"

# the size fails to evaluate on the third frame, the output ends there
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER NULLSINK_FILTER SCALE2REF_FILTER) += fate-filter-scale2ref-eval-fail
fate-filter-scale2ref-eval-fail: CMD = $(SCALE_FRAME_PROBE) "testsrc2=s=160x90:r=4:d=1[m];testsrc2=s=64x48:r=4:d=1[r];[m][r]scale2ref=eval=frame:w=if(gte(main_n\,2)\,0/0\,iw):h=ih[out0][s];[s]nullsink"

# crop@s shrinks the input from 48x32 to 32x16 at 0.4 s, and null keeps the
# link at the old size as buffersrc does, so only the frames show the change.
# Each -static test builds the same frames without a size change.
RESIZE_DEPS = TESTSRC2 FORMAT SENDCMD CROP NULL
RESIZE_STATIC_DEPS = TESTSRC2 FORMAT SPLIT TRIM SETPTS CROP CONCAT
FATE_FILTER-$(call FILTERFRAMECRC, $(RESIZE_DEPS), FILE_PROTOCOL) += fate-filter-crop-resize
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP) += fate-filter-crop-resize-static
FATE_FILTER-$(call FILTERFRAMECRC, $(RESIZE_DEPS) PAD, FILE_PROTOCOL) += fate-filter-pad-resize
FATE_FILTER-$(call FILTERFRAMECRC, $(RESIZE_STATIC_DEPS) PAD) += fate-filter-pad-resize-static
FATE_FILTER-$(call FILTERFRAMECRC, $(RESIZE_DEPS) HQDN3D PAD, FILE_PROTOCOL) += fate-filter-hqdn3d-resize
FATE_FILTER-$(call FILTERFRAMECRC, $(RESIZE_STATIC_DEPS) HQDN3D PAD) += fate-filter-hqdn3d-resize-static
FATE_FILTER-$(call FILTERFRAMECRC, $(RESIZE_DEPS) OVERLAY PAD, FILE_PROTOCOL) += fate-filter-overlay-resize
FATE_FILTER-$(call FILTERFRAMECRC, $(RESIZE_STATIC_DEPS) OVERLAY PAD) += fate-filter-overlay-resize-static
FATE_RESIZE = $(addsuffix -resize, $(addprefix fate-filter-, crop pad hqdn3d overlay))
$(FATE_RESIZE): fate-filter-%: tests/data/filtergraphs/%
$(FATE_RESIZE): CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/$(@:fate-filter-%=%)
RESIZE_SRC = testsrc2=s=48x32:r=5:d=1,format=yuv420p
RESIZE_STATIC = $(RESIZE_SRC),split[a][b];[a]trim=end_frame=2,$(F)[c];[b]trim=start_frame=2,setpts=PTS-STARTPTS,crop=32:16,$(F)[d];[c][d]concat
# x and y follow the new size, which keeps the same source area
fate-filter-crop-resize-static: CMD = framecrc -lavfi "$(RESIZE_SRC),crop=16:8:8:8"
fate-filter-pad-resize-static: F = pad=64:64:(ow-iw)/2:(oh-ih)/2
fate-filter-pad-resize-static: CMD = framecrc -lavfi "$(RESIZE_STATIC)"
# hqdn3d drops its temporal state at the new size
fate-filter-hqdn3d-resize-static: F = hqdn3d,pad=48:32
fate-filter-hqdn3d-resize-static: CMD = framecrc -lavfi "$(RESIZE_STATIC)"
# W-w:H-h follows the corner of the smaller main input
fate-filter-overlay-resize-static: CMD = framecrc -lavfi "$(RESIZE_SRC),split[a][b];testsrc2=s=8x8:r=5:d=1,format=yuva420p,split[c][d];[a]trim=end_frame=2[a1];[c]trim=end_frame=2[c1];[a1][c1]overlay=W-w:H-h,pad=48:32[s1];[b]trim=start_frame=2,setpts=PTS-STARTPTS,crop=32:16[b1];[d]trim=start_frame=2,setpts=PTS-STARTPTS[d1];[b1][d1]overlay=W-w:H-h,pad=48:32[s2];[s1][s2]concat"
$(FATE_RESIZE:%=%-static): REF = $(SRC_PATH)/tests/ref/fate/$(@:fate-%-static=%)

# Regression test: for a video narrower than one block and a reduced overlap,
# dctdnoiz computed a processing width beyond the frame and accessed memory
# outside of it. Verify that such a video is rejected for both block sizes,
# and that a video exactly one block wide is still accepted.
FATE_DCTDNOIZ = fate-filter-dctdnoiz-narrow fate-filter-dctdnoiz-narrow-n4 fate-filter-dctdnoiz-min-width
FATE_FILTER-$(call ALLYES, DCTDNOIZ_FILTER TESTSRC_FILTER LAVFI_INDEV \
                           WRAPPED_AVFRAME_DECODER WRAPPED_AVFRAME_ENCODER \
                           NULL_MUXER) += $(FATE_DCTDNOIZ)
fate-filter-dctdnoiz-narrow:    CMD = ! run $(FFMPEG) -nostdin -hide_banner -f lavfi -i "testsrc=s=6x64:d=0.04" -vf "dctdnoiz=overlap=4" -f null none
fate-filter-dctdnoiz-narrow-n4: CMD = ! run $(FFMPEG) -nostdin -hide_banner -f lavfi -i "testsrc=s=12x64:d=0.04" -vf "dctdnoiz=n=4:overlap=8" -f null none
fate-filter-dctdnoiz-min-width: CMD = run $(FFMPEG) -nostdin -hide_banner -f lavfi -i "testsrc=s=8x64:d=0.04" -vf "dctdnoiz=overlap=4" -f null none
$(FATE_DCTDNOIZ): CMP = null

FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER FORMAT_FILTER SETPARAMS_FILTER ZSCALE_FILTER) += fate-filter-zscale-passthrough
fate-filter-zscale-passthrough: CMD = probe -print_format compact -show_entries frame=color_primaries,color_transfer -f lavfi "testsrc2=s=64x64:r=2:d=2,format=gbrp,setparams=color_primaries=bt709:color_trc=bt709,zscale=primariesin=bt470bg:primaries=bt470bg:transferin=smpte170m:transfer=smpte170m"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_VFLIP_FILTER) += fate-filter-vflip
fate-filter-vflip: CMD = video_filter "vflip"

FATE_FILTER_VSYNTH_PGMYUV-$(call ALLYES, SCALE_FILTER FORMAT_FILTER COLORLEVELS_FILTER) += fate-filter-colorlevels fate-filter-colorlevels-16
fate-filter-colorlevels: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb24,colorlevels -flags +bitexact -sws_flags +accurate_rnd+bitexact
fate-filter-colorlevels-16: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb48,colorlevels,scale -pix_fmt rgb48le -flags +bitexact -sws_flags +accurate_rnd+bitexact

FATE_FILTER_VSYNTH_PGMYUV-$(call ALLYES, SCALE_FILTER FORMAT_FILTER COLORBALANCE_FILTER) += fate-filter-colorbalance fate-filter-colorbalance-gbrap fate-filter-colorbalance-rgba64 fate-filter-colorbalance-gbrap-16
fate-filter-colorbalance: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb24,colorbalance=rs=.2 -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 3
fate-filter-colorbalance-gbrap: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=gbrap,colorbalance=gh=.2 -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 3
fate-filter-colorbalance-rgba64: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgba64,colorbalance=rm=.2,scale -pix_fmt rgba64le -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 3
fate-filter-colorbalance-gbrap-16: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=gbrap,colorbalance=bh=.2 -pix_fmt gbrap -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 3

FATE_FILTER_VSYNTH_PGMYUV-$(call ALLYES, SCALE_FILTER FORMAT_FILTER LATTICEPAL_FILTER) += fate-filter-latticepal fate-filter-latticepal-bayer fate-filter-latticepal-maxcolors fate-filter-latticepal-refine fate-filter-latticepal-residual fate-filter-latticepal-batched
fate-filter-latticepal: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb24,latticepal=density=32:dither=floyd_steinberg -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 5
fate-filter-latticepal-bayer: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb24,latticepal=density=7:dither=bayer -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 5
fate-filter-latticepal-maxcolors: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb24,latticepal=density=32:max_colors=100:dither=none -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 5
fate-filter-latticepal-refine: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb24,latticepal=density=32:dither=none:refine=full -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 5
fate-filter-latticepal-residual: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb24,latticepal=density=32:dither=bayer:refine=residual -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 5
fate-filter-latticepal-batched: CMD = framecrc -c:v pgmyuv -i $(SRC) -vf scale,format=rgb24,latticepal=density=32:dither=floyd_steinberg:refine=batched -flags +bitexact -sws_flags +accurate_rnd+bitexact -frames:v 5

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_COLORMATRIX_FILTER) += fate-filter-colormatrix1 fate-filter-colormatrix2
fate-filter-colormatrix1: CMD = video_filter "colormatrix=bt601:smpte240m,colormatrix=smpte240m:fcc,colormatrix=fcc:bt601,colormatrix=bt601:fcc,colormatrix=fcc:smpte240m,colormatrix=smpte240m:bt709"
fate-filter-colormatrix2: CMD = video_filter "colormatrix=bt709:fcc,colormatrix=fcc:bt709,colormatrix=bt709:bt601,colormatrix=bt601:bt709,colormatrix=bt709:smpte240m,colormatrix=smpte240m:bt601"

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT CROP VFLIP COLORMATRIX) += fate-filter-colormatrix-odd-height
fate-filter-colormatrix-odd-height: CMD = framecrc -lavfi testsrc2=s=68x36:r=3:d=1,format=yuv420p,crop=67:35:0:0:exact=1,vflip,colormatrix=bt709:bt601,vflip

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call ALLYES, CROP_FILTER VFLIP_FILTER) += fate-filter-vflip_crop
fate-filter-vflip_crop: CMD = video_filter "vflip,crop=iw-100:ih-100:100:100"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_VFLIP_FILTER) += fate-filter-vflip_vflip
fate-filter-vflip_vflip: CMD = video_filter "vflip,vflip"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call ALLYES, SCALE_FILTER FORMAT_FILTER PERMS_FILTER EDGEDETECT_FILTER) += fate-filter-edgedetect fate-filter-edgedetect-colormix
fate-filter-edgedetect: CMD = video_filter "scale,format=gray,perms=random,edgedetect" -frames:v 20
fate-filter-edgedetect-colormix: CMD = video_filter "scale,format=gbrp,perms=random,edgedetect=mode=colormix" -frames:v 20

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_MEDIAN_FILTER) += fate-filter-median
fate-filter-median: CMD = video_filter "median=radius=5"

# Exercise the 16-bit median template (DEPTH=16, BINS=256), whose
# histogram scratch used to be a ~132 KiB on-stack array.
FATE_FILTER-$(call FILTERFRAMECRC, MEDIAN TESTSRC2 FORMAT SCALE) += fate-filter-median16
fate-filter-median16: CMD = framecrc -lavfi "testsrc2=size=64x64:rate=5:duration=1,format=gray16le,scale,format=gray16,median=radius=3,scale" -pix_fmt gray16le -frames:v 5

# chroma width 49 checks that the SSE2 store_slice gets aligned rows
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT FSPP) += fate-filter-fspp-chroma-width
fate-filter-fspp-chroma-width: CMD = framecrc -lavfi testsrc2=s=98x54:r=5:d=0.4,format=yuv420p,fspp=qp=1

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call ALLYES, PERMS_FILTER HUE_FILTER) += fate-filter-hue1 fate-filter-hue2 fate-filter-hue3
fate-filter-hue1: CMD = video_filter "perms=random,hue=s=sin(2*PI*t)+1" -frames:v 20
fate-filter-hue2: CMD = video_filter "perms=random,hue=h=18*n" -frames:v 20
fate-filter-hue3: CMD = video_filter "perms=random,hue=b=n-10" -frames:v 20

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call ALLYES, SCALE_FILTER FORMAT_FILTER PERMS_FILTER HUE_FILTER) += fate-filter-hue4
fate-filter-hue4: CMD = video_filter "scale,format=yuv422p10,perms=random,hue=h=18*n:s=n/10,scale" -frames:v 20 -pix_fmt yuv422p10le

FATE_FILTER_VSYNTH-$(call FILTERDEMDEC, IDET, IMAGE2, PGM) += fate-filter-idet
fate-filter-idet: CMD = framecrc -flags bitexact -idct simple -i $(SRC) -vf idet -frames:v 25 -flags +bitexact

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_PAD_FILTER) += fate-filter-pad
fate-filter-pad: CMD = video_filter "pad=iw*1.5:ih*1.5:iw*0.3:ih*0.2"

FATE_FILTER_VSYNTH1_MPEG4_QPRD-$(call FILTERDEMDEC, PP7, AVI, MPEG4) += pp7
fate-filter-pp7: CMD = framecrc -flags bitexact -export_side_data venc_params -idct simple -i $(TARGET_PATH)/tests/data/fate/vsynth1-mpeg4-qprd.avi -frames:v 5 -flags +bitexact -vf "pp7"

FATE_FILTER_VSYNTH1_MPEG4_QPRD-$(call FILTERDEMDEC, SPP, AVI, MPEG4) += spp
fate-filter-spp: CMD = framecrc -flags bitexact -export_side_data venc_params -idct simple -i $(TARGET_PATH)/tests/data/fate/vsynth1-mpeg4-qprd.avi -frames:v 5 -flags +bitexact -vf "spp=idct=simple:dct=int"

FATE_FILTER-$(call FILTERFRAMECRC, SPP TESTSRC2 FORMAT, SCALE_FILTER) += fate-filter-spp-10bit
fate-filter-spp-10bit: CMD = framecrc -lavfi testsrc2=s=64x48:r=5:d=0.4,scale=flags=accurate_rnd+bitexact,format=yuv420p10,spp=quality=4:qp=5:idct=simple:dct=int,scale=flags=accurate_rnd+bitexact -pix_fmt yuv420p10le

FATE_FILTER_VSYNTH1_MPEG4_QPRD-$(call FILTERDEMDEC, CODECVIEW, AVI, MPEG4, MPEG4VIDEO_PARSER) += codecview codecview-qp codecview-block codecview-mv_type
fate-filter-codecview: CMD = framecrc -flags bitexact -idct simple -flags2 +export_mvs -i $(TARGET_PATH)/tests/data/fate/vsynth1-mpeg4-qprd.avi -frames:v 5 -flags +bitexact -vf codecview=mv=pf+bf+bb
fate-filter-codecview-%: CMD = framecrc -flags bitexact -idct simple $(CODECVIEW_OPTS) -i $(TARGET_PATH)/tests/data/fate/vsynth1-mpeg4-qprd.avi -frames:v $(or $(CODECVIEW_FRAMES),5) -flags +bitexact -vf codecview=$(CODECVIEW_ARGS)
fate-filter-codecview-qp fate-filter-codecview-block: CODECVIEW_OPTS = -export_side_data venc_params
fate-filter-codecview-qp fate-filter-codecview-block: CODECVIEW_FRAMES = 1
fate-filter-codecview-mv_type: CODECVIEW_OPTS = -flags2 +export_mvs
fate-filter-codecview-qp:      CODECVIEW_ARGS = qp=1
fate-filter-codecview-block:   CODECVIEW_ARGS = block=1
fate-filter-codecview-mv_type: CODECVIEW_ARGS = mv_type=fp:frame_type=bf

# The above tests use vsynth1-mpeg4-qprd.avi created by fate-vsynth1-mpeg4-qprd
# as input. So only add them if all the requirements of fate-vsynth1-mpeg4-qprd
# are met, add a dependency to the test and ensure that the file is kept.
FATE_FILTER_VSYNTH1_MPEG4_QPRD := $(if $(filter fate-vsynth1-mpeg4-qprd, $(FATE_VSYNTH1)),$(addprefix fate-filter-, $(FATE_FILTER_VSYNTH1_MPEG4_QPRD-yes)))
FATE_FILTER_VSYNTH-yes += $(FATE_FILTER_VSYNTH1_MPEG4_QPRD)
$(FATE_FILTER_VSYNTH1_MPEG4_QPRD): fate-vsynth1-mpeg4-qprd
fate-vsynth1-mpeg4-qprd: KEEP_FILES ?= 1

FATE_FILTER_VSYNTH-$(call FILTERDEMDEC, SELECT, IMAGE2, PGM) += fate-filter-select
fate-filter-select: CMD = framecrc -flags bitexact -idct simple -i $(SRC) -vf "select=not(eq(mod(n\,2)\,0)+eq(mod(n\,3)\,0))" -frames:v 25 -flags +bitexact

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_SETDAR_FILTER) += fate-filter-setdar
fate-filter-setdar: CMD = video_filter "setdar=dar=16/9"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_SETSAR_FILTER) += fate-filter-setsar
fate-filter-setsar: CMD = video_filter "setsar=sar=16/11"

FATE_STEREO3D := al-sbsl ar-abl abr-mr abr-ml sbsl-abl sbsl-abr sbsl-al sbsl-sbsr
FATE_STEREO3D := $(addprefix fate-filter-stereo3d-, $(FATE_STEREO3D))
$(FATE_STEREO3D): CMD = framecrc -c:v pgmyuv -i $(SRC) -frames:v 5 -flags +bitexact -vf stereo3d=$(word 4, $(subst -, ,$(@))):$(word 5, $(subst -, ,$(@)))
FATE_STEREO3D-$(call FILTERDEMDEC, STEREO3D, IMAGE2, PGMYUV) += $(FATE_STEREO3D)

FATE_STEREO3D_ANAGLYPH := agmc agmd agmg agmh arbg arcc arcd arcg arch argg \
                          aybc aybd aybg aybh
FATE_STEREO3D_ANAGLYPH := $(addprefix fate-filter-stereo3d-sbsl-, $(FATE_STEREO3D_ANAGLYPH))
$(FATE_STEREO3D_ANAGLYPH): CMD = framecrc -c:v pgmyuv -i $(SRC) -frames:v 5 -flags +bitexact -sws_flags +accurate_rnd+bitexact -vf scale,stereo3d=$(word 4, $(subst -, ,$(@))):$(word 5, $(subst -, ,$(@)))
FATE_STEREO3D-$(call FILTERDEMDEC, SCALE STEREO3D, IMAGE2, PGMYUV) += $(FATE_STEREO3D_ANAGLYPH)

# vflip negates the linesizes, so their sign changes with every frame
FATE_STEREO3D_LINESIZE := abl-al abr-al
FATE_STEREO3D_LINESIZE := $(addprefix fate-filter-stereo3d-linesize-, $(FATE_STEREO3D_LINESIZE))
$(FATE_STEREO3D_LINESIZE): CMD = framecrc -c:v pgmyuv -i $(SRC) -frames:v 5 -flags +bitexact -vf "vflip=enable=mod(n\,2),stereo3d=$(word 5, $(subst -, ,$(@))):$(word 6, $(subst -, ,$(@)))"
FATE_STEREO3D-$(call FILTERDEMDEC, STEREO3D VFLIP, IMAGE2, PGMYUV) += $(FATE_STEREO3D_LINESIZE)

fate-filter-stereo3d: $(FATE_STEREO3D-yes)
FATE_FILTER_VSYNTH-yes += $(FATE_STEREO3D-yes)

# vflip makes stereo3d write its output into frames with negative linesize
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 STEREO3D VFLIP) += fate-filter-stereo3d-hdmi-vflip
fate-filter-stereo3d-hdmi-vflip: CMD = framecrc -lavfi testsrc2=s=64x720:r=5:d=0.4,stereo3d=sbsl:hdmi,vflip -pix_fmt yuv420p

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call ALLYES, SCALE_FILTER THUMBNAIL_FILTER) += fate-filter-thumbnail
fate-filter-thumbnail: CMD = video_filter "scale,thumbnail=10"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_TILE_FILTER) += fate-filter-tile
fate-filter-tile: CMD = video_filter "tile=3x3:nb_frames=5:padding=7:margin=2"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_PIXELIZE_FILTER) += fate-filter-pixelize-avg
fate-filter-pixelize-avg: CMD = video_filter "pixelize=mode=avg"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_PIXELIZE_FILTER) += fate-filter-pixelize-min
fate-filter-pixelize-min: CMD = video_filter "pixelize=mode=min"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_PIXELIZE_FILTER) += fate-filter-pixelize-max
fate-filter-pixelize-max: CMD = video_filter "pixelize=mode=max"

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call FRAMECRC,,, TILTANDSHIFT_FILTER) += fate-filter-tiltandshift
FATE_FILTER_VSYNTH_VIDEO_FILTER-$(call FRAMECRC,,, SCALE_FILTER TILTANDSHIFT_FILTER) += fate-filter-tiltandshift-410 fate-filter-tiltandshift-422 fate-filter-tiltandshift-444
fate-filter-tiltandshift: CMD = framecrc -c:v pgmyuv -i $(SRC) -flags +bitexact -vf tiltandshift
fate-filter-tiltandshift-410: CMD = framecrc -c:v pgmyuv -i $(SRC) -flags +bitexact -vf scale=sws_flags=+accurate_rnd+bitexact,format=yuv410p,tiltandshift
fate-filter-tiltandshift-422: CMD = framecrc -c:v pgmyuv -i $(SRC) -flags +bitexact -vf scale=sws_flags=+accurate_rnd+bitexact,format=yuv422p,tiltandshift
fate-filter-tiltandshift-444: CMD = framecrc -c:v pgmyuv -i $(SRC) -flags +bitexact -vf scale=sws_flags=+accurate_rnd+bitexact,format=yuv444p,tiltandshift

DRAWVG_SCRIPT_VIDEO = tests/data/fate/drawvg.video
$(DRAWVG_SCRIPT_VIDEO): TAG = COPY
$(DRAWVG_SCRIPT_VIDEO): $(SRC_PATH)/tests/ref/lavf/drawvg.video
	$(M)cp $< $@

FATE_FILTER_VSYNTH_VIDEO_FILTER-$(CONFIG_DRAWVG_FILTER) += fate-filter-drawvg-video
fate-filter-drawvg-video: $(DRAWVG_SCRIPT_VIDEO)
fate-filter-drawvg-video: CMD = video_filter scale,format=bgr0,drawvg=file=$(DRAWVG_SCRIPT_VIDEO)

tests/pixfmts.mak: TAG = GEN
tests/pixfmts.mak: ffmpeg$(PROGSSUF)$(EXESUF) | tests
	$(M)printf "PIXFMTS = " > $@
	$(Q)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin -pix_fmts list 2> /dev/null | awk 'NR > 8 && /^IO/ { printf $$2 " " }' >> $@
	$(Q)printf "\n" >> $@

RUNNING_PIXFMTS_TESTS := $(filter check fate fate-list fate-filter fate-vfilter fate-filter-pixdesc%,$(MAKECMDGOALS))

ifneq (,$(RUNNING_PIXFMTS_TESTS))
-include tests/pixfmts.mak
endif

FATE_FILTER_PIXDESC-$(call VIDEO_FILTER, SCALE FORMAT PIXDESCTEST) += $(addprefix fate-filter-pixdesc-, $(PIXFMTS))
fate-filter-pixdesc-%: CMD = pixdesc

fate-filter-pixdesc: $(FATE_FILTER_PIXDESC-yes)
FATE_FILTER_VSYNTH-yes += $(FATE_FILTER_PIXDESC-yes)


FATE_FILTER_PIXFMTS-$(CONFIG_COPY_FILTER) += fate-filter-pixfmts-copy
fate-filter-pixfmts-copy:  CMD = pixfmts

FATE_FILTER_PIXFMTS-$(CONFIG_CROP_FILTER) += fate-filter-pixfmts-crop
fate-filter-pixfmts-crop:  CMD = pixfmts "100:100:100:100"

FATE_FILTER_PIXFMTS-$(CONFIG_FIELD_FILTER) += fate-filter-pixfmts-field
fate-filter-pixfmts-field: CMD = pixfmts "bottom"

FATE_FILTER_PIXFMTS-$(call ALLYES, TELECINE_FILTER FIELDMATCH_FILTER) += fate-filter-pixfmts-fieldmatch
fate-filter-pixfmts-fieldmatch: CMD = pixfmts "" "telecine," 25

FATE_FILTER_PIXFMTS-$(CONFIG_FIELDORDER_FILTER) += fate-filter-pixfmts-fieldorder
fate-filter-pixfmts-fieldorder: CMD = pixfmts "tff" "setfield=bff,"

FATE_FILTER_PIXFMTS-$(CONFIG_HFLIP_FILTER) += fate-filter-pixfmts-hflip
fate-filter-pixfmts-hflip: CMD = pixfmts

#FATE_FILTER_PIXFMTS-$(CONFIG_HISTEQ_FILTER) += fate-filter-pixfmts-histeq
#fate-filter-pixfmts-histeq: CMD = pixfmts "antibanding=strong"

FATE_FILTER_PIXFMTS-$(CONFIG_IL_FILTER) += fate-filter-pixfmts-il
fate-filter-pixfmts-il:    CMD = pixfmts "luma_mode=d:chroma_mode=d:alpha_mode=d"

FATE_FILTER_PIXFMTS-$(CONFIG_KERNDEINT_FILTER) += fate-filter-pixfmts-kerndeint
fate-filter-pixfmts-kerndeint: CMD = pixfmts "" "tinterlace=interleave_top,"

FATE_FILTER_PIXFMTS-$(CONFIG_LUT_FILTER) += fate-filter-pixfmts-lut
fate-filter-pixfmts-lut: CMD = pixfmts "c0=2*val:c1=2*val:c2=val/2:c3=negval+40"

FATE_FILTER_PIXFMTS-$(CONFIG_NULL_FILTER) += fate-filter-pixfmts-null
fate-filter-pixfmts-null:  CMD = pixfmts

FATE_FILTER_PIXFMTS-$(CONFIG_PAD_FILTER) += fate-filter-pixfmts-pad
fate-filter-pixfmts-pad:   CMD = pixfmts "500:400:20:20"

FATE_FILTER_PIXFMTS-$(call ALLYES, TELECINE_FILTER PULLUP_FILTER) += fate-filter-pixfmts-pullup
fate-filter-pixfmts-pullup: CMD = pixfmts "" "telecine," 25

FATE_FILTER_PIXFMTS-$(CONFIG_ROTATE_FILTER) += fate-filter-pixfmts-rotate
fate-filter-pixfmts-rotate: CMD = pixfmts "2*PI*n/50"

FATE_FILTER_PIXFMTS-$(CONFIG_SCALE_FILTER) += fate-filter-pixfmts-scale
fate-filter-pixfmts-scale: CMD = pixfmts "200:100"

FATE_FILTER_PIXFMTS-$(CONFIG_SUPER2XSAI_FILTER) += fate-filter-pixfmts-super2xsai
fate-filter-pixfmts-super2xsai: CMD = pixfmts

FATE_FILTER_PIXFMTS-$(CONFIG_SWAPUV_FILTER) += fate-filter-pixfmts-swapuv
fate-filter-pixfmts-swapuv: CMD = pixfmts

FATE_FILTER_PIXFMTS-$(CONFIG_TINTERLACE_FILTER) += fate-filter-pixfmts-tinterlace_cvlpf
fate-filter-pixfmts-tinterlace_cvlpf: CMD = pixfmts "interleave_top:cvlpf"

FATE_FILTER_PIXFMTS-$(CONFIG_TINTERLACE_FILTER) += fate-filter-pixfmts-tinterlace_merge
fate-filter-pixfmts-tinterlace_merge: CMD = pixfmts "merge"

FATE_FILTER_PIXFMTS-$(CONFIG_TINTERLACE_FILTER) += fate-filter-pixfmts-tinterlace_pad
fate-filter-pixfmts-tinterlace_pad: CMD = pixfmts "pad"

FATE_FILTER_PIXFMTS-$(CONFIG_TINTERLACE_FILTER) += fate-filter-pixfmts-tinterlace_vlpf
fate-filter-pixfmts-tinterlace_vlpf: CMD = pixfmts "interleave_top:vlpf"

FATE_FILTER_PIXFMTS-$(CONFIG_TRANSPOSE_FILTER) += fate-filter-pixfmts-transpose
fate-filter-pixfmts-transpose: CMD = pixfmts "dir=cclock_flip"

FATE_FILTER_PIXFMTS-$(CONFIG_VFLIP_FILTER) += fate-filter-pixfmts-vflip
fate-filter-pixfmts-vflip: CMD = pixfmts

# pixfmts uses video_filter internally and also adds format and scale filters.
FATE_FILTER_PIXFMTS := $(if $(call VIDEO_FILTER, FORMAT SCALE),$(FATE_FILTER_PIXFMTS-yes))

$(FATE_FILTER_PIXFMTS): libavfilter/tests/filtfmts$(EXESUF)
FATE_FILTER_VSYNTH-yes += $(FATE_FILTER_PIXFMTS)

fate-filter-pixfmts: $(FATE_FILTER_PIXFMTS)

FATE_FILTER_VSYNTH-$(call VIDEO_FILTER) += $(FATE_FILTER_VSYNTH_VIDEO_FILTER-yes)
FATE_FILTER_VSYNTH-$(call FRAMECRC, IMAGE2, PGMYUV) += $(FATE_FILTER_VSYNTH_PGMYUV-yes)
$(FATE_FILTER_VSYNTH-yes): $(VREF)
$(FATE_FILTER_VSYNTH-yes): SRC = $(TARGET_PATH)/tests/vsynth1/%02d.pgm

FATE_FFMPEG += $(FATE_FILTER_VSYNTH-yes)

FATE_FILTER_FREI0R-$(call FILTERFRAMECRC, TESTSRC2, FREI0R_FILTER) = fate-filter-frei0r-filter fate-filter-frei0r-filter-unaligned
fate-filter-frei0r-filter: CMD = framecrc -lavfi "testsrc2=r=1:d=5,frei0r=enable=gte(n\,3):filter_name=distort0r"
fate-filter-frei0r-filter-unaligned: CMD = framecrc -lavfi "testsrc2=s=328x240:r=1:d=5,frei0r=filter_name=distort0r"
FATE_FFMPEG += $(FATE_FILTER_FREI0R-yes)

FATE_FILTER_FREI0R_SRC-$(call FILTERFRAMECRC, FREI0R_SRC) = fate-filter-frei0r-source
fate-filter-frei0r-source: CMD = framecrc -lavfi "frei0r_src=200x200:5:onecol0r:1/2/3" -frames:v 5
FATE_FFMPEG += $(FATE_FILTER_FREI0R_SRC-yes)
#
# Metadata tests
#
FILTER_METADATA_COMMAND = probe -of compact=p=0 -show_entries frame=pts:frame_tags -f lavfi

SCENEDETECT_DEPS = LAVFI_INDEV MOVIE_FILTER SELECT_FILTER  \
                   SCALE_FILTER MOV_DEMUXER SVQ3_DECODER ZLIB
FATE_METADATA_FILTER-$(call ALLYES, $(SCENEDETECT_DEPS)) += fate-filter-metadata-scenedetect
fate-filter-metadata-scenedetect: SRC = $(TARGET_SAMPLES)/svq3/Vertical400kbit.sorenson3.mov
fate-filter-metadata-scenedetect: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;movie='$(SRC)',select=gt(scene\,.25)"

define FATE_SCENEDETECT_PIXFMT
FATE_METADATA_FILTER-$$(call ALLYES, $$(SCENEDETECT_DEPS) FORMAT_FILTER) += fate-filter-metadata-scenedetect-$(1)
fate-filter-metadata-scenedetect-$(1): SRC = $$(TARGET_SAMPLES)/svq3/Vertical400kbit.sorenson3.mov
fate-filter-metadata-scenedetect-$(1): CMD = probe -of compact=p=0 -show_entries frame=pts,pix_fmt:frame_tags -f lavfi "sws_flags=+accurate_rnd+bitexact;movie='$$(SRC)',format=$(1),select=gt(scene\,.25)"
endef

$(foreach FMT,gray10le rgb48le rgb48be yuv422p10be yuv422p10le yuv444p16le,$(eval $(call FATE_SCENEDETECT_PIXFMT,$(FMT))))

SCDET_DEPS = LAVFI_INDEV MOVIE_FILTER SCDET_FILTER SCALE_FILTER \
                   MOV_DEMUXER SVQ3_DECODER ZLIB
FATE_METADATA_FILTER-$(call ALLYES, $(SCDET_DEPS)) += fate-filter-metadata-scdet
fate-filter-metadata-scdet: SRC = $(TARGET_SAMPLES)/svq3/Vertical400kbit.sorenson3.mov
fate-filter-metadata-scdet: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;movie='$(SRC)',scdet=s=1"

CROPDETECT_DEPS = LAVFI_INDEV MOVIE_FILTER MOVIE_FILTER MESTIMATE_FILTER CROPDETECT_FILTER \
                  SCALE_FILTER MOV_DEMUXER H264_DECODER
FATE_METADATA_FILTER-$(call ALLYES, $(CROPDETECT_DEPS)) += fate-filter-metadata-cropdetect
fate-filter-metadata-cropdetect: SRC = $(TARGET_SAMPLES)/filter/cropdetect.mp4
fate-filter-metadata-cropdetect: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;movie='$(SRC)',cropdetect=max_outliers=3"
FATE_METADATA_FILTER-$(call ALLYES, $(CROPDETECT_DEPS) MPEG4_DECODER) += fate-filter-metadata-cropdetect1
fate-filter-metadata-cropdetect1: SRC = $(TARGET_SAMPLES)/filter/cropdetect1.mp4
fate-filter-metadata-cropdetect1: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;movie='$(SRC)',mestimate,cropdetect=mode=mvedges,metadata=mode=print"
FATE_METADATA_FILTER-$(call ALLYES, $(CROPDETECT_DEPS)) += fate-filter-metadata-cropdetect2
fate-filter-metadata-cropdetect2: SRC = $(TARGET_SAMPLES)/filter/cropdetect2.mp4
fate-filter-metadata-cropdetect2: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;movie='$(SRC)',mestimate,cropdetect=mode=mvedges,metadata=mode=print"

IDET_DEPS = FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER WEAVE_FILTER CONCAT_FILTER CROP_FILTER FORMAT_FILTER SCALE_FILTER IDET_FILTER
FATE_FILTER_FFPROBE-$(call ALLYES, $(IDET_DEPS)) += fate-filter-metadata-idet
fate-filter-metadata-idet: CMD = $(FILTER_METADATA_COMMAND) "testsrc2=s=720x288:r=50:d=0.4,weave[a];testsrc2=s=720x288:r=50:d=0.4,weave=bottom[b];testsrc2=s=720x576:r=25:d=0.4[c];[a][b][c]concat=n=3,format=yuv422p10le,crop=720:575:0:0,format=yuv422p10,idet"

CORR_DEPS = FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER FORMAT_FILTER CORR_FILTER
FATE_FILTER_FFPROBE-$(call ALLYES, $(CORR_DEPS) TESTSRC2_FILTER SCALE_FILTER NEGATE_FILTER) += $(addprefix fate-filter-metadata-corr-, gbrp yuv444p16)
FATE_FILTER_FFPROBE-$(call ALLYES, $(CORR_DEPS) NULLSRC_FILTER GEQ_FILTER) += fate-filter-metadata-corr-gray
fate-filter-metadata-corr-%: CMD = $(FILTER_METADATA_COMMAND) "$(call FATE_TSRC2,$(call FATE_TARGET_WORD,5))[a];$(call FATE_TSRC2,$(call FATE_TARGET_WORD,5)),negate$(NEG)[b];[a][b]corr"
fate-filter-metadata-corr-gbrp: NEG = =components=r
# 2 then 6 of 8 rows flipped in the second input, for correlations of 0.5 and -0.5
CORR_GRAY_SRC = nullsrc=s=8x8:r=5:d=0.4,format=gray
fate-filter-metadata-corr-gray: CMD = $(FILTER_METADATA_COMMAND) "$(CORR_GRAY_SRC),geq=lum=255*mod(X\,2)[a];$(CORR_GRAY_SRC),geq=lum=255*mod(X+lt(Y\,2+4*N)\,2)[b];[a][b]corr"
# flat planes score 0, and blue scores exactly -0.5 with samples that differ by 1
CORR_GBRP16_SRC = nullsrc=s=15x15:r=1:d=1,format=gbrp16
FATE_FILTER_FFPROBE-$(call ALLYES, $(CORR_DEPS) NULLSRC_FILTER GEQ_FILTER) += fate-filter-metadata-corr-gbrp16
fate-filter-metadata-corr-gbrp16: CMD = $(FILTER_METADATA_COMMAND) "$(CORR_GBRP16_SRC),geq=r=X*4369:g=40000:b=65534+not(mod(X\,3))[a];$(CORR_GBRP16_SRC),geq=r=60000:g=60000:b=65534+eq(mod(X\,3)\,2)[b];[a][b]corr"

FREEZEDETECT_DEPS = LAVFI_INDEV MPTESTSRC_FILTER SCALE_FILTER FREEZEDETECT_FILTER
FATE_METADATA_FILTER-$(call ALLYES, $(FREEZEDETECT_DEPS)) += fate-filter-metadata-freezedetect
fate-filter-metadata-freezedetect: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;mptestsrc=r=25:d=10:m=51,freezedetect"

SIGNALSTATS_DEPS = LAVFI_INDEV COLOR_FILTER SCALE_FILTER SIGNALSTATS_FILTER
FATE_METADATA_FILTER-$(call ALLYES, $(SIGNALSTATS_DEPS)) += fate-filter-metadata-signalstats-yuv420p fate-filter-metadata-signalstats-yuv420p10
fate-filter-metadata-signalstats-yuv420p: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;color=white:duration=1:r=1,signalstats"
fate-filter-metadata-signalstats-yuv420p10: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;color=white:duration=1:r=1,format=yuv420p10le,signalstats"

FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER NULLSRC_FILTER FORMAT_FILTER GEQ_FILTER SIGNALSTATS_FILTER) += fate-filter-metadata-signalstats-tout fate-filter-metadata-signalstats-tout10 fate-filter-metadata-signalstats-tout16
fate-filter-metadata-signalstats-tout: CMD = probe -of compact=p=0 -show_entries frame_tags=lavfi.signalstats.TOUT -f lavfi "nullsrc=s=64x48:r=1:d=1,format=yuv420p,geq=lum=40+2*eq(mod(Y\,4)\,2)+eq(mod(Y\,4)\,1)*if(lt(X\,26)\,8\,7):cb=128:cr=128,signalstats=stat=tout"
fate-filter-metadata-signalstats-tout10: CMD = probe -of compact=p=0 -show_entries frame_tags=lavfi.signalstats.TOUT -f lavfi "nullsrc=s=64x48:r=1:d=1,format=yuv420p10,geq=lum=160+8*eq(mod(Y\,4)\,2)+eq(mod(Y\,4)\,1)*if(lt(X\,26)\,32\,31):cb=512:cr=512,signalstats=stat=tout"
fate-filter-metadata-signalstats-tout16: CMD = probe -of compact=p=0 -show_entries frame_tags=lavfi.signalstats.TOUT -f lavfi "nullsrc=s=64x48:r=1:d=1,format=yuv420p16,geq=lum=10240+512*eq(mod(Y\,4)\,2)+eq(mod(Y\,4)\,1)*if(lt(X\,26)\,2048\,2047):cb=32768:cr=32768,signalstats=stat=tout"

# flat planes score close to 2*a*b/(a*a+b*b)
SSIM360_SRC = nullsrc=s=128x64:r=1:d=1,format=$(1),geq=r=$(2):g=$(2):b=$(2)
SSIM360_DEPS = FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER NULLSRC_FILTER FORMAT_FILTER GEQ_FILTER SSIM360_FILTER
FATE_FILTER_FFPROBE-$(call ALLYES, $(SSIM360_DEPS)) += fate-filter-metadata-ssim360-tape8 fate-filter-metadata-ssim360-tape16
fate-filter-metadata-ssim360-tape8: REF = $(SRC_PATH)/tests/ref/fate/filter-metadata-ssim360-tape16
fate-filter-metadata-ssim360-tape8:  CMD = $(FILTER_METADATA_COMMAND) "$(call SSIM360_SRC,gbrp,240)[a];$(call SSIM360_SRC,gbrp,160)[b];[a][b]ssim360=use_tape=1"
fate-filter-metadata-ssim360-tape16: CMD = $(FILTER_METADATA_COMMAND) "$(call SSIM360_SRC,gbrp16,60000)[a];$(call SSIM360_SRC,gbrp16,40000)[b];[a][b]ssim360=use_tape=1"

SILENCEDETECT_DEPS = LAVFI_INDEV AMOVIE_FILTER TTA_DEMUXER TTA_DECODER SILENCEDETECT_FILTER
FATE_METADATA_FILTER-$(call ALLYES, $(SILENCEDETECT_DEPS)) += fate-filter-metadata-silencedetect
fate-filter-metadata-silencedetect: SRC = $(TARGET_SAMPLES)/lossless-audio/inside.tta
fate-filter-metadata-silencedetect: CMD = $(FILTER_METADATA_COMMAND) "amovie='$(SRC)',silencedetect=n=-33.5dB:d=0.2"

EBUR128_METADATA_DEPS = LAVFI_INDEV AMOVIE_FILTER FLAC_DEMUXER FLAC_DECODER ARESAMPLE_FILTER EBUR128_FILTER
FATE_METADATA_FILTER-$(call ALLYES, $(EBUR128_METADATA_DEPS)) += fate-filter-metadata-ebur128
fate-filter-metadata-ebur128: SRC = $(TARGET_SAMPLES)/filter/seq-3341-7_seq-3342-5-24bit.flac
fate-filter-metadata-ebur128: CMD = $(FILTER_METADATA_COMMAND) "amovie='$(SRC)',ebur128=peak=sample:metadata=1"

EBUR128_HEIGHT_DEPS = FFPROBE LAVFI_INDEV AEVALSRC_FILTER ARESAMPLE_FILTER EBUR128_FILTER
FATE_FILTER_FFPROBE-$(call ALLYES, $(EBUR128_HEIGHT_DEPS)) += fate-filter-metadata-ebur128-height
fate-filter-metadata-ebur128-height: CMD = $(FILTER_METADATA_COMMAND) "aevalsrc=0.12589*sin(2*PI*997*t):channel_layout=TBL:sample_rate=48000:duration=0.4,ebur128=metadata=1"

FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER BBOX_FILTER) += fate-filter-metadata-bbox-yuv420p
fate-filter-metadata-bbox-yuv420p: CMD = $(FILTER_METADATA_COMMAND) "testsrc2=s=64x48:r=5:d=0.2,bbox=min_val=100"
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER FORMAT_FILTER SCALE_FILTER BBOX_FILTER) += fate-filter-metadata-bbox-gray16
fate-filter-metadata-bbox-gray16: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;testsrc2=s=64x48:r=5:d=0.2,format=yuv420p,scale,format=gray16,bbox=min_val=40000"

FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER BITPLANENOISE_FILTER) += fate-filter-metadata-bitplanenoise-yuv420p
fate-filter-metadata-bitplanenoise-yuv420p: CMD = $(FILTER_METADATA_COMMAND) "testsrc2=s=64x48:r=5:d=0.4,bitplanenoise"
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER SCALE_FILTER FORMAT_FILTER BITPLANENOISE_FILTER) += fate-filter-metadata-bitplanenoise-gbrp12
fate-filter-metadata-bitplanenoise-gbrp12: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;testsrc2=s=64x48:r=5:d=0.4,format=yuv420p,scale,format=gbrp12,bitplanenoise=bitplane=4"

FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER BLACKFRAME_FILTER) += fate-filter-metadata-blackframe-testsrc2
fate-filter-metadata-blackframe-testsrc2: CMD = $(FILTER_METADATA_COMMAND) "testsrc2=s=64x48:r=5:d=0.2,blackframe=amount=10:threshold=100"
FATE_FILTER_FFPROBE-$(call ALLYES, FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER COLOR_FILTER BLACKFRAME_FILTER) += fate-filter-metadata-blackframe-black
fate-filter-metadata-blackframe-black: CMD = $(FILTER_METADATA_COMMAND) "color=black:s=64x48:r=5:d=0.2,blackframe"

BLACKDETECT_DEPS = FFPROBE LAVFI_INDEV WRAPPED_AVFRAME_DECODER TESTSRC2_FILTER COLOR_FILTER CONCAT_FILTER SCALE_FILTER FORMAT_FILTER BLACKDETECT_FILTER
FATE_FILTER_FFPROBE-$(call ALLYES, $(BLACKDETECT_DEPS)) += $(addprefix fate-filter-metadata-blackdetect-, yuv420p yuv420p10 alpha)
fate-filter-metadata-blackdetect-yuv420p:   CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;color=black:s=64x48:r=5:d=0.6[a];testsrc2=s=64x48:r=5:d=0.4[b];[a][b]concat=n=2:v=1:a=0,blackdetect"
fate-filter-metadata-blackdetect-yuv420p10: CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;color=0x282828:s=64x48:r=5:d=0.4,format=yuv420p10[a];testsrc2=s=64x48:r=5:d=0.4,format=yuv420p10[b];[a][b]concat=n=2:v=1:a=0,blackdetect=pix_th=0.2"
fate-filter-metadata-blackdetect-alpha:     CMD = $(FILTER_METADATA_COMMAND) "sws_flags=+accurate_rnd+bitexact;color=c=white@0:s=64x48:r=5:d=0.8,format=yuva420p[a];testsrc2=s=64x48:r=5:d=0.4,format=yuva420p[b];[a][b]concat=n=2:v=1:a=0,blackdetect=alpha=1"

READVITC_METADATA_DEPS = LAVFI_INDEV MOVIE_FILTER \
                         AVI_DEMUXER FFVHUFF_DECODER READVITC_FILTER
FATE_METADATA_FILTER-$(call ALLYES, $(READVITC_METADATA_DEPS)) += fate-filter-metadata-readvitc-def
fate-filter-metadata-readvitc-def: SRC = $(TARGET_SAMPLES)/filter/sample-vitc.avi
fate-filter-metadata-readvitc-def: CMD = $(FILTER_METADATA_COMMAND) "movie='$(SRC)',readvitc"

FATE_METADATA_FILTER-$(call ALLYES, $(READVITC_METADATA_DEPS)) += fate-filter-metadata-readvitc-thr
fate-filter-metadata-readvitc-thr: SRC = $(TARGET_SAMPLES)/filter/sample-vitc.avi
fate-filter-metadata-readvitc-thr: CMD = $(FILTER_METADATA_COMMAND) "movie='$(SRC)',readvitc=thr_b=0.3:thr_w=0.5"

AVF_PHASE_METER_DEPS = FFPROBE LAVFI_INDEV AMOVIE_FILTER FLAC_DEMUXER FLAC_DECODER SINE_FILTER APHASEMETER_FILTER ARESAMPLE_FILTER
FATE_METADATA_FILTER-$(call ALLYES, $(AVF_PHASE_METER_DEPS)) += fate-filter-metadata-avf-aphase-meter-mono
fate-filter-metadata-avf-aphase-meter-mono: CMD = $(FILTER_METADATA_COMMAND) sine="frequency=1000:sample_rate=48000:duration=1,aphasemeter=video=0"

FATE_METADATA_FILTER-$(call ALLYES, $(AVF_PHASE_METER_DEPS)) += fate-filter-metadata-avf-aphase-meter-out-of-phase
fate-filter-metadata-avf-aphase-meter-out-of-phase: SRC = $(TARGET_SAMPLES)/filter/out-of-phase-1000hz.flac
fate-filter-metadata-avf-aphase-meter-out-of-phase: CMD = $(FILTER_METADATA_COMMAND) "amovie='$(SRC)',aphasemeter=video=0"

FATE_FILTER_SAMPLES-$(call TRANSCODE, RAWVIDEO H264, MOV, ARESAMPLE_FILTER  AAC_FIXED_DECODER) += fate-filter-meta-4560-rotate0
fate-filter-meta-4560-rotate0: CMD = transcode "mov -display_rotation:v:0 0" $(TARGET_SAMPLES)/filter/sample-in-issue-505.mov mov "-c copy" "-af aresample" "" "" "-flags +bitexact -c:a aac_fixed"

FATE_FILTER_CMP_METADATA-$(CONFIG_BLOCKDETECT_FILTER) += fate-filter-refcmp-blockdetect-yuv
fate-filter-refcmp-blockdetect-yuv: CMD = cmp_metadata blockdetect yuv420p 0.015

FATE_FILTER_CMP_METADATA-$(CONFIG_BLURDETECT_FILTER) += fate-filter-refcmp-blurdetect-yuv
fate-filter-refcmp-blurdetect-yuv: CMD = cmp_metadata blurdetect yuv420p 0.015

FATE_FILTER_CMP_METADATA-$(CONFIG_BLURDETECT_FILTER) += fate-filter-refcmp-blurdetect-blocks
fate-filter-refcmp-blurdetect-blocks: CMD = cmp_metadata blurdetect=block_width=75:block_height=50:planes=7 yuv420p 0.015

FATE_FILTER_CMP_METADATA-$(call ALLYES, BLURDETECT_FILTER CROP_FILTER) += fate-filter-refcmp-blurdetect-chroma-blocks
fate-filter-refcmp-blurdetect-chroma-blocks: CMD = cmp_metadata crop=287:31:0:0:exact=1,blurdetect=block_width=32:block_height=32:planes=6 yuv420p 0.015

# 10 brighter with every frame (40 at 10 bits) scores 10
FATE_FILTER_CMP_METADATA-$(call ALLYES, GEQ_FILTER VMAFMOTION_FILTER) += fate-filter-refcmp-vmafmotion-step-yuv420p
fate-filter-refcmp-vmafmotion-step-yuv420p: CMD = cmp_metadata "geq=100+10*N:128:128,vmafmotion" yuv420p
FATE_FILTER_CMP_METADATA-$(call ALLYES, GEQ_FILTER SCALE_FILTER VMAFMOTION_FILTER) += fate-filter-refcmp-vmafmotion-step-yuv420p10
fate-filter-refcmp-vmafmotion-step-yuv420p10: CMD = cmp_metadata "geq=400+40*N:512:512,vmafmotion" yuv420p10le,scale,format=yuv420p10

FATE_FILTER_CMP_METADATA-$(CONFIG_VMAFMOTION_FILTER) += fate-filter-refcmp-vmafmotion-yuv
fate-filter-refcmp-vmafmotion-yuv: CMD = cmp_metadata vmafmotion yuv420p 0.015

FATE_FILTER_CMP_METADATA-$(CONFIG_SITI_FILTER) += fate-filter-refcmp-siti-yuv
fate-filter-refcmp-siti-yuv: CMD = cmp_metadata siti yuv420p 0.015

FATE_FILTER-$(call ALLYES, TESTSRC2_FILTER FORMAT_FILTER METADATA_FILTER WRAPPED_AVFRAME_ENCODER \
                           NULL_MUXER PIPE_PROTOCOL) += $(FATE_FILTER_CMP_METADATA-yes)

REFCMP_METADATA_DEPS = TESTSRC2_FILTER FORMAT_FILTER SPLIT_FILTER METADATA_FILTER \
                       WRAPPED_AVFRAME_ENCODER NULL_MUXER PIPE_PROTOCOL

FATE_FILTER_REFCMP_METADATA-$(call ALLYES, PSNR_FILTER SCALE_FILTER) += fate-filter-refcmp-psnr-rgb
fate-filter-refcmp-psnr-rgb: CMD = refcmp_metadata psnr rgb24 0.002

FATE_FILTER_REFCMP_METADATA-$(CONFIG_PSNR_FILTER) += fate-filter-refcmp-psnr-yuv
fate-filter-refcmp-psnr-yuv: CMD = refcmp_metadata psnr yuv422p 0.0015

FATE_FILTER_REFCMP_METADATA-$(call ALLYES, PSNR_FILTER VIGNETTE_FILTER) += fate-filter-vignette-wavelet fate-filter-vignette-wavelet-decimated
fate-filter-vignette-wavelet:           CMD = refcmp_metadata psnr yuv420p 0.005 "vignette=angle=PI/2*0.8,vignette=angle=PI/2*0.8:mode=wavelet"
fate-filter-vignette-wavelet-decimated: CMD = refcmp_metadata psnr yuv420p 0.005 "vignette=angle=PI/2*0.8,vignette=angle=PI/2*0.8:mode=wavelet:decimated=1"

FATE_FILTER_REFCMP_METADATA-$(call ALLYES, SSIM_FILTER SCALE_FILTER) += fate-filter-refcmp-ssim-rgb
fate-filter-refcmp-ssim-rgb: CMD = refcmp_metadata ssim rgb24 0.015

FATE_FILTER_REFCMP_METADATA-$(CONFIG_SSIM_FILTER) += fate-filter-refcmp-ssim-yuv
fate-filter-refcmp-ssim-yuv: CMD = refcmp_metadata ssim yuv422p 0.015

FATE_FILTER_REFCMP_METADATA-$(CONFIG_VIF_FILTER) += fate-filter-refcmp-vif-yuv420p
fate-filter-refcmp-vif-yuv420p: CMD = refcmp_metadata vif yuv420p 0.002

FATE_FILTER_REFCMP_METADATA-$(call ALLYES, SCALE_FILTER VIF_FILTER) += fate-filter-refcmp-vif-yuv420p10
fate-filter-refcmp-vif-yuv420p10: CMD = refcmp_metadata vif yuv420p10le,scale,format=yuv420p10 0.002

# identical inputs score 1
FATE_FILTER-$(call ALLYES, $(REFCMP_METADATA_DEPS) NULL_FILTER VIF_FILTER) += fate-filter-refcmp-vif-identical
fate-filter-refcmp-vif-identical: CMD = refcmp_metadata vif yuv420p 0.0001 null

FATE_FILTER_REFCMP_METADATA-$(call ALLYES, XPSNR_FILTER SCALE_FILTER) += fate-filter-refcmp-xpsnr-rgb
fate-filter-refcmp-xpsnr-rgb: CMD = refcmp_metadata xpsnr rgb24 0.002

FATE_FILTER_REFCMP_METADATA-$(CONFIG_XPSNR_FILTER) += fate-filter-refcmp-xpsnr-yuv
fate-filter-refcmp-xpsnr-yuv: CMD = refcmp_metadata xpsnr yuv422p 0.0015

FATE_FILTER-$(call ALLYES, $(REFCMP_METADATA_DEPS) AVGBLUR_FILTER) += $(FATE_FILTER_REFCMP_METADATA-yes)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC SCALE PREMULTIPLY, LAVFI_INDEV) += fate-filter-scale-premultiply
fate-filter-scale-premultiply: CMD = framecrc -auto_conversion_filters -lavfi "testsrc,format=rgba,setparams=alpha_mode=premultiplied,format=rgba:alpha_modes=straight" -frames:v 10

# the alpha input scales the main one, as in the expressions
PREMULTIPLY_SRC = nullsrc=s=16x16:r=1:d=1,format=gray16,setrange=full,geq=lum=$(1)*65535/15
FATE_PREMULTIPLY = fate-filter-premultiply-two-input fate-filter-premultiply-two-input-expr
$(FATE_PREMULTIPLY): CMD = framecrc -lavfi "$(call PREMULTIPLY_SRC,X)[a];$(call PREMULTIPLY_SRC,Y)[b];[a][b]$(FILTER),scale" -pix_fmt gray16le
$(FATE_PREMULTIPLY): REF = $(SRC_PATH)/tests/ref/fate/filter-premultiply-two-input
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT SETRANGE GEQ PREMULTIPLY SCALE) += fate-filter-premultiply-two-input
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT SETRANGE GEQ BLEND SCALE) += fate-filter-premultiply-two-input-expr
fate-filter-premultiply-two-input:      FILTER = premultiply
fate-filter-premultiply-two-input-expr: FILTER = blend=all_expr=(A*B+32768)/65536

FATE_UNPREMULTIPLY = fate-filter-unpremultiply-two-input fate-filter-unpremultiply-two-input-expr
$(FATE_UNPREMULTIPLY): CMD = framecrc -lavfi "$(call PREMULTIPLY_SRC,X)[a];$(call PREMULTIPLY_SRC,Y)[b];[a][b]$(FILTER),scale" -pix_fmt gray16le
$(FATE_UNPREMULTIPLY): REF = $(SRC_PATH)/tests/ref/fate/filter-unpremultiply-two-input
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT SETRANGE GEQ UNPREMULTIPLY SCALE) += fate-filter-unpremultiply-two-input
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT SETRANGE GEQ BLEND SCALE) += fate-filter-unpremultiply-two-input-expr
fate-filter-unpremultiply-two-input:      FILTER = unpremultiply
fate-filter-unpremultiply-two-input-expr: FILTER = blend=all_expr=if(between(B\,1\,65534)\,min(A*65535/B\,65535)\,A)

FATE_FILTER-$(call FILTERFRAMECRC, COLOR XFADE FORMAT) += fate-filter-xfade-slideleft
fate-filter-xfade-slideleft: CMD = framecrc -filter_complex "color=c=red:s=8x8:r=8:d=4,format=yuv444p[a];color=c=0x0000ff:s=8x8:r=8:d=4,format=yuv444p[b];[a][b]xfade=transition=slideleft:offset=1:duration=2"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR XFADE FORMAT) += fate-filter-xfade-slideup
fate-filter-xfade-slideup: CMD = framecrc -filter_complex "color=c=red:s=8x8:r=8:d=4,format=yuv444p[a];color=c=0x0000ff:s=8x8:r=8:d=4,format=yuv444p[b];[a][b]xfade=transition=slideup:offset=1:duration=2"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR XFADE FORMAT) += fate-filter-xfade-revealleft
fate-filter-xfade-revealleft: CMD = framecrc -filter_complex "color=c=red:s=8x8:r=8:d=4,format=yuv444p[a];color=c=0x0000ff:s=8x8:r=8:d=4,format=yuv444p[b];[a][b]xfade=transition=revealleft:offset=1:duration=2"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR XFADE FORMAT) += fate-filter-xfade-revealup
fate-filter-xfade-revealup: CMD = framecrc -filter_complex "color=c=red:s=8x8:r=8:d=4,format=yuv444p[a];color=c=0x0000ff:s=8x8:r=8:d=4,format=yuv444p[b];[a][b]xfade=transition=revealup:offset=1:duration=2"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR XFADE FORMAT) += fate-filter-xfade-squeezeh
fate-filter-xfade-squeezeh: CMD = framecrc -filter_complex "color=c=red:s=8x8:r=8:d=4,format=yuv444p[a];color=c=0x0000ff:s=8x8:r=8:d=4,format=yuv444p[b];[a][b]xfade=transition=squeezeh:offset=1:duration=2"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR XFADE FORMAT) += fate-filter-xfade-squeezev
fate-filter-xfade-squeezev: CMD = framecrc -filter_complex "color=c=red:s=8x8:r=8:d=4,format=yuv444p[a];color=c=0x0000ff:s=8x8:r=8:d=4,format=yuv444p[b];[a][b]xfade=transition=squeezev:offset=1:duration=2"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR XFADE FORMAT SCALE) += fate-filter-xfade-slideup16
fate-filter-xfade-slideup16: CMD = framecrc -filter_complex "color=c=red:s=8x8:r=8:d=4,format=yuv444p16le,scale,format=yuv444p16[a];color=c=0x0000ff:s=8x8:r=8:d=4,format=yuv444p16le,scale,format=yuv444p16[b];[a][b]xfade=transition=slideup:offset=1:duration=2,scale" -pix_fmt yuv444p16le

FATE_FILTER-$(call FILTERFRAMECRC, COLOR XFADE FORMAT) += fate-filter-xfade-duration0
fate-filter-xfade-duration0: CMD = framecrc -filter_complex "color=c=red:s=8x8:r=8:d=4,format=yuv444p[a];color=c=0x0000ff:s=8x8:r=8:d=4,format=yuv444p[b];[a][b]xfade=transition=squeezeh:offset=1:duration=0"

# fade over 1 s at 8 fps, progress is k/8 so the float mix is exact
XFADE_A = testsrc2=s=32x32:r=8:d=2,format=yuv444p
XFADE_B = testsrc2=s=32x32:r=8:d=2,format=yuv444p,negate
# offset counts from the first frame of the first input, and the timestamps
# of the second input do not matter
FATE_XFADE_PTS = fate-filter-xfade-pts-first fate-filter-xfade-pts-both fate-filter-xfade-pts-out
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE SETPTS XFADE) += $(FATE_XFADE_PTS)
fate-filter-xfade-pts-first: CMD = framecrc -lavfi "$(XFADE_A),setpts=PTS+4[a];$(XFADE_B)[b];[a][b]xfade=offset=0.5:duration=1"
fate-filter-xfade-pts-both:  CMD = framecrc -lavfi "$(XFADE_A),setpts=PTS+4[a];$(XFADE_B),setpts=PTS+4[b];[a][b]xfade=offset=0.5:duration=1"
fate-filter-xfade-pts-out:   CMD = framecrc -lavfi "$(XFADE_A)[a];$(XFADE_B)[b];[a][b]xfade=offset=0.5:duration=1,setpts=PTS+4"
fate-filter-xfade-pts-both fate-filter-xfade-pts-out: REF = $(SRC_PATH)/tests/ref/fate/filter-xfade-pts-first

# inputs cropped from wider frames, each with its own linesize
XFADE_CROP = testsrc2=s=192x32:r=8:d=2,format=yuv444p,crop=32:32:48:0$(COPY)[a];testsrc2=s=128x32:r=8:d=2,format=yuv444p,negate,crop=32:32:16:0$(COPY)[b];[a][b]xfade=offset=0.5:duration=1
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE CROP XFADE) += fate-filter-xfade-linesize
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE CROP COPY XFADE) += fate-filter-xfade-linesize-copy
fate-filter-xfade-linesize fate-filter-xfade-linesize-copy: CMD = framecrc -lavfi "$(XFADE_CROP)"
fate-filter-xfade-linesize-copy: COPY = ,copy
fate-filter-xfade-linesize-copy: REF = $(SRC_PATH)/tests/ref/fate/filter-xfade-linesize

# a first input that ends before the offset is followed by the second one
XFADE_A_SHORT = testsrc2=s=32x32:r=8:d=0.5,format=yuv444p
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE XFADE) += fate-filter-xfade-eof-first
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE CONCAT) += fate-filter-xfade-eof-first-concat
fate-filter-xfade-eof-first:        CMD = framecrc -lavfi "$(XFADE_A_SHORT)[a];$(XFADE_B)[b];[a][b]xfade=offset=1:duration=1"
fate-filter-xfade-eof-first-concat: CMD = framecrc -lavfi "$(XFADE_A_SHORT)[a];$(XFADE_B)[b];[a][b]concat"
fate-filter-xfade-eof-first-concat: REF = $(SRC_PATH)/tests/ref/fate/filter-xfade-eof-first

# both inputs start late and the first one ends at the timestamp of its last
# frame; setpts also maps the EOF timestamp, 8 becomes 7
# fps is there so a repeated timestamp would show up as a missing frame
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE SETPTS XFADE FPS) += fate-filter-xfade-eof-shift
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE CONCAT SETPTS) += fate-filter-xfade-eof-shift-concat
fate-filter-xfade-eof-shift:        CMD = framecrc -lavfi "$(XFADE_A_SHORT),setpts=min(PTS+4\,7)[a];$(XFADE_B),setpts=PTS+10[b];[a][b]xfade=offset=1:duration=1,fps=8"
fate-filter-xfade-eof-shift-concat: CMD = framecrc -lavfi "$(XFADE_A_SHORT)[a];$(XFADE_B)[b];[a][b]concat,setpts=PTS+0.5/TB"
fate-filter-xfade-eof-shift-concat: REF = $(SRC_PATH)/tests/ref/fate/filter-xfade-eof-shift

# at 24 fps in time base 1/1000 the first input ends at 83, one tick before
# its last frame plus the rounded duration, and the second input starts there
XFADE_TB_A = testsrc2=s=32x32:r=24,settb=1/1000,trim=end_frame=2,format=yuv444p
XFADE_TB_B = testsrc2=s=32x32:r=24:d=0.5,settb=1/1000,format=yuv444p,negate
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SETTB TRIM FORMAT NEGATE XFADE) += fate-filter-xfade-eof-tb
fate-filter-xfade-eof-tb: CMD = framecrc -lavfi "$(XFADE_TB_A)[a];$(XFADE_TB_B)[b];[a][b]xfade=offset=1:duration=0.5" -fps_mode passthrough -enc_time_base 1:1000

# a second input without frames ends the output at the offset, or where the
# first input ended; fps uses that timestamp for the last frame
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE XFADE TRIM) += fate-filter-xfade-eof-second
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT NEGATE XFADE TRIM FPS) += fate-filter-xfade-eof-both
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT TRIM) += fate-filter-xfade-eof-second-trim
fate-filter-xfade-eof-second:      CMD = framecrc -lavfi "$(XFADE_A)[a];$(XFADE_B),trim=start=5[b];[a][b]xfade=offset=0.5:duration=1"
fate-filter-xfade-eof-both:        CMD = framecrc -lavfi "$(XFADE_A_SHORT)[a];$(XFADE_B),trim=start=5[b];[a][b]xfade=offset=1:duration=1,fps=8"
fate-filter-xfade-eof-second-trim: CMD = framecrc -lavfi "$(XFADE_A),trim=end_frame=4"
fate-filter-xfade-eof-both fate-filter-xfade-eof-second-trim: REF = $(SRC_PATH)/tests/ref/fate/filter-xfade-eof-second

# the variables are per thread, both outputs are equal
XFADE_VARIABLES_IN = testsrc2=s=160x120:r=8:d=1.5,format=yuv444p,split[a][b0];[b0]negate[b];[a][b]xfade=offset=0.25:transition=custom:expr
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SPLIT NEGATE XFADE) += fate-filter-xfade-custom-variables
fate-filter-xfade-custom-variables: CMD = framecrc -filter_complex_threads 5 -lavfi "$(XFADE_VARIABLES_IN)=mod(X+A\,256);$(XFADE_VARIABLES_IN)=0*st(0\,X)+mod(ld(0)+A\,256)"

# without slice threads the slices share the variables
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT SPLIT XFADE) += fate-filter-xfade-custom-serial
fate-filter-xfade-custom-serial: CMD = framecrc -filter_complex_threads 2 -lavfi "testsrc2=s=4x4:r=4:d=1,format=yuv444p,split[a][b];[a][b]xfade=transition=custom:thread_type=0:expr=mod(st(0\,ld(0)+1)\,256)"

# one transition in four directions, all four outputs are equal
XFADE_4WAY_IN  = testsrc2=s=40x32:r=8:d=1.5,scale=flags=accurate_rnd+bitexact,format=$(call FATE_NE,$(FMT)),split[a0][b0];[a0]$(1)[a];[b0]negate,vflip,hflip,$(1)[b];[a][b]xfade=offset=0.25
XFADE_4WAY_OUT = scale,format=$(FMT)
XFADE_4WAY = $(call XFADE_4WAY_IN,null):transition=$(word 1,$(T)),$(XFADE_4WAY_OUT);$\
             $(call XFADE_4WAY_IN,hflip):transition=$(word 2,$(T)),hflip,$(XFADE_4WAY_OUT);$\
             $(call XFADE_4WAY_IN,transpose):transition=$(word 3,$(T)),transpose,$(XFADE_4WAY_OUT);$\
             $(call XFADE_4WAY_IN,transpose=cclock):transition=$(word 4,$(T)),transpose=clock,$(XFADE_4WAY_OUT)
fate-filter-xfade-4way-slide-%:  T = slideleft slideright slideup slidedown
fate-filter-xfade-4way-cover-%:  T = coverleft coverright coverup coverdown
fate-filter-xfade-4way-reveal-%: T = revealleft revealright revealup revealdown
fate-filter-xfade-4way-slice-%:  T = hlslice hrslice vuslice vdslice
FATE_XFADE_4WAY = $(foreach T,slide cover reveal slice,fate-filter-xfade-4way-$(T)-yuv444p fate-filter-xfade-4way-$(T)-gbrp16le)
$(FATE_XFADE_4WAY): FMT = $(call FATE_TARGET_WORD,6)
$(FATE_XFADE_4WAY): CMD = framecrc -filter_complex_threads 2 -lavfi "$(XFADE_4WAY)" -threads 1
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SPLIT NULL HFLIP VFLIP NEGATE TRANSPOSE XFADE) += $(FATE_XFADE_4WAY)

# one transition in two directions, both outputs are equal
XFADE_IN = $(call XFADE_4WAY_IN,$(1)):transition
fate-filter-xfade-2way-squeeze-%: T = squeezev squeezeh
fate-filter-xfade-2way-wipe-%:    T = wiperight wipedown
FATE_XFADE_2WAY = $(foreach T,squeeze wipe,fate-filter-xfade-2way-$(T)-yuv444p fate-filter-xfade-2way-$(T)-gbrp16le)
$(FATE_XFADE_2WAY): FMT = $(call FATE_TARGET_WORD,6)
$(FATE_XFADE_2WAY): CMD = framecrc -lavfi "$(call XFADE_IN,null)=$(word 1,$(T)),$(XFADE_4WAY_OUT);$(call XFADE_IN,transpose)=$(word 2,$(T)),transpose,$(XFADE_4WAY_OUT)"
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SPLIT NULL HFLIP VFLIP NEGATE TRANSPOSE XFADE) += $(FATE_XFADE_2WAY)

# built-in and custom expression, both outputs are equal
fate-filter-xfade-custom-fade-%:     T = fade
fate-filter-xfade-custom-fade-%:     E = A*P+B*(1-P)
fate-filter-xfade-custom-wipeleft-%: T = wipeleft
fate-filter-xfade-custom-wipeleft-%: E = if(gt(X\,floor(W*P))\,B\,A)
fate-filter-xfade-custom-wipeup-%:   T = wipeup
fate-filter-xfade-custom-wipeup-%:   E = if(gt(Y\,floor(H*P))\,B\,A)
FATE_XFADE_CUSTOM = $(foreach T,fade wipeleft wipeup,fate-filter-xfade-custom-$(T)-yuv444p fate-filter-xfade-custom-$(T)-gbrp16le)
$(FATE_XFADE_CUSTOM): FMT = $(call FATE_TARGET_WORD,6)
$(FATE_XFADE_CUSTOM): CMD = framecrc -lavfi "$(call XFADE_IN,null)=$(T),$(XFADE_4WAY_OUT);$(call XFADE_IN,null)=custom:expr=$(E),$(XFADE_4WAY_OUT)"

# flip the picture with a0() to b3(), both outputs are equal
XFADE_FLIP = if(eq(PLANE\,0)\,$(1)0(W-1-X\,Y)\,if(eq(PLANE\,1)\,$(1)1(W-1-X\,Y)\,if(eq(PLANE\,2)\,$(1)2(W-1-X\,Y)\,$(1)3(W-1-X\,Y))))
XFADE_PIXELS_SRC = testsrc2=s=40x32:r=8:d=1.5:alpha=$(1),format=rgba,scale=flags=accurate_rnd+bitexact,format=$(call FATE_NE,$(FMT))
XFADE_PIXELS_IN = $(call XFADE_PIXELS_SRC,80)[a];$(call XFADE_PIXELS_SRC,200),negate,vflip[b];[a][b]xfade=offset=0.25:transition
XFADE_FRAMES = trim=start_frame=3:end_frame=10
FATE_XFADE_PIXELS = $(addprefix fate-filter-xfade-custom-pixels-, yuva444p gbrap16le)
$(FATE_XFADE_PIXELS): FMT = $(call FATE_TARGET_WORD,6)
$(FATE_XFADE_PIXELS): CMD = framecrc -lavfi "$(XFADE_PIXELS_IN)=fade,hflip,$(XFADE_FRAMES),$(XFADE_4WAY_OUT);$(XFADE_PIXELS_IN)=custom:expr=$(call XFADE_FLIP,a)*P+$(call XFADE_FLIP,b)*(1-P),$(XFADE_FRAMES),$(XFADE_4WAY_OUT)"

# The float rounding depends on the platform, so allow a difference of 1 from
# the custom expression. All output samples are 0.
XFADE_MAX = $(if $(findstring 16,$(FMT)),65535,255)
XFADE_BG  = $(if $(findstring 16,$(FMT)),$(1),$(2))
# smoothstep between two edges
XFADE_STEP   = (st(0\,clip(($(3)-$(1))/($(2)-$(1))\,0\,1))*ld(0)*(3-2*ld(0)))
# from B to A along a smooth edge
XFADE_SMOOTH = st(1\,$(call XFADE_STEP,0,1,$(1)))*B+(1-ld(1))*A
# through a third colour, $(1) for A and $(2) for B
XFADE_THIRD  = P*(st(1\,$(call XFADE_STEP,0.8,1,P))*A+(1-ld(1))*$(1))+(1-P)*(st(1\,$(call XFADE_STEP,0.2,1,P))*$(2)+(1-ld(1))*B)
XFADE_SPEED  = st(1\,pow(P\,1+log($(1))))*A+(1-ld(1))*B

fate-filter-xfade-formula-smoothleft-%:  E = $(call XFADE_SMOOTH,1+X/W-2*P)
fate-filter-xfade-formula-smoothright-%: E = $(call XFADE_SMOOTH,1+(W-1-X)/W-2*P)
fate-filter-xfade-formula-smoothup-%:    E = $(call XFADE_SMOOTH,1+Y/H-2*P)
fate-filter-xfade-formula-smoothdown-%:  E = $(call XFADE_SMOOTH,1+(H-1-Y)/H-2*P)
fate-filter-xfade-formula-diagtl-%:      E = $(call XFADE_SMOOTH,1+X/W*Y/H-2*P)
fate-filter-xfade-formula-diagtr-%:      E = $(call XFADE_SMOOTH,1+(W-1-X)/W*Y/H-2*P)
fate-filter-xfade-formula-diagbl-%:      E = $(call XFADE_SMOOTH,1+X/W*(H-1-Y)/H-2*P)
fate-filter-xfade-formula-diagbr-%:      E = $(call XFADE_SMOOTH,1+(W-1-X)/W*(H-1-Y)/H-2*P)
fate-filter-xfade-formula-vertopen-%:    E = $(call XFADE_SMOOTH,2-abs(2*X/W-1)-2*P)
fate-filter-xfade-formula-vertclose-%:   E = $(call XFADE_SMOOTH,1+abs(2*X/W-1)-2*P)
fate-filter-xfade-formula-horzopen-%:    E = $(call XFADE_SMOOTH,2-abs(2*Y/H-1)-2*P)
fate-filter-xfade-formula-horzclose-%:   E = $(call XFADE_SMOOTH,1+abs(2*Y/H-1)-2*P)
fate-filter-xfade-formula-circleopen-%:  E = $(call XFADE_SMOOTH,1-hypot(X-W/2\,Y-H/2)/hypot(W/2\,H/2)-(P-0.5)*3)
fate-filter-xfade-formula-circleclose-%: E = $(call XFADE_SMOOTH,hypot(X-W/2\,Y-H/2)/hypot(W/2\,H/2)+(0.5-P)*3)
fate-filter-xfade-formula-radial-%:      E = $(call XFADE_SMOOTH,atan2(X-W/2\,Y-H/2)-(P-0.5)*PI*2.5)
fate-filter-xfade-formula-fadeblack-%:   E = $(call XFADE_THIRD,$(BG),$(BG))
fate-filter-xfade-formula-fadeblack-%:   BG = $(call XFADE_BG,0,if(PLANE\,127\,0))
fate-filter-xfade-formula-fadewhite-%:   E = $(call XFADE_THIRD,$(BG),$(BG))
fate-filter-xfade-formula-fadewhite-%:   BG = $(call XFADE_BG,65535,if(PLANE\,127\,255))
fate-filter-xfade-formula-fadegrays-%:   E = $(call XFADE_THIRD,$(call XFADE_BG,floor((a0(X\,Y)+a1(X\,Y)+a2(X\,Y))/3),if(PLANE\,128\,A)),$(call XFADE_BG,floor((b0(X\,Y)+b1(X\,Y)+b2(X\,Y))/3),if(PLANE\,128\,B)))
fate-filter-xfade-formula-fadefast-%:    E = $(call XFADE_SPEED,1+abs(A-B)/$(XFADE_MAX))
fate-filter-xfade-formula-fadeslow-%:    E = $(call XFADE_SPEED,2-abs(A-B)/$(XFADE_MAX))
FATE_XFADE_FORMULA = $(foreach T,smoothleft smoothright smoothup smoothdown diagtl diagtr diagbl diagbr vertopen vertclose horzopen horzclose circleopen circleclose radial fadeblack fadewhite fadegrays fadefast fadeslow,fate-filter-xfade-formula-$(T)-yuv444p fate-filter-xfade-formula-$(T)-gbrp16le)
$(FATE_XFADE_FORMULA): FMT = $(call FATE_TARGET_WORD,6)
$(FATE_XFADE_FORMULA): REF = $(SRC_PATH)/tests/ref/fate/filter-xfade-formula-$(FMT)
$(FATE_XFADE_FORMULA): CMD = framecrc -lavfi "$(call XFADE_IN,null)=$(call FATE_TARGET_WORD,5)[x];$(call XFADE_IN,null)=custom:expr=$(E)[y];[x][y]blend=all_expr=gt(abs(A-B)\,1)*$(XFADE_MAX),$(XFADE_4WAY_OUT)"
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SPLIT NULL HFLIP VFLIP NEGATE XFADE BLEND) += $(FATE_XFADE_FORMULA)

FATE_XFADE_SINGLE = $(foreach T,circlecrop rectcrop distance pixelize wipetl wipetr wipebl wipebr zoomin,fate-filter-xfade-$(T)-yuv444p fate-filter-xfade-$(T)-gbrp16le)
$(FATE_XFADE_SINGLE): FMT = $(call FATE_TARGET_WORD,5)
$(FATE_XFADE_SINGLE): CMD = framecrc -lavfi "$(call XFADE_IN,null)=$(call FATE_TARGET_WORD,4),$(XFADE_4WAY_OUT)"
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SPLIT NULL HFLIP VFLIP NEGATE XFADE) += $(FATE_XFADE_CUSTOM) $(FATE_XFADE_SINGLE)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT HFLIP VFLIP NEGATE TRIM XFADE, SWSCALE_ALPHA) += $(FATE_XFADE_PIXELS)

# percentile 0 and 1 are equal to blend with darken and lighten
XMEDIAN_IN  = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)),46x34,0.6),split=3[a][b0][c0];[b0]hflip,vflip[b];[c0]vflip,negate[c]
XMEDIAN_OUT = scale,format=$(FMT)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SPLIT HFLIP VFLIP NEGATE BLEND XMEDIAN) += $(addprefix fate-filter-xmedian-, min-yuv420p max-yuv420p min-gbrp10le max-gbrp10le)
fate-filter-xmedian-min-%: OPTS = 0
fate-filter-xmedian-min-%: MODE = darken
fate-filter-xmedian-max-%: OPTS = 1
fate-filter-xmedian-max-%: MODE = lighten
fate-filter-xmedian-min-% fate-filter-xmedian-max-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-xmedian-min-% fate-filter-xmedian-max-%: CMD = framecrc -lavfi "$(XMEDIAN_IN);[a][b][c]xmedian=percentile=$(OPTS),$(XMEDIAN_OUT);$(XMEDIAN_IN);[a][b]blend=all_mode=$(MODE)[t];[t][c]blend=all_mode=$(MODE),$(XMEDIAN_OUT)"

# the order of the inputs has no effect, both outputs are equal
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SPLIT HFLIP VFLIP NEGATE XMEDIAN) += $(addprefix fate-filter-xmedian-even-, yuv420p gbrp10le)
fate-filter-xmedian-even-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-xmedian-even-%: IN = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)),46x34,0.6),split=4[a][b0][c0][d0];[b0]hflip[b];[c0]vflip,negate[c];[d0]vflip[d]
fate-filter-xmedian-even-%: CMD = framecrc -lavfi "$(IN);[a][b][c][d]xmedian=inputs=4,$(XMEDIAN_OUT);$(IN);[c][a][d][b]xmedian=inputs=4,$(XMEDIAN_OUT)"

# equal to xmedian on three copies that start one frame apart, delayed to the
# timestamp of the center frame
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SPLIT TRIM SETPTS XMEDIAN TMEDIAN) += $(addprefix fate-filter-tmedian-, yuv420p gbrp10le)
fate-filter-tmedian-%: FMT = $(call FATE_TARGET_WORD,4)
fate-filter-tmedian-%: IN = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)),46x34,1.4)
fate-filter-tmedian-%: CMD = framecrc -lavfi "$(IN),tmedian=radius=1:planes=5,$(XMEDIAN_OUT);$(IN),split=3[a0][b0][c0];[a0]trim=end_frame=5[a];[b0]trim=start_frame=1:end_frame=6,setpts=PTS-STARTPTS[b];[c0]trim=start_frame=2,setpts=PTS-STARTPTS[c];[a][b][c]xmedian=planes=5,setpts=PTS+1,$(XMEDIAN_OUT)"

# equal to crop when nothing is scaled
ZOOMPAN_IN = $(call FATE_TSRC2,$(FMT),64x48,1)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CROP SETPTS FPS TRIM ZOOMPAN) += $(addprefix fate-filter-zoompan-crop-, yuv420p gbrap) fate-filter-zoompan-time
fate-filter-zoompan-crop-%: FMT = $(call FATE_TARGET_WORD,5)
fate-filter-zoompan-crop-%: CMD = framecrc -lavfi "$(ZOOMPAN_IN),zoompan=z=2:x=in*4+frame*2:y=in*2:d=2:s=32x24:fps=5;$(ZOOMPAN_IN),setpts=2*PTS,fps=5,trim=end_frame=10,crop=32:24:trunc(n/2)*4+mod(n\,2)*2:trunc(n/2)*2"
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT CROP ZOOMPAN) += fate-filter-zoompan-previous fate-filter-zoompan-limits
fate-filter-zoompan-previous fate-filter-zoompan-limits fate-filter-zoompan-time: FMT = yuv444p
fate-filter-zoompan-previous: CMD = framecrc -lavfi "$(ZOOMPAN_IN),zoompan=z=if(on\,pzoom\,2):x=px+3:y=py+pduration:d=1:s=32x24:fps=5;$(ZOOMPAN_IN),crop=32:24:3*n+3:n"
fate-filter-zoompan-limits: CMD = framecrc -lavfi "$(ZOOMPAN_IN),zoompan=z=2:x=1000:y=1000:d=1:s=32x24:fps=5;$(ZOOMPAN_IN),crop=32:24:32:24"
fate-filter-zoompan-time: CMD = framecrc -lavfi "$(ZOOMPAN_IN),zoompan=z=2:x=round(ot*10):y=round(it*10):d=2:s=32x24:fps=5;$(ZOOMPAN_IN),setpts=2*PTS,fps=5,trim=end_frame=10,crop=32:24:n*2:trunc(n/2)*2"

# transposing before and after has no effect, both outputs are equal
YAEPBLUR_IN = $(call FATE_TSRC2,$(call FATE_NE,$(FMT)),46x34)
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT TRANSPOSE YAEPBLUR) += $(addprefix fate-filter-yaepblur-, yuv420p gbrp10le)
fate-filter-yaepblur-%: FMT = $(call FATE_TARGET_WORD,4)
fate-filter-yaepblur-%: CMD = framecrc -lavfi "$(YAEPBLUR_IN),yaepblur=planes=5,scale,format=$(FMT);$(YAEPBLUR_IN),transpose,yaepblur=planes=5,transpose,scale,format=$(FMT)"

# the second output is the unchanged input, like the third
FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 SCALE FORMAT SPLIT NULL YAEPBLUR) += fate-filter-yaepblur-shared
fate-filter-yaepblur-shared: CMD = framecrc -lavfi "$(call FATE_TSRC2,yuv420p,46x34),split[a][b];[a]yaepblur=planes=5;[b]null;$(call FATE_TSRC2,yuv420p,46x34)"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT V360 ALPHAEXTRACT) += fate-filter-v360-zero-ray
# The horizontal offset cancels the ray at the center of the right face.
fate-filter-v360-zero-ray: CMD = framecrc -filter_complex "color=s=8x8:r=1:d=1,format=yuva444p,v360=e:c3x2:w=3:h=2:h_offset=-1:alpha_mask=1,alphaextract"

# Top-bottom stereo with an odd view height: the second view has to stay inside
# the chroma planes of the input and of the output frame. With vflip, a row
# written past the end of a plane is in front of the buffer.
FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT V360) += fate-filter-v360-in-tb-odd
fate-filter-v360-in-tb-odd: CMD = framecrc -filter_complex "color=c=red:s=256x38:r=1:d=1,format=yuv420p,v360=e:e:in_stereo=tb:out_stereo=sbs"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT V360 VFLIP) += fate-filter-v360-out-tb-odd
fate-filter-v360-out-tb-odd: CMD = framecrc -filter_complex "color=c=red:s=256x35:r=1:d=1,format=yuv420p,v360=e:e:out_stereo=tb,vflip"

# White has to stay white, the bilinear weights add up to slightly more than 1
FATE_FILTER-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ V360) += fate-filter-v360-linear-white16
fate-filter-v360-linear-white16: CMD = framecrc -filter_complex "nullsrc=s=8x3:r=1:d=1,format=gray16,geq=lum=65535*gte(X\,2),v360=e:e:w=4:h=1:interp=linear"

# One frame per case. Equal checksums are the same picture made in different ways,
# the first one is drawn without v360 where possible.
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CONCAT SETPTS V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, output input layout pad-in pad-out rotate)
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CROP CONCAT SETPTS V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, dfov same same-middle edge pad-barrelsplit interp)
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ CROP CONCAT SETPTS V360, FILE_PROTOCOL) += fate-filter-v360-offset
FATE_V360-$(call FILTERFRAMECRC, COLOR FORMAT SPLIT PAD CONCAT SETPTS V360, FILE_PROTOCOL) += fate-filter-v360-size
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT SENDCMD V360, FILE_PROTOCOL) += fate-filter-v360-commands
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CROP HFLIP VFLIP CONCAT SETPTS V360, FILE_PROTOCOL) += fate-filter-v360-flip
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT TRANSPOSE CONCAT SETPTS V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, transpose transpose-sar)
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT LUT HSTACK VSTACK CONCAT SETPTS V360, FILE_PROTOCOL) += fate-filter-v360-stereo-sbs-tb
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT HSTACK VSTACK CONCAT SETPTS SCALE V360, FILE_PROTOCOL) += fate-filter-v360-stereo-tb-sbs-10bit
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ COLOR ALPHAEXTRACT CONCAT SETPTS SCALE V360, FILE_PROTOCOL) += fate-filter-v360-alpha-mask
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CROP CONCAT SETPTS SCALE V360, FILE_PROTOCOL) += fate-filter-v360-interp-gray16le
FATE_V360-$(call FILTERFRAMECRC, COLOR FORMAT HSTACK V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, in-trans-tb out-trans-sbs)
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ CROP CONCAT SETPTS SCALE V360, FILE_PROTOCOL) += fate-filter-v360-clip
FATE_V360-$(call FILTERFRAMECRC, NULLSRC FORMAT GEQ SPLIT CROP TRANSPOSE CONCAT SETPTS V360, FILE_PROTOCOL) += $(addprefix fate-filter-v360-, in-trans out-trans-fov)

$(FATE_V360-yes): fate-filter-%: tests/data/filtergraphs/%
$(FATE_V360-yes): CMD = framecrc -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/$(@:fate-filter-%=%)

FATE_FILTER-yes += $(FATE_V360-yes)

FATE_FILTER-$(call FILTERFRAMECRC, TESTSRC2 FORMAT V360) += $(addprefix fate-filter-v360-axis-, sg equisolid og)
fate-filter-v360-axis-%: CMD = framecrc -filter_complex "testsrc2=s=31x31:r=1:d=1,format=gbrap,v360=$(call FATE_TARGET_WORD,5):flat:w=1:h=1:interp=near:alpha_mask=1"
fate-filter-v360-axis-%: REF = $(SRC_PATH)/tests/ref/fate/filter-v360-axis

# A 3x2 cubemap puts one sample on each axis, with front and back last.
FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT V360 ALPHAEXTRACT) += fate-filter-v360-fisheye-back
fate-filter-v360-fisheye-back: CMD = framecrc -filter_complex "color=s=8x8:r=1:d=1,format=yuva444p,v360=fisheye:c3x2:w=3:h=2:ih_fov=120:iv_fov=120:alpha_mask=1,alphaextract"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT GEQ V360) += fate-filter-v360-ball-back
fate-filter-v360-ball-back: CMD = framecrc -filter_complex "color=s=9x9:r=1:d=1,format=gray,geq=X+16*Y,v360=ball:c3x2:w=3:h=2"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT V360 ALPHAEXTRACT) += fate-filter-v360-equisolid-fov
# Rounding the FOV scales to float puts the four interior corners outside the disk.
fate-filter-v360-equisolid-fov: CMD = framecrc -filter_complex "color=s=8x8:r=1:d=1,format=yuva444p,v360=e:equisolid:w=5:h=5:h_fov=194.80112:v_fov=350:alpha_mask=1,alphaextract"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT V360 CROP ALPHAEXTRACT) += fate-filter-v360-equisolid-rim
# The squared radius of (191,180) rounds below one; with equisolid input it must still be masked.
fate-filter-v360-equisolid-rim: CMD = framecrc -filter_complex "color=s=8x8:r=1:d=1,format=yuva444p,v360=equisolid:equisolid:w=193:h=193:ih_fov=360:iv_fov=360:h_fov=120:v_fov=360:alpha_mask=1,crop=1:1:191:180,alphaextract"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT V360 ALPHAEXTRACT) += fate-filter-v360-equisolid-mask
# This grid contains points both outside and exactly on the rim (5/13, 12/13).
fate-filter-v360-equisolid-mask: CMD = framecrc -filter_complex "color=s=8x8:r=1:d=1,format=yuva444p,v360=e:equisolid:w=13:h=13:h_fov=120:v_fov=360:alpha_mask=1,alphaextract"

FATE_FILTER-$(call FILTERFRAMECRC, COLOR FORMAT V360 ALPHAEXTRACT) += fate-filter-v360-hequirect-mask
fate-filter-v360-hequirect-mask: CMD = framecrc -filter_complex "color=s=8x8:r=1:d=1,format=yuva444p,v360=he:e:w=360:h=1:alpha_mask=1,alphaextract"

FATE_SAMPLES_FFPROBE += $(FATE_METADATA_FILTER-yes)
FATE_SAMPLES_FFMPEG += $(FATE_FILTER_SAMPLES-yes)
FATE_FFPROBE += $(FATE_FILTER_FFPROBE-yes)
FATE_FFMPEG += $(FATE_FILTER-yes)

FATE-$(CONFIG_AVFILTER) += $(FATE_LIBAVFILTER-yes)

# scale_cuda filter tests (YUV<->RGB color space conversion)
# These require a CUDA capable GPU, so they are only run as part of fate-hw
# or when requested directly with make fate-filter-scale_cuda.
SCALE_CUDA_FILTERS = SCALE_CUDA HWUPLOAD_CUDA HWDOWNLOAD FORMAT TESTSRC2 SETPARAMS CROP

sc_yuv_rgb   = format=$(1),hwupload_cuda,scale_cuda=format=$(2),hwdownload,format=$(2)
sc_rgb_yuv   = format=$(1),hwupload_cuda,scale_cuda=format=$(2):out_range=limited,hwdownload,format=$(2)
sc_roundtrip = format=$(1),hwupload_cuda,scale_cuda=format=$(2),scale_cuda=format=$(3):out_range=limited,hwdownload,format=$(3)

FATE_SCALE_CUDA_YUV_RGB := $(addprefix fate-filter-scale_cuda-, nv12-bgra yuv420p-bgra p010-bgra yuv444p-bgra nv12-rgba)
FATE_SCALE_CUDA_RGB_YUV := $(addprefix fate-filter-scale_cuda-, bgra-nv12 bgra-yuv420p bgra-p010 rgba-nv12)
FATE_SCALE_CUDA_SPECIAL := $(addprefix fate-filter-scale_cuda-, nv12-bgra-bt709 nv12-bgra-full roundtrip-nv12 roundtrip-yuv444p nv12-nv12-scale \
                                                               auto-bgra-nv12 roundtrip-nv12-auto roundtrip-nv12-center \
                                                               crop-nv12-bgra crop-bgra-nv12 crop-chain-nv12-bgra nv12-bgra-full-gbr roundtrip-nv12-bt709)
FATE_SCALE_CUDA_ODD_RGB := $(addprefix fate-filter-scale_cuda-, odd-bgra-nv12 odd-bgra-yuv420p)
FATE_SCALE_CUDA_ODD_YUV := $(addprefix fate-filter-scale_cuda-, odd-nv12-bgra odd-yuv420p-bgra)
FATE_SCALE_CUDA_RESIZE  := $(addprefix fate-filter-scale_cuda-resize-, nv12-bgra-up p010-bgra-down yuv420p-rgba-w \
                                                                      bgra-nv12-down bgra-p010-up bgra-yuv444p-h crop-nv12-bgra)

FATE_SCALE_CUDA := $(FATE_SCALE_CUDA_YUV_RGB) $(FATE_SCALE_CUDA_RGB_YUV) $(FATE_SCALE_CUDA_SPECIAL) \
                   $(FATE_SCALE_CUDA_ODD_RGB) $(FATE_SCALE_CUDA_ODD_YUV) $(FATE_SCALE_CUDA_RESIZE)

FATE_SCALE_CUDA-$(call FILTERFRAMECRC, $(SCALE_CUDA_FILTERS), FFMPEG) := $(FATE_SCALE_CUDA)

$(FATE_SCALE_CUDA-yes): CMD = framecrc -lavfi "testsrc2=s=$(SIZE),$(LAVFI)" -frames:v 5

$(FATE_SCALE_CUDA_YUV_RGB) $(FATE_SCALE_CUDA_RGB_YUV) $(FATE_SCALE_CUDA_SPECIAL) $(FATE_SCALE_CUDA_RESIZE): SIZE = 160x120
$(FATE_SCALE_CUDA_ODD_RGB): SIZE = 161x121
# testsrc2 rounds subsampled YUV sizes down, so crop exactly to 161x121 instead.
$(FATE_SCALE_CUDA_ODD_YUV): SIZE = 162x122

fate-filter-scale_cuda-nv12-bgra:    LAVFI = $(call sc_yuv_rgb,nv12,bgra)
fate-filter-scale_cuda-yuv420p-bgra: LAVFI = $(call sc_yuv_rgb,yuv420p,bgra)
fate-filter-scale_cuda-p010-bgra:    LAVFI = $(call sc_yuv_rgb,p010,bgra)
fate-filter-scale_cuda-yuv444p-bgra: LAVFI = $(call sc_yuv_rgb,yuv444p,bgra)
fate-filter-scale_cuda-nv12-rgba:    LAVFI = $(call sc_yuv_rgb,nv12,rgba)

fate-filter-scale_cuda-bgra-nv12:    LAVFI = $(call sc_rgb_yuv,bgra,nv12)
fate-filter-scale_cuda-bgra-yuv420p: LAVFI = $(call sc_rgb_yuv,bgra,yuv420p)
fate-filter-scale_cuda-bgra-p010:    LAVFI = $(call sc_rgb_yuv,bgra,p010)
fate-filter-scale_cuda-rgba-nv12:    LAVFI = $(call sc_rgb_yuv,rgba,nv12)

fate-filter-scale_cuda-nv12-bgra-bt709: LAVFI = format=nv12,setparams=colorspace=bt709:range=tv,hwupload_cuda,scale_cuda=format=bgra,hwdownload,format=bgra
fate-filter-scale_cuda-nv12-bgra-full: LAVFI = format=bgra,hwupload_cuda,scale_cuda=format=nv12:out_range=full,scale_cuda=format=bgra,hwdownload,format=bgra

fate-filter-scale_cuda-roundtrip-nv12: LAVFI = $(call sc_roundtrip,nv12,bgra,nv12)
fate-filter-scale_cuda-roundtrip-yuv444p: LAVFI = format=bgra,hwupload_cuda,scale_cuda=format=yuv444p:out_range=limited,scale_cuda=format=bgra,hwdownload,format=bgra
fate-filter-scale_cuda-nv12-nv12-scale: LAVFI = format=nv12,hwupload_cuda,scale_cuda=w=320:h=240:format=nv12,hwdownload,format=nv12

# An RGB tag on the input must not leak into the YUV link read by the next instance.
fate-filter-scale_cuda-nv12-bgra-full-gbr: LAVFI = format=bgra,hwupload_cuda,setparams=colorspace=gbr,scale_cuda=format=nv12:out_range=full,scale_cuda=format=bgra,hwdownload,format=bgra
# Without out_range and out_color_matrix, RGB->YUV defaults to BT.601 limited range,
# also when converting back from RGB that was converted from YUV.
fate-filter-scale_cuda-auto-bgra-nv12: LAVFI = format=bgra,hwupload_cuda,scale_cuda=format=nv12,hwdownload,format=nv12
fate-filter-scale_cuda-roundtrip-nv12-auto: LAVFI = format=nv12,hwupload_cuda,scale_cuda=format=bgra,scale_cuda=format=nv12,hwdownload,format=nv12
# Converting to RGB drops the chroma location, so converting back can produce the requested centered chroma.
fate-filter-scale_cuda-roundtrip-nv12-center: LAVFI = format=nv12,setparams=chroma_location=left,hwupload_cuda,scale_cuda=format=bgra,scale_cuda=format=nv12,hwdownload,format=nv12:chroma_locations=center
fate-filter-scale_cuda-roundtrip-nv12-bt709: LAVFI = format=nv12,setparams=colorspace=bt709:range=tv,hwupload_cuda,scale_cuda=format=bgra,scale_cuda=format=nv12:out_color_matrix=bt709:out_range=limited,hwdownload,format=nv12

# Hardware crop keeps the link size, so the visible size is passed explicitly.
fate-filter-scale_cuda-crop-nv12-bgra: LAVFI = format=nv12,hwupload_cuda,crop=96:64:16:8,scale_cuda=96:64:format=bgra,hwdownload,format=bgra
fate-filter-scale_cuda-crop-bgra-nv12: LAVFI = format=bgra,hwupload_cuda,crop=96:64:16:8,scale_cuda=96:64:format=nv12:out_range=limited,hwdownload,format=nv12
# The second crop works within the first, and both together match crop-nv12-bgra.
fate-filter-scale_cuda-crop-chain-nv12-bgra: LAVFI = format=nv12,hwupload_cuda,crop=128:96:8:4,crop=iw*3/4:ih*2/3:8:4,scale_cuda=96:64:format=bgra,hwdownload,format=bgra
fate-filter-scale_cuda-crop-chain-nv12-bgra: REF = $(SRC_PATH)/tests/ref/fate/filter-scale_cuda-crop-nv12-bgra

# Resizing during conversion, in one or both directions.
fate-filter-scale_cuda-resize-nv12-bgra-up:    LAVFI = format=nv12,hwupload_cuda,scale_cuda=240:180:format=bgra,hwdownload,format=bgra
fate-filter-scale_cuda-resize-p010-bgra-down:  LAVFI = format=p010,hwupload_cuda,scale_cuda=80:60:format=bgra:interp_algo=lanczos,hwdownload,format=bgra
fate-filter-scale_cuda-resize-yuv420p-rgba-w:  LAVFI = format=yuv420p,hwupload_cuda,scale_cuda=240:120:format=rgba:interp_algo=bilinear,hwdownload,format=rgba
fate-filter-scale_cuda-resize-bgra-nv12-down:  LAVFI = format=bgra,hwupload_cuda,scale_cuda=80:60:format=nv12:out_range=limited,hwdownload,format=nv12
fate-filter-scale_cuda-resize-bgra-p010-up:    LAVFI = format=bgra,hwupload_cuda,scale_cuda=240:180:format=p010:out_range=limited,hwdownload,format=p010
fate-filter-scale_cuda-resize-bgra-yuv444p-h:  LAVFI = format=bgra,hwupload_cuda,scale_cuda=160:60:format=yuv444p:out_range=limited:interp_algo=nearest,hwdownload,format=yuv444p
fate-filter-scale_cuda-resize-crop-nv12-bgra:  LAVFI = format=nv12,hwupload_cuda,crop=96:64:16:8,scale_cuda=192:128:format=bgra,hwdownload,format=bgra

# A sharp step resized with Lanczos overshoots; limited range high bit depth luma keeps it up to the code maximum.
FATE_SCALE_CUDA_STEP-$(call FILTERFRAMECRC, $(SCALE_CUDA_FILTERS) COLOR HSTACK, FFMPEG) += fate-filter-scale_cuda-resize-step-p010
fate-filter-scale_cuda-resize-step-p010: CMD = framecrc -lavfi "color=black:s=3x4,format=bgra[a];color=white:s=5x4,format=bgra[b];[a][b]hstack,hwupload_cuda,scale_cuda=32:4:format=p010:interp_algo=lanczos:out_range=limited,hwdownload,format=p010" -frames:v 1
FATE_SCALE_CUDA-yes += $(FATE_SCALE_CUDA_STEP-yes)

fate-filter-scale_cuda-odd-bgra-nv12:    LAVFI = $(call sc_rgb_yuv,bgra,nv12)
fate-filter-scale_cuda-odd-bgra-yuv420p: LAVFI = $(call sc_rgb_yuv,bgra,yuv420p)
fate-filter-scale_cuda-odd-nv12-bgra:    LAVFI = format=nv12,crop=161:121:0:0:exact=1,hwupload_cuda,scale_cuda=format=bgra,hwdownload,format=bgra
fate-filter-scale_cuda-odd-yuv420p-bgra: LAVFI = format=yuv420p,crop=161:121:0:0:exact=1,hwupload_cuda,scale_cuda=format=bgra,hwdownload,format=bgra

FATE_HW-yes += $(FATE_SCALE_CUDA-yes)

$(FATE_SCALE_CUDA-yes): $(FFMPEG)

fate-filter-scale_cuda: $(FATE_SCALE_CUDA-yes)

fate-vfilter: $(FATE_FILTER-yes) $(FATE_FILTER_SAMPLES-yes) $(FATE_FILTER_VSYNTH-yes) $(FATE_LIBAVFILTER-yes)

fate-filter: fate-afilter fate-vfilter $(FATE_METADATA_FILTER-yes) $(FATE_FILTER_FFPROBE-yes)
