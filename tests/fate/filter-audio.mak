FATE_AFILTER-$(call FILTERDEMDECENCMUX, ADELAY ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-adelay
fate-filter-adelay: tests/data/asynth-44100-2.wav
fate-filter-adelay: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-adelay: CMD = framecrc -i $(SRC) -af aresample,adelay=42,aresample

FATE_AFILTER-$(call FILTERDEMDECENCMUX, AECHO ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-aecho
fate-filter-aecho: tests/data/asynth-44100-2.wav
fate-filter-aecho: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-aecho: CMD = framecrc -i $(SRC) -af aresample,aecho=0.5:0.5:32:0.5,aresample

FATE_FILTER_AEMPHASIS += fate-filter-aemphasis-50fm
fate-filter-aemphasis-50fm: tests/data/asynth-44100-2.wav
fate-filter-aemphasis-50fm: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-aemphasis-50fm: CMD = framecrc -i $(SRC) -af aresample,aemphasis=1:5:reproduction:50fm,aresample

FATE_FILTER_AEMPHASIS += fate-filter-aemphasis-75kf
fate-filter-aemphasis-75kf: tests/data/asynth-44100-2.wav
fate-filter-aemphasis-75kf: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-aemphasis-75kf: CMD = framecrc -i $(SRC) -af aresample,aemphasis=2:8:reproduction:75kf,aresample

FATE_AFILTER-$(call FILTERDEMDECENCMUX, AEMPHASIS ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += $(FATE_FILTER_AEMPHASIS)

FATE_FILTER_AFADE += fate-filter-afade-qsin
fate-filter-afade-qsin: tests/data/asynth-44100-2.wav
fate-filter-afade-qsin: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-afade-qsin: CMD = framecrc -i $(SRC) -af afade=t=in:ss=0:d=2:curve=qsin

FATE_FILTER_AFADE += fate-filter-afade-iqsin
fate-filter-afade-iqsin: tests/data/asynth-44100-2.wav
fate-filter-afade-iqsin: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-afade-iqsin: CMD = framecrc -i $(SRC) -af afade=t=in:ss=0:d=2:curve=iqsin

FATE_FILTER_AFADE += fate-filter-afade-esin
fate-filter-afade-esin: tests/data/asynth-44100-2.wav
fate-filter-afade-esin: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-afade-esin: CMD = framecrc -i $(SRC) -af afade=t=in:ss=0:d=2:curve=esin

FATE_FILTER_AFADE += fate-filter-afade-hsin
fate-filter-afade-hsin: tests/data/asynth-44100-2.wav
fate-filter-afade-hsin: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-afade-hsin: CMD = framecrc -i $(SRC) -af afade=t=in:ss=0:d=2:curve=hsin

FATE_FILTER_AFADE += fate-filter-afade-exp
fate-filter-afade-exp: tests/data/asynth-44100-2.wav
fate-filter-afade-exp: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-afade-exp: CMD = framecrc -i $(SRC) -af afade=t=in:ss=0:d=2:curve=exp

FATE_FILTER_AFADE += fate-filter-afade-log
fate-filter-afade-log: tests/data/asynth-44100-2.wav
fate-filter-afade-log: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-afade-log: CMD = framecrc -i $(SRC) -af afade=t=in:ss=1:d=2.5:curve=log

FATE_AFILTER-$(call FILTERDEMDECENCMUX, AFADE, WAV, PCM_S16LE, PCM_S16LE, WAV) += $(FATE_FILTER_AFADE)

FATE_FILTER_ACROSSFADE-$(call FRAMECRC) += fate-filter-acrossfade
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, ACROSSFADE, WAV, PCM_S16LE, PCM_S16LE, WAV) += $(FATE_FILTER_ACROSSFADE-yes)
fate-filter-acrossfade: tests/data/asynth-44100-2.wav
fate-filter-acrossfade: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-acrossfade: SRC2 = $(TARGET_SAMPLES)/audio-reference/luckynight_2ch_44kHz_s16.wav
fate-filter-acrossfade: SRC3 = $(TARGET_SAMPLES)/audio-reference/chorusnoise_2ch_44kHz_s16.wav
fate-filter-acrossfade: CMD = framecrc -i $(SRC) -i $(SRC2) -i $(SRC3) -filter_complex acrossfade=n=3:d=2:c1=log:c2=exp

FATE_AFILTER-$(call FILTERDEMDECENCMUX, AGATE ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-agate
fate-filter-agate: tests/data/asynth-44100-2.wav
fate-filter-agate: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-agate: CMD = framecrc -i $(SRC) -af aresample,agate=level_in=10:range=0:threshold=1:ratio=1:attack=1:knee=1:makeup=4,aresample

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ALIMITER ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-alimiter
fate-filter-alimiter: tests/data/asynth-44100-2.wav
fate-filter-alimiter: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-alimiter: CMD = framecrc -i $(SRC) -af aresample,alimiter=level_in=1:level_out=2:limit=0.2,aresample

FATE_AFILTER-$(call FILTERDEMDECENCMUX, AMERGE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-amerge
fate-filter-amerge: tests/data/asynth-44100-1.wav
fate-filter-amerge: SRC = $(TARGET_PATH)/tests/data/asynth-44100-1.wav
fate-filter-amerge: CMD = framecrc -i $(SRC) -i $(SRC) -filter_complex "[0:a][1:a]amerge=inputs=2[aout]" -map "[aout]"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, AMERGE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-amerge-mode
fate-filter-amerge-mode: tests/data/asynth-44100-1.wav
fate-filter-amerge-mode: SRC = $(TARGET_PATH)/tests/data/asynth-44100-1.wav
fate-filter-amerge-mode: CMD = framecrc -channel_layout FL -i $(SRC) -ss 0.1 -channel_layout FR -i $(SRC) -ss 0.2 -i $(SRC) -ss 0.3 -i $(SRC) -ss 0.4 -i $(SRC) -ss 0.5 -i $(SRC) \
                               -filter_complex "[1:a][0:a]amerge[tmp1];[2:a][3:a]amerge=layout_mode=reset[tmp2];[tmp1][tmp2][4:a][5:a]amerge=inputs=4:layout_mode=normal[aout]" -map "[aout]"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, APAD, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-apad
fate-filter-apad: tests/data/asynth-44100-2.wav
fate-filter-apad: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-apad: CMD = framecrc -i $(SRC) -af apad=pad_len=10

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ANEQUALIZER ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-anequalizer
fate-filter-anequalizer: tests/data/asynth-44100-2.wav
fate-filter-anequalizer: tests/data/filtergraphs/anequalizer
fate-filter-anequalizer: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-anequalizer: CMD = framecrc -auto_conversion_filters -i $(SRC) -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/anequalizer

FATE_AFILTER-$(call FILTERDEMDECENCMUX, AFIR ARESAMPLE ATRIM, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-afir-selir
fate-filter-afir-selir: tests/data/asynth-44100-2.wav
fate-filter-afir-selir: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-afir-selir: CMD = framecrc -auto_conversion_filters -i $(SRC) -i $(SRC) -filter_complex "[1:a]atrim=end=0.05[ir];[0:a][ir]afir=ir=1[aout]" -map "[aout]" -frames:a 1
fate-filter-afir-selir: CMP = null

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ASETNSAMPLES, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-asetnsamples-pad
fate-filter-asetnsamples-pad: tests/data/asynth-44100-2.wav
fate-filter-asetnsamples-pad: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-asetnsamples-pad: CMD = framecrc -i $(SRC) -af asetnsamples=512:p=1

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ASETNSAMPLES, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-asetnsamples-nopad
fate-filter-asetnsamples-nopad: tests/data/asynth-44100-2.wav
fate-filter-asetnsamples-nopad: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-asetnsamples-nopad: CMD = framecrc -i $(SRC) -af asetnsamples=512:p=0

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ASETRATE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-asetrate
fate-filter-asetrate: tests/data/asynth-44100-2.wav
fate-filter-asetrate: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-asetrate: CMD = framecrc -i $(SRC) -frames:a 20 -af asetrate=20000

FATE_AFILTER-$(call FILTERDEMDECENCMUX, CHORUS ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-chorus
fate-filter-chorus: tests/data/asynth-22050-1.wav
fate-filter-chorus: SRC = $(TARGET_PATH)/tests/data/asynth-22050-1.wav
fate-filter-chorus: CMD = framecrc -i $(SRC) -frames:a 10 -af aresample,chorus=0.050001:0.050002:64:0.050001:0.025003:2.00004,aresample

FATE_AFILTER-$(call FILTERDEMDECENCMUX, CRYSTALIZER ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-crystalizer
fate-filter-crystalizer: tests/data/asynth-44100-2.wav
fate-filter-crystalizer: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-crystalizer: CMD = framecrc -i $(SRC) -af aresample,crystalizer=2:0,crystalizer=-2:0,aresample

FATE_AFILTER-$(call FILTERDEMDECENCMUX, DCSHIFT ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-dcshift
fate-filter-dcshift: tests/data/asynth-44100-2.wav
fate-filter-dcshift: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-dcshift: CMD = framecrc -i $(SRC) -frames:a 20 -af aresample,dcshift=shift=0.25:limitergain=0.05,aresample

FATE_AFILTER-$(call FILTERDEMDECENCMUX, EARWAX ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-earwax
fate-filter-earwax: tests/data/asynth-44100-2.wav
fate-filter-earwax: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-earwax: CMD = framecrc -i $(SRC) -frames:a 20 -af aresample,earwax,aresample

FATE_AFILTER-$(call FILTERDEMDECENCMUX, EXTRASTEREO ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-extrastereo
fate-filter-extrastereo: tests/data/asynth-44100-2.wav
fate-filter-extrastereo: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-extrastereo: CMD = framecrc -i $(SRC) -frames:a 20 -af aresample,extrastereo=m=2,aresample

FATE_AFILTER-$(call FILTERDEMDECENCMUX, FIREQUALIZER ATRIM VOLUME ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-firequalizer
fate-filter-firequalizer: tests/data/asynth-44100-2.wav
fate-filter-firequalizer: tests/data/filtergraphs/firequalizer
fate-filter-firequalizer: REF = tests/data/asynth-44100-2.wav
fate-filter-firequalizer: CMD = ffmpeg -auto_conversion_filters -i $(TARGET_PATH)/tests/data/asynth-44100-2.wav -/filter $(TARGET_PATH)/tests/data/filtergraphs/firequalizer -f wav -c:a pcm_s16le -
fate-filter-firequalizer: CMP = oneoff
fate-filter-firequalizer: CMP_UNIT = s16
fate-filter-firequalizer: SIZE_TOLERANCE = 1058400 - 1097208

# The FIR length fits in int, but no supported RDFT length can contain it.
FATE_AFILTER-$(call ALLYES, SINE_FILTER FIREQUALIZER_FILTER ARESAMPLE_FILTER PCM_S16LE_ENCODER NULL_MUXER) += fate-filter-firequalizer-large-delay
fate-filter-firequalizer-large-delay: CMD = ! run $(FFMPEG) -nostdin -hide_banner -filter_complex "sine=sample_rate=48000,firequalizer=delay=12500" -c:a pcm_s16le -t 0.1 -f null -
fate-filter-firequalizer-large-delay: CMP = grep
fate-filter-firequalizer-large-delay: REF = too large delay, please decrease it.

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-mono1
fate-filter-pan-mono1: tests/data/asynth-44100-2.wav
fate-filter-pan-mono1: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-pan-mono1: CMD = framecrc -ss 3.14 -i $(SRC) -frames:a 20 -filter:a "pan=mono|FC=FL"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-mono2
fate-filter-pan-mono2: tests/data/asynth-44100-2.wav
fate-filter-pan-mono2: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-pan-mono2: CMD = framecrc -ss 3.14 -i $(SRC) -frames:a 20 -filter:a "pan=1C|c0=c0+c1"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-stereo1
fate-filter-pan-stereo1: tests/data/asynth-44100-3.wav
fate-filter-pan-stereo1: SRC = $(TARGET_PATH)/tests/data/asynth-44100-3.wav
fate-filter-pan-stereo1: CMD = framecrc -ss 3.14 -i $(SRC) -frames:a 20 -filter:a "pan=2c|FL=FR|FR=FL"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-stereo2
fate-filter-pan-stereo2: tests/data/asynth-44100-3.wav
fate-filter-pan-stereo2: SRC = $(TARGET_PATH)/tests/data/asynth-44100-3.wav
fate-filter-pan-stereo2: CMD = framecrc -ss 3.14 -i $(SRC) -frames:a 20 -filter:a "pan=stereo|c0=c0-c2|c1=c1-c2"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-stereo3
fate-filter-pan-stereo3: tests/data/asynth-44100-2.wav
fate-filter-pan-stereo3: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-pan-stereo3: CMD = framecrc -ss 3.14 -i $(SRC) -frames:a 20 -filter:a "pan=FL+FR|FL<3*c0+2*c1|FR<2*c0+3*c1"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-stereo4
fate-filter-pan-stereo4: tests/data/asynth-44100-2.wav
fate-filter-pan-stereo4: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-pan-stereo4: CMD = framecrc -ss 3.14 -guess_layout_max 0 -i $(SRC) -frames:a 20 -filter:a "pan=2C|c0=c0-0.5*c1|c1=c1+0.5*c0"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-upmix1
fate-filter-pan-upmix1: tests/data/asynth-44100-2.wav
fate-filter-pan-upmix1: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-pan-upmix1: CMD = framecrc -ss 3.14 -guess_layout_max 0 -i $(SRC) -frames:a 20 -filter:a "pan=4C|c0=c0-0.5*c1|c1=c1+0.5*c0|c2=0*c0|c3=0*c0"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-upmix2
fate-filter-pan-upmix2: tests/data/asynth-44100-4.wav
fate-filter-pan-upmix2: SRC = $(TARGET_PATH)/tests/data/asynth-44100-4.wav
fate-filter-pan-upmix2: CMD = framecrc -ss 3.14 -i $(SRC) -frames:a 20 -filter:a "pan=9C|c0=c0-c1|c1=c2+c3|c2=c0+c1|c3=c2-c3|c4=c1-c0|c5=c3+c2|c6=c1+c0|c7=c3-c2|c8=c0-c3"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-downmix1
fate-filter-pan-downmix1: tests/data/asynth-44100-4.wav
fate-filter-pan-downmix1: SRC = $(TARGET_PATH)/tests/data/asynth-44100-4.wav
fate-filter-pan-downmix1: CMD = framecrc -ss 3.14 -i $(SRC) -frames:a 20 -filter:a "pan=2c|FL<FL+0.5*FC+0.6*BL+0.6*SL|FR<FR+0.5*FC+0.6*BR+0.6*SR"

FATE_AFILTER-$(call FILTERDEMDECENCMUX, PAN, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-pan-downmix2
fate-filter-pan-downmix2: tests/data/asynth-44100-11.wav
fate-filter-pan-downmix2: SRC = $(TARGET_PATH)/tests/data/asynth-44100-11.wav
fate-filter-pan-downmix2: CMD = framecrc -ss 3.14 -i $(SRC) -frames:a 20 -filter:a "pan=5C|c0=0.7*c0+0.7*c10|c1=c9|c2=c8|c3=c7|c4=c6"

FATE_AFILTER-$(call ALLYES, LAVFI_INDEV ANULLSRC_FILTER PAN_FILTER PCM_S16LE_ENCODER NULL_MUXER) += fate-filter-pan-channel-id-limit
fate-filter-pan-channel-id-limit: CMD = run $(FFMPEG) -nostdin -hide_banner -f lavfi -i "anullsrc=cl=stereo:r=44100:d=0.1" -af "pan=stereo|FL=UNK" -f null - ; true
fate-filter-pan-channel-id-limit: CMP = grep
fate-filter-pan-channel-id-limit: REF = Input channel id 768

# A 997 Hz stereo sine with amplitude A has a loudness of 20*log10(A) LUFS, so
# loudnorm=I=X gives an amplitude of 10^(X/20). Samples within 0.1 dB of it become 0.
LOUDNORM_SINE = aevalsrc=$(1)*sin(2*PI*997*t)|$(1)*sin(2*PI*997*t):s=192000:d=$(2)
LOUDNORM_AMP  = pow(10\,($(1))/20)
LOUDNORM_DIFF = aeval=not(lte(abs(val(ch)-$(LOUDNORM_AMP)*sin(2*PI*997*t))\,0.0115*$(LOUDNORM_AMP))):c=same,asetnsamples=192000:p=0
# less than 3 s get one gain
fate-filter-loudnorm-short:   CMD = framecrc -auto_conversion_filters -lavfi "$(call LOUDNORM_SINE,0.02,2),loudnorm=I=-23:TP=0,$(call LOUDNORM_DIFF,-23)"
fate-filter-loudnorm-dynamic: CMD = framecrc -auto_conversion_filters -lavfi "$(call LOUDNORM_SINE,0.02,5),loudnorm=I=-23:TP=0,$(call LOUDNORM_DIFF,-23)"
# TP is lower than I
fate-filter-loudnorm-short-peak: CMD = framecrc -auto_conversion_filters -lavfi "$(call LOUDNORM_SINE,0.02,2),loudnorm=I=-5:TP=-9,$(call LOUDNORM_DIFF,-9)"
# 6 dB louder after 8 s, the level ends up within LRA/2 of I
fate-filter-loudnorm-range: CMD = framecrc -auto_conversion_filters -lavfi "$(call LOUDNORM_SINE,if(lt(t\,8)\,0.025\,0.05),16),loudnorm=I=-20:LRA=2:TP=0,atrim=start=12,aeval=0*gt(st(0\,if(mod(n\,19200)\,max(ld(0)\,abs(val(ch)))))\,0)+not(lte(abs(val(ch))\,$(call LOUDNORM_AMP,-18.9)))+eq(mod(n\,19200)\,19199)*lt(ld(0)\,$(call LOUDNORM_AMP,-21.1)):c=same,asetnsamples=192000:p=0"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC AEVAL ARESAMPLE ASETNSAMPLES ATRIM LOUDNORM) += $(addprefix fate-filter-loudnorm-, short dynamic short-peak range)

# one channel alone is 3.01 dB quieter
fate-filter-loudnorm-dual-mono: CMD = framecrc -auto_conversion_filters -lavfi "$(call LOUDNORM_SINE,0.05,2),pan=mono|c0=c0,loudnorm=I=-16:TP=0:dual_mono=1,$(call LOUDNORM_DIFF,-16);$(call LOUDNORM_SINE,0.05,2),pan=mono|c0=c0,loudnorm=I=-16:TP=0,$(call LOUDNORM_DIFF,-12.99)"
# Bursts of whole periods, each has to reach TP without going over it. The right channel
# stays at half of the left one if both get the same gain and nothing is clipped.
fate-filter-loudnorm-limiter: CMD = framecrc -auto_conversion_filters -lavfi "aevalsrc=(0.03+0.6*between(mod(n\,76800)\,29952\,30335))*sin(2*PI*1000*t):s=192000:d=5,pan=stereo|c0=c0|c1=0.5*c0,loudnorm=I=-16:TP=-3,aeval=0*gt(st(0\,if(mod(n\,76800)\,max(ld(0)\,abs(val(0)))))\,0)+not(lte(abs(val(0))\,$(call LOUDNORM_AMP,-3)+1e-9))+eq(mod(n\,76800)\,30336)*lt(ld(0)\,$(call LOUDNORM_AMP,-3)-1e-3)|not(lte(abs(val(0)-2*val(1))\,1e-9)):c=same,asetnsamples=192000:p=0"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC AEVAL ARESAMPLE ASETNSAMPLES LOUDNORM PAN) += fate-filter-loudnorm-dual-mono fate-filter-loudnorm-limiter

# with the measured values it is the same as volume
LOUDNORM_MEASURED = loudnorm=I=-16:measured_I=-26:measured_thresh=-36
fate-filter-loudnorm-second-pass: CMD = framecrc -auto_conversion_filters -lavfi "aevalsrc=0.05*sin(2*PI*1000*t)+0.02*sin(2*PI*313*t)|0.03*sin(2*PI*700*t):s=48000:d=4,asplit[a][b];[a]$(LOUDNORM_MEASURED):measured_TP=-20:measured_LRA=1[c];[b]volume=10dB:precision=double[d];[c][d]amerge,aeval=not(lte(abs(val(0)-val(2))\,1e-9))|not(lte(abs(val(1)-val(3))\,1e-9)):c=stereo,asetnsamples=48000:p=0"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC AEVAL AMERGE ARESAMPLE ASETNSAMPLES ASPLIT LOUDNORM VOLUME) += fate-filter-loudnorm-second-pass

# only the first one keeps 48 kHz, the others break TP, LRA or linear
LOUDNORM_RATE = aevalsrc=0.05*sin(2*PI*997*t):s=48000:d=0.1,$(LOUDNORM_MEASURED):$(1),volume=0
fate-filter-loudnorm-second-pass-rate: CMD = framecrc -auto_conversion_filters -lavfi "$(call LOUDNORM_RATE,measured_TP=-20:measured_LRA=1);$(call LOUDNORM_RATE,measured_TP=-11:measured_LRA=1);$(call LOUDNORM_RATE,measured_TP=-20:measured_LRA=9);$(call LOUDNORM_RATE,measured_TP=-20:measured_LRA=1:linear=0)"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC ARESAMPLE LOUDNORM VOLUME) += fate-filter-loudnorm-second-pass-rate

FATE_AFILTER-$(call ALLYES, LAVFI_INDEV AEVALSRC_FILTER SILENCEREMOVE_FILTER ARESAMPLE_FILTER) += fate-filter-silenceremove
fate-filter-silenceremove: CMD = framecrc -auto_conversion_filters -f lavfi -i "aevalsrc=between(t\,1\,2)+between(t\,4\,5)+between(t\,7\,9):d=10:n=8192,silenceremove=start_periods=0:start_duration=0:start_threshold=0:stop_periods=-1:stop_duration=0:stop_threshold=-90dB:window=0:detection=avg"

FATE_AFILTER-$(call ALLYES, AEVALSRC_FILTER ARESAMPLE_FILTER LOUDNORM_FILTER ASTATS_FILTER PCM_S16LE_ENCODER NULL_MUXER) += fate-filter-loudnorm-silence
fate-filter-loudnorm-silence: CMD = run $(FFMPEG) -nostdin -hide_banner -filter_complex "aevalsrc=0:c=stereo:d=2:n=4096,loudnorm,astats" -c:a pcm_s16le -f null -
fate-filter-loudnorm-silence: CMP = grep
fate-filter-loudnorm-silence: REF = Number of NaNs: 0

FATE_FILTER_STEREOTOOLS-$(call FRAMECRC) += fate-filter-stereotools
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, STEREOTOOLS ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += $(FATE_FILTER_STEREOTOOLS-yes)
fate-filter-stereotools: SRC = $(TARGET_SAMPLES)/audio-reference/luckynight_2ch_44kHz_s16.wav
fate-filter-stereotools: CMD = framecrc -i $(SRC) -frames:a 20 -af aresample,stereotools=mlev=0.015625,aresample

FATE_FILTER_TREMOLO-$(call FRAMECRC) += fate-filter-tremolo
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, TREMOLO ATRIM ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += $(FATE_FILTER_TREMOLO-yes)
fate-filter-tremolo: tests/data/asynth-44100-2.wav
fate-filter-tremolo: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-tremolo: CMD = ffmpeg -auto_conversion_filters -i $(SRC) -af tremolo,atrim=end_sample=20480 -f wav -f s16le -
fate-filter-tremolo: REF = $(SAMPLES)/filter/tremolo.pcm
fate-filter-tremolo: CMP = oneoff
fate-filter-tremolo: CMP_UNIT = s16

FATE_AFILTER-$(call FILTERDEMDECENCMUX, COMPAND ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-compand
fate-filter-compand: tests/data/asynth-44100-2.wav
fate-filter-compand: tests/data/filtergraphs/compand
fate-filter-compand: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-compand: CMD = framecrc -auto_conversion_filters -i $(SRC) -frames:a 20 -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/compand

tests/data/hls-list.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -f lavfi -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f segment -segment_time 10 -map 0 -flags +bitexact -codec:a mp2fixed \
        -segment_list $(TARGET_PATH)/$@ -y $(TARGET_PATH)/tests/data/hls-out-%03d.ts 2>/dev/null

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ARESAMPLE AEVALSRC, HLS MPEGTS, MP2 PCM_F64LE, MP2FIXED, SEGMENT MPEGTS, LAVFI_INDEV) += fate-filter-hls
fate-filter-hls: tests/data/hls-list.m3u8
fate-filter-hls: CMD = framecrc -flags +bitexact -i $(TARGET_PATH)/tests/data/hls-list.m3u8 -af aresample

tests/data/hls-list-append.m3u8: ffmpeg$(PROGSSUF)$(EXESUF) | tests/data
	$(M)$(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -f lavfi -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f segment -segment_time 10 -map 0 -flags +bitexact -codec:a mp2fixed \
        -segment_list $(TARGET_PATH)/$@ -y $(TARGET_PATH)/tests/data/hls-append-out-%03d.ts 2>/dev/null; \
        $(TARGET_EXEC) $(TARGET_PATH)/$< -nostdin \
        -f lavfi -i "aevalsrc=cos(2*PI*t)*sin(2*PI*(440+4*t)*t):d=20" -f hls -hls_time 10 -map 0 -flags +bitexact \
        -hls_flags append_list -codec:a mp2fixed -hls_segment_filename $(TARGET_PATH)/tests/data/hls-append-out-%03d.ts \
        $(TARGET_PATH)/tests/data/hls-list-append.m3u8 2>/dev/null

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ARESAMPLE AEVALSRC ASETPTS, HLS MPEGTS, PCM_F64LE MP2, MP2FIXED, SEGMENT HLS MPEGTS, LAVFI_INDEV) += fate-filter-hls-append
fate-filter-hls-append: tests/data/hls-list-append.m3u8
fate-filter-hls-append: CMD = framecrc -flags +bitexact -i $(TARGET_PATH)/tests/data/hls-list-append.m3u8 -af asetpts=N*23,aresample

FATE_AMIX += fate-filter-amix-simple
fate-filter-amix-simple: CMD = ffmpeg -auto_conversion_filters -filter_complex amix -max_size 4096 -i $(SRC) -ss 3 -max_size 4096 -i $(SRC1) -f f32le -
fate-filter-amix-simple: REF = $(SAMPLES)/filter/amix_simple.pcm

FATE_AMIX += fate-filter-amix-first
fate-filter-amix-first: CMD = ffmpeg -auto_conversion_filters -filter_complex amix=duration=first -ss 4 -max_size 4096 -i $(SRC) -max_size 4096 -i $(SRC1) -f f32le -
fate-filter-amix-first: REF = $(SAMPLES)/filter/amix_first.pcm

FATE_AMIX += fate-filter-amix-transition
fate-filter-amix-transition: tests/data/asynth-44100-2-3.wav
fate-filter-amix-transition: SRC2 = $(TARGET_PATH)/tests/data/asynth-44100-2-3.wav
fate-filter-amix-transition: CMD = ffmpeg -auto_conversion_filters -filter_complex amix=inputs=3:dropout_transition=0.5 -max_size 4096 -i $(SRC) -ss 2 -max_size 4096 -i $(SRC1) -ss 4 -max_size 4096 -i $(SRC2) -f f32le -
fate-filter-amix-transition: REF = $(SAMPLES)/filter/amix_transition.pcm

FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, AMIX ARESAMPLE, WAV, PCM_S16LE, PCM_F32LE, PCM_F32LE, PIPE_PROTOCOL) += $(FATE_AMIX)
$(FATE_AMIX): tests/data/asynth-44100-2.wav tests/data/asynth-44100-2-2.wav
$(FATE_AMIX): SRC  = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
$(FATE_AMIX): SRC1 = $(TARGET_PATH)/tests/data/asynth-44100-2-2.wav
$(FATE_AMIX): CMP  = oneoff
$(FATE_AMIX): CMP_UNIT = f32

FATE_AFILTER_SAMPLES-$(call PCM, FLV, NELLYMOSER, PCM_S16LE_MUXER ARESAMPLE_FILTER) += fate-filter-aresample
fate-filter-aresample: SRC = $(TARGET_SAMPLES)/nellymoser/nellymoser-discont.flv
fate-filter-aresample: CMD = pcm -analyzeduration 10000000 -i $(SRC) -af aresample=min_comp=0.001:min_hard_comp=0.1:first_pts=0
fate-filter-aresample: CMP = oneoff
fate-filter-aresample: REF = $(SAMPLES)/nellymoser/nellymoser-discont.pcm

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ASELECT, WAV, PCM_S16LE, PCM_S16LE, WAV) += fate-filter-aselect
fate-filter-aselect: tests/data/asynth-44100-2.wav
fate-filter-aselect: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-aselect: CMD = framecrc -i $(SRC) -af "aselect=gte(t\,1)*lt(t\,2)"

FATE_ATRIM += fate-filter-atrim-duration
fate-filter-atrim-duration: CMD = framecrc -i $(SRC) -af atrim=start=0.1:duration=0.01
FATE_ATRIM += fate-filter-atrim-mixed
fate-filter-atrim-mixed: CMD = framecrc -i $(SRC) -af atrim=start=0.05:start_sample=1025:end=0.1:end_sample=4411

FATE_ATRIM += fate-filter-atrim-samples
fate-filter-atrim-samples: CMD = framecrc -i $(SRC) -af atrim=start_sample=26:end_sample=80

FATE_ATRIM += fate-filter-atrim-time
fate-filter-atrim-time: CMD = framecrc -i $(SRC) -af atrim=0.1:0.2

$(FATE_ATRIM): tests/data/asynth-44100-2.wav
$(FATE_ATRIM): SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ATRIM, WAV, PCM_S16LE, PCM_S16LE, WAV) += $(FATE_ATRIM)

FATE_ASEGMENT += fate-filter-asegment-samples-absolute
fate-filter-asegment-samples-absolute: CMD = framecrc -i $(SRC) -lavfi asegment=samples="10000|20000"

FATE_ASEGMENT += fate-filter-asegment-samples-relative
fate-filter-asegment-samples-relative: CMD = framecrc -i $(SRC) -lavfi asegment=samples="10000|+10000"

FATE_ASEGMENT += fate-filter-asegment-timestamps-absolute
fate-filter-asegment-timestamps-absolute: CMD = framecrc -i $(SRC) -lavfi asegment=timestamps="1|3"

FATE_ASEGMENT += fate-filter-asegment-timestamps-relative
fate-filter-asegment-timestamps-relative: CMD = framecrc -i $(SRC) -lavfi asegment=timestamps="1|+2"

$(FATE_ASEGMENT): tests/data/asynth-44100-2.wav
$(FATE_ASEGMENT): SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav

FATE_AFILTER-$(call FILTERDEMDECENCMUX, ASEGMENT, WAV, PCM_S16LE, PCM_S16LE, WAV) += $(FATE_ASEGMENT)

# The 2500-sample boundary splits a frame after the first output closes.
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC ASEGMENT ATRIM ARESAMPLE) += fate-filter-asegment-early-eof
fate-filter-asegment-early-eof: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=mod(n\,127)/128:s=8000:d=0.5:n=1024,asegment=samples=2500[a0][b];[a0]atrim=end_sample=200[a]" -map "[a]" -map "[b]"
# the last source frame is split across all four outputs
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC ASEGMENT ARESAMPLE) += fate-filter-asegment-last-frame
fate-filter-asegment-last-frame: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=mod(n\,127)/128:s=8000:d=0.5:n=1024,asegment=samples=3100|3400|3800[a][b][c][d]" -map "[a]" -map "[b]" -map "[c]" -map "[d]"

FATE_FILTER_CHANNELMAP += fate-filter-channelmap-one-int
fate-filter-channelmap-one-int: tests/data/filtergraphs/channelmap_one_int
fate-filter-channelmap-one-int: SRC = $(TARGET_PATH)/tests/data/asynth-44100-6.wav
fate-filter-channelmap-one-int: tests/data/asynth-44100-6.wav
fate-filter-channelmap-one-int: CMD = md5 -auto_conversion_filters -i $(SRC) -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/channelmap_one_int -f wav -fflags +bitexact
fate-filter-channelmap-one-int: CMP = oneline
fate-filter-channelmap-one-int: REF = 8cfe553d65ed4696756d8c1b824fcdd3

FATE_FILTER_CHANNELMAP += fate-filter-channelmap-one-str
fate-filter-channelmap-one-str: tests/data/filtergraphs/channelmap_one_str
fate-filter-channelmap-one-str: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-channelmap-one-str: tests/data/asynth-44100-2.wav
fate-filter-channelmap-one-str: CMD = md5 -auto_conversion_filters -i $(SRC) -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/channelmap_one_str -f wav -fflags +bitexact
fate-filter-channelmap-one-str: CMP = oneline
fate-filter-channelmap-one-str: REF = e18791f65ce5861e130b2c3e472ab90a

FATE_AFILTER-$(call FILTERDEMDECENCMUX, CHANNELMAP ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, WAV) += $(FATE_FILTER_CHANNELMAP)

FATE_AFILTER-$(call FILTERDEMDECENCMUX, CHANNELSPLIT ASETNSAMPLES ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, STREAMHASH) += fate-filter-channelsplit
fate-filter-channelsplit: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-channelsplit: tests/data/asynth-44100-2.wav
fate-filter-channelsplit: CMD = fmtstdout streamhash -auto_conversion_filters -i $(SRC) -filter_complex asetnsamples=n=1024:p=0,channelsplit

# one output closes early, the other one still gets all 4000 samples
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC CHANNELSPLIT ATRIM ARESAMPLE) += fate-filter-channelsplit-early-eof
fate-filter-channelsplit-early-eof: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=0.25|0.5:s=8000:d=0.5,channelsplit[a0][b];[a0]atrim=end_sample=200[a]" -map "[a]" -map "[b]"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC ACROSSOVER ATRIM ARESAMPLE) += fate-filter-acrossover-early-eof
fate-filter-acrossover-early-eof: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=0:s=8000:d=0.5,acrossover=split=1000[a0][b];[a0]atrim=end_sample=200[a]" -map "[a]" -map "[b]"

# metadata=1 splits the input into 100 ms blocks, all 7 have to come out although the source has ended
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC EBUR128 CROP ARESAMPLE) += fate-filter-ebur128-blocks
fate-filter-ebur128-blocks: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=mod(n\,127)/128|mod(n\,113)/128:s=8000:d=0.7:n=5600,ebur128=video=1:metadata=1[v][a];[v]crop=16:16:0:0[b]" -map "[a]" -map "[b]"

FATE_EARLY_EOF_APHASEMETER = $(addprefix fate-filter-aphasemeter-early-eof-, audio video)
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC APHASEMETER ATRIM TRIM ARESAMPLE) += $(FATE_EARLY_EOF_APHASEMETER)
$(FATE_EARLY_EOF_APHASEMETER): SRC_GRAPH = aevalsrc=mod(n\,127)/128|mod(n\,127)/128:s=8000:d=0.35:n=1024,aphasemeter=size=80x40
fate-filter-aphasemeter-early-eof-audio: CMD = framecrc -auto_conversion_filters -filter_complex "$(SRC_GRAPH)[a0][b];[a0]atrim=end_sample=200[a]" -map "[a]" -map "[b]"
fate-filter-aphasemeter-early-eof-video: CMD = framecrc -auto_conversion_filters -filter_complex "$(SRC_GRAPH)[a][v];[v]trim=end_frame=1[b]" -map "[a]" -map "[b]"

# shorter than the 400 ms window, so the loudness in the picture does not depend on the samples
FATE_EARLY_EOF_EBUR128 = $(addprefix fate-filter-ebur128-early-eof-, audio audio-blocks video)
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC EBUR128 ATRIM TRIM ARESAMPLE) += $(FATE_EARLY_EOF_EBUR128)
$(FATE_EARLY_EOF_EBUR128): SRC_GRAPH = aevalsrc=mod(n\,127)/128|mod(n\,127)/128:s=48000:d=0.35:n=$(BLOCK),ebur128=video=1
fate-filter-ebur128-early-eof-audio: BLOCK = 4800
fate-filter-ebur128-early-eof-audio-blocks fate-filter-ebur128-early-eof-video: BLOCK = 16800
fate-filter-ebur128-early-eof-audio: CMD = framecrc -auto_conversion_filters -filter_complex "$(SRC_GRAPH)[b][a0];[a0]atrim=end_sample=200[a]" -map "[a]" -map "[b]"
fate-filter-ebur128-early-eof-audio-blocks: CMD = framecrc -auto_conversion_filters -filter_complex "$(SRC_GRAPH):metadata=1[b][a0];[a0]atrim=end_sample=200[a]" -map "[a]" -map "[b]"
fate-filter-ebur128-early-eof-video: CMD = framecrc -auto_conversion_filters -filter_complex "$(SRC_GRAPH)[v][a];[v]trim=end_frame=1[b]" -map "[a]" -map "[b]"

# checks only that all 7 blocks have a loudness, also those after the end of the video
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC EBUR128 AMETADATA CROP TRIM ARESAMPLE) += fate-filter-ebur128-video-metadata
fate-filter-ebur128-video-metadata: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=mod(n\,127)/128|mod(n\,113)/128:s=8000:d=0.7:n=5600,ebur128=video=1:metadata=1[v][a0];[a0]ametadata=select:key=lavfi.r128.M[a];[v]crop=16:16:0:0,trim=end_frame=3[b]" -map "[a]" -map "[b]"

# fps repeats the last picture until the end time of the video
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC APHASEMETER FPS ARESAMPLE) += fate-filter-aphasemeter-eof-time
fate-filter-aphasemeter-eof-time: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=0|0:s=8000:d=0.35:n=1024,aphasemeter=size=80x40[a][v];[v]fps=50[b]" -map "[a]" -map "[b]"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC EBUR128 FPS ARESAMPLE) += fate-filter-ebur128-eof-time
fate-filter-ebur128-eof-time: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=0|0:s=8000:d=0.35:n=1024,ebur128=video=1[v][a];[v]fps=20[b]" -map "[a]" -map "[b]"

# peak level of every 100 ms of a square wave, 0.5 is -6.02 dB
FATE_DYNAUDNORM = $(addprefix fate-filter-dynaudnorm-, maxgain targetrms threshold threshold-limit channels correctdc altboundary overlap curve compress enable resize)
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC DYNAUDNORM ARESAMPLE ASETNSAMPLES ASTATS AMETADATA ASENDCMD, NULL_MUXER) += $(FATE_DYNAUDNORM)
$(FATE_DYNAUDNORM): SQUARE = (1-2*gte(mod(n\,16)\,8))
$(FATE_DYNAUDNORM): LEVEL = $(SQUARE)*if(lt(t\,1)\,1/4\,1/16)
$(FATE_DYNAUDNORM): STATS = Peak_level
$(FATE_DYNAUDNORM): GRAPH = aevalsrc=$(LEVEL):s=8000:d=2:n=800$(COMMAND),dynaudnorm=f=100:g=5:p=0.5:m=100$(OPTS),aresample=osf=s16,asetnsamples=800,astats=metadata=1:reset=1:measure_perchannel=$(STATS):measure_overall=none,ametadata=print:file=-
$(FATE_DYNAUDNORM): CMD = ffmpeg -auto_conversion_filters -filter_complex "$(GRAPH)" -c:a pcm_s16le -f null -
fate-filter-dynaudnorm-maxgain: OPTS = :m=1.5
fate-filter-dynaudnorm-targetrms: OPTS = :r=0.125
# 0.6 s below the threshold, the middle of it stays at -24.08 dB
fate-filter-dynaudnorm-threshold: LEVEL = $(SQUARE)*if(gte(t\,0.8)*lt(t\,1.4)\,1/16\,1/4)
fate-filter-dynaudnorm-threshold: OPTS = :t=0.1
fate-filter-dynaudnorm-threshold-limit: LEVEL = $(SQUARE)*if(gte(t\,0.8)*lt(t\,1.4)\,1/16\,3/4)
fate-filter-dynaudnorm-threshold-limit: OPTS = :t=0.1
fate-filter-dynaudnorm-channels: LEVEL = $(SQUARE)/4|$(SQUARE)/16
fate-filter-dynaudnorm-channels: OPTS = :n=0:h=FR
fate-filter-dynaudnorm-correctdc: LEVEL = $(SQUARE)/8+0.1
fate-filter-dynaudnorm-correctdc: STATS = DC_offset+Peak_level
fate-filter-dynaudnorm-correctdc: OPTS = :c=1
fate-filter-dynaudnorm-altboundary: OPTS = :b=1
fate-filter-dynaudnorm-overlap: OPTS = :o=0.5
fate-filter-dynaudnorm-curve: OPTS = :v=p/2+0.125
fate-filter-dynaudnorm-compress: OPTS = :s=1
fate-filter-dynaudnorm-enable: OPTS = :enable=lt(t\,1.5)
# a smaller window has to drop its old weights
fate-filter-dynaudnorm-resize: LEVEL = $(SQUARE)*if(lt(t\,0.8)\,1/4\,1/16)
fate-filter-dynaudnorm-resize: OPTS = :g=9
fate-filter-dynaudnorm-resize: COMMAND = ,asendcmd=c=1 dynaudnorm g 3
fate-filter-dynaudnorm-resize: CMD = run $(FFMPEG) -nostdin -auto_conversion_filters -filter_complex "$(GRAPH)" -c:a pcm_s16le -f null -

FATE_AFILTER-$(call FILTERDEMDECENCMUX, JOIN ARESAMPLE, WAV, PCM_S16LE, PCM_S16LE, PCM_S16LE) += fate-filter-join
fate-filter-join: SRC1 = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-join: SRC2 = $(TARGET_PATH)/tests/data/asynth-44100-3.wav
fate-filter-join: tests/data/asynth-44100-2.wav tests/data/asynth-44100-3.wav
fate-filter-join: CMD = md5 -auto_conversion_filters -i $(SRC1) -i $(SRC2) -filter_complex join=channel_layout=5c -f s16le
fate-filter-join: CMP = oneline
fate-filter-join: REF = 88b0d24a64717ba8635b29e8dac6ecd8

FATE_AFILTER-$(call FILTERDEMDECENCMUX, VOLUME, WAV, PCM_S16LE, PCM_S16LE, PCM_S16LE, APERMS_FILTER) += fate-filter-volume
fate-filter-volume: SRC = $(TARGET_PATH)/tests/data/asynth-44100-2.wav
fate-filter-volume: tests/data/asynth-44100-2.wav
fate-filter-volume: CMD = md5 -i $(SRC) -af aperms=random,volume=precision=fixed:volume=0.5 -f s16le
fate-filter-volume: CMP = oneline
fate-filter-volume: REF = 4d6ba75ef3e32d305d066b9bc771d6f4

# hdcd-mix.flac is a mix of three different sources which are interesting for various reasons:
# first 5 seconds uses packet format A and max LLE of -7.0db
# second 5 seconds uses packet format B and has a gain mismatch between channels
# last 10 seconds is not HDCD but has a coincidental HDCD packet, it needs to be 10 seconds because it also tests the cdt expiration
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-mix
fate-filter-hdcd-mix: SRC = $(TARGET_SAMPLES)/filter/hdcd-mix.flac
fate-filter-hdcd-mix: CMD = md5 -i $(SRC) -af hdcd -f s24le
fate-filter-hdcd-mix: CMP = oneline
fate-filter-hdcd-mix: REF = 77443573e0bd3532de52a8bc0e825da7

# output will be different because of the gain mismatch in the second and third parts
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-mix-psoff
fate-filter-hdcd-mix-psoff: SRC = $(TARGET_SAMPLES)/filter/hdcd-mix.flac
fate-filter-hdcd-mix-psoff: CMD = md5 -i $(SRC) -af hdcd=process_stereo=false -f s24le
fate-filter-hdcd-mix-psoff: CMP = oneline
fate-filter-hdcd-mix-psoff: REF = 89e57885917a436b30855db4d478cefb

# test the different analyze modes
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-analyze-pe
fate-filter-hdcd-analyze-pe: SRC = $(TARGET_SAMPLES)/filter/hdcd-mix.flac
fate-filter-hdcd-analyze-pe: CMD = md5 -i $(SRC) -af hdcd=analyze_mode=pe -f s24le
fate-filter-hdcd-analyze-pe: CMP = oneline
fate-filter-hdcd-analyze-pe: REF = 2d839d8a1cf73b10a566ce3d4cfaa79e
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-analyze-lle
fate-filter-hdcd-analyze-lle: SRC = $(TARGET_SAMPLES)/filter/hdcd-mix.flac
fate-filter-hdcd-analyze-lle: CMD = md5 -i $(SRC) -af hdcd=analyze_mode=lle -f s24le
fate-filter-hdcd-analyze-lle: CMP = oneline
fate-filter-hdcd-analyze-lle: REF = b4b185332b7025c191062f49a2c015f1
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-analyze-cdt
fate-filter-hdcd-analyze-cdt: SRC = $(TARGET_SAMPLES)/filter/hdcd-mix.flac
fate-filter-hdcd-analyze-cdt: CMD = md5 -i $(SRC) -af hdcd=analyze_mode=cdt -f s24le
fate-filter-hdcd-analyze-cdt: CMP = oneline
fate-filter-hdcd-analyze-cdt: REF = afa6577675c63e87da3edbd442b7b6e2
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-analyze-tgm
fate-filter-hdcd-analyze-tgm: SRC = $(TARGET_SAMPLES)/filter/hdcd-mix.flac
fate-filter-hdcd-analyze-tgm: CMD = md5 -i $(SRC) -af hdcd=analyze_mode=tgm -f s24le
fate-filter-hdcd-analyze-tgm: CMP = oneline
fate-filter-hdcd-analyze-tgm: REF = 285f0fd2249b4903cd5e1ad5ce004219
# the two additional analyze modes from libhdcd
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-analyze-ltgm
fate-filter-hdcd-analyze-ltgm: SRC = $(TARGET_SAMPLES)/filter/hdcd-mix.flac
fate-filter-hdcd-analyze-ltgm: CMD = md5 -i $(SRC) -af hdcd=analyze_mode=lle:process_stereo=false -f s24le
fate-filter-hdcd-analyze-ltgm: CMP = oneline
fate-filter-hdcd-analyze-ltgm: REF = 404dc2301ea97e9f96c3d6d2ebcfeaa5
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-analyze-pel
fate-filter-hdcd-analyze-pel: SRC = $(TARGET_SAMPLES)/filter/hdcd-mix.flac
fate-filter-hdcd-analyze-pel: CMD = md5 -i $(SRC) -af hdcd=analyze_mode=pe:force_pe=true -f s24le
fate-filter-hdcd-analyze-pel: CMP = oneline
fate-filter-hdcd-analyze-pel: REF = 9342983208ec1a7f2b3e332ac4dcb723

FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-false-positive
fate-filter-hdcd-false-positive: SRC = $(TARGET_SAMPLES)/filter/hdcd-false-positive.flac
fate-filter-hdcd-false-positive: CMD = md5 -i $(SRC) -af hdcd -f s24le
fate-filter-hdcd-false-positive: CMP = grep
fate-filter-hdcd-false-positive: REF = HDCD detected: no

FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-detect-errors
fate-filter-hdcd-detect-errors: SRC = $(TARGET_SAMPLES)/filter/hdcd-encoding-errors.flac
fate-filter-hdcd-detect-errors: CMD = md5 -i $(SRC) -af hdcd -f s24le
fate-filter-hdcd-detect-errors: CMP = grep
fate-filter-hdcd-detect-errors: REF = detectable errors: [1-9]

# 20bit HDCD
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, FLAC, FLAC, PCM_S32LE, PCM_S32LE) += fate-filter-hdcd-20bit
fate-filter-hdcd-20bit: SRC = $(TARGET_SAMPLES)/filter/hdcd-fake20bit.flac
fate-filter-hdcd-20bit: CMD = md5 -i $(SRC) -af hdcd=bits_per_sample=20 -f s32le
fate-filter-hdcd-20bit: CMP = oneline
fate-filter-hdcd-20bit: REF = 365ded883a4a92483b15b69babc81390

# non-hdcd tests of different input formats for code coverage
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, WAV, PCM_S16LE, PCM_S24LE, PCM_S24LE) += fate-filter-hdcd-mono
fate-filter-hdcd-mono: SRC = $(TARGET_SAMPLES)/audiomatch/tones_44100_mono.wav
fate-filter-hdcd-mono: CMD = md5 -i $(SRC) -af hdcd -f s24le
fate-filter-hdcd-mono: CMP = oneline
fate-filter-hdcd-mono: REF = f51b114b20728e6a463a9491c643d166
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, WV, WAVPACK, PCM_S32LE, PCM_S32LE) += fate-filter-hdcd-s16p
fate-filter-hdcd-s16p: SRC = $(TARGET_SAMPLES)/wavpack/lossless/16bit-partial.wv
fate-filter-hdcd-s16p: CMD = md5 -i $(SRC) -af hdcd -f s32le
fate-filter-hdcd-s16p: CMP = oneline
fate-filter-hdcd-s16p: REF = 4e767f436b891ac59810a8b2b1d7e96b
FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, HDCD, WV, WAVPACK, PCM_S32LE, PCM_S32LE) += fate-filter-hdcd-s32p
fate-filter-hdcd-s32p: SRC = $(TARGET_SAMPLES)/wavpack/lossless/24bit-partial.wv
fate-filter-hdcd-s32p: CMD = md5 -i $(SRC) -af hdcd -f s32le
fate-filter-hdcd-s32p: CMP = oneline
fate-filter-hdcd-s32p: REF = 0c5513e83eedaa10ab6fac9ddc173cf5

FATE_AFILTER_SAMPLES-$(call FILTERDEMDECENCMUX, ATEMPO, WAV, PCM_S16LE, PCM_S16LE, PCM_S16LE WAV, PIPE_PROTOCOL) += fate-filter-atempo
fate-filter-atempo: tests/data/asynth-44100-1.wav
fate-filter-atempo: CMD = pcm -i $(TARGET_PATH)/tests/data/asynth-44100-1.wav -af "atempo=2.0"
fate-filter-atempo: CMP = oneoff
fate-filter-atempo: REF = $(SAMPLES)/filter-reference/atempo.pcm

FATE_FILTER_AMOVIE_SEEK = fate-filter-amovie-seek fate-filter-amovie-seek-discontinuity
fate-filter-amovie-seek-discontinuity: AMOVIE_OPTS = :discontinuity=1
$(FATE_FILTER_AMOVIE_SEEK): SRC = $(TARGET_SAMPLES)/wav/200828-005.wav
$(FATE_FILTER_AMOVIE_SEEK): REF = $(SRC_PATH)/tests/ref/fate/filter-amovie-seek
$(FATE_FILTER_AMOVIE_SEEK): CMD = framecrc -f lavfi -i "amovie='$(SRC)':sp=12.1$(AMOVIE_OPTS)"
FATE_AFILTER_SAMPLES-$(call FILTERDEMDEC, AMOVIE, WAV, PCM_S16LE, LAVFI_INDEV) += $(FATE_FILTER_AMOVIE_SEEK)

fate-filter-aloop: CMD = framecrc -filter_complex "sine=r=48000:f=480:d=4,aloop=loop=4:start=48000:size=48000,asetnsamples=9600"
FATE_AFILTER-$(call ALLYES, SINE_FILTER ALOOP_FILTER ASETNSAMPLES_FILTER PCM_S16LE_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-filter-aloop

fate-filter-anullsink: CMD = framecrc -f lavfi -i "sine=d=1" -af "aresample=22050,asplit[a][b];[a]anullsink;[b]atrim=end_sample=256"
FATE_AFILTER-$(call ALLYES, LAVFI_INDEV SINE_FILTER ARESAMPLE_FILTER ASPLIT_FILTER ANULLSINK_FILTER ATRIM_FILTER PCM_S16LE_ENCODER FRAMECRC_MUXER PIPE_PROTOCOL) += fate-filter-anullsink

fate-filter-headphone-mono-hrir: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=0|eq(n\,0):d=0.02[in];aevalsrc=0|0:d=0.01[l];aevalsrc=0.5:d=0.01[r];[in][l][r]headphone=FL|FR:type=time"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC ARESAMPLE HEADPHONE) += fate-filter-headphone-mono-hrir

# Drive only the shorter HRIR: its first tap must be immediate and the
# later tap from the preceding, longer HRIR must not contribute.
FATE_FILTER_HEADPHONE_UNEQUAL = fate-filter-headphone-unequal-time fate-filter-headphone-unequal-freq
fate-filter-headphone-unequal-time: TYPE = time
fate-filter-headphone-unequal-freq: TYPE = freq
fate-filter-headphone-unequal-freq: REF = $(SRC_PATH)/tests/ref/fate/filter-headphone-unequal-time
$(FATE_FILTER_HEADPHONE_UNEQUAL): CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=0|eq(n\,0):d=0.02[in];aevalsrc=eq(n\,300)/4|0:d=0.01[fl];aevalsrc=0|eq(n\,0)/2:d=0.001[fr];[in][fl][fr]headphone=FL|FR:gain=6:type=$(TYPE)"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC ARESAMPLE HEADPHONE) += $(FATE_FILTER_HEADPHONE_UNEQUAL)

fate-filter-crazychannels: tests/data/filtergraphs/crazychannels
fate-filter-crazychannels: CMD = framecrc -auto_conversion_filters -/filter_complex $(TARGET_PATH)/tests/data/filtergraphs/crazychannels
FATE_AFILTER-$(call FILTERFRAMECRC, ARESAMPLE SINE JOIN ATRIM CHANNELMAP CHANNELSPLIT, FILE_PROTOCOL) += fate-filter-crazychannels

FATE_AFILTER-$(call FILTERFRAMECRC, AVSYNCTEST ARESAMPLE NULL) += fate-filter-avsynctest-cycle
fate-filter-avsynctest-cycle: CMD = framecrc -lavfi "avsynctest=s=64x48:fr=10:sr=8000:d=2:c=1:dl=4:p=1[a][v];[a]aresample;[v]null"

# The third pair of HRIR channels has no entry in the map and has to be ignored.
FATE_FILTER_HEADPHONE += fate-filter-headphone-multich
fate-filter-headphone-multich: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=mod(n\,64)/128|-mod(n\,32)/64:d=0.1[in];aevalsrc=eq(n\,0)|0|0|eq(n\,0)|0|0:d=0.01[hrir];[in][hrir]headphone=FL|FR:gain=6:hrir=multich"

# The third entry of the map has no pair of HRIR channels and has to be ignored.
FATE_FILTER_HEADPHONE += fate-filter-headphone-multich-long-map
fate-filter-headphone-multich-long-map: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=mod(n\,64)/128|-mod(n\,32)/64:d=0.1[in];aevalsrc=eq(n\,1)|0|0|eq(n\,0):d=0.01[hrir];[in][hrir]headphone=FC|FR|FL:gain=6:hrir=multich"

# 36 of the 100 pairs of HRIR channels are beyond the 64 entries of the map.
FATE_FILTER_HEADPHONE += fate-filter-headphone-multich-200ch
fate-filter-headphone-multich-200ch: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=mod(n\,64)/128|-mod(n\,32)/64:d=0.1[in];anullsrc=cl=200C:d=0.01[hrir];[in][hrir]headphone=FL|FR:gain=6:hrir=multich"

FATE_AFILTER-$(call FILTERFRAMECRC, ARESAMPLE AEVALSRC ANULLSRC HEADPHONE) += $(FATE_FILTER_HEADPHONE)

FATE_AFILTER_API-$(CONFIG_AMIX_FILTER) += fate-filter-amix-pts
fate-filter-amix-pts: $(APITESTSDIR)/api-filter-amix-test$(EXESUF)
fate-filter-amix-pts: CMD = run $(APITESTSDIR)/api-filter-amix-test$(EXESUF)

# tdi and di differ only by rounding, far less than half an s16 step
fate-filter-biquads-tdi-mix: CMD = framecrc -auto_conversion_filters -filter_complex "sine=f=440:r=48000:d=0.2,aformat=dblp,asplit[a][b];[a]lowpass=a=di:mix=0.7[x];[b]lowpass=a=tdi:mix=0.7[y];[x][y]amerge,aeval=not(lte(abs(val(0)-val(1))\,1/65536)):c=mono,aformat=s16"
FATE_AFILTER-$(call FILTERFRAMECRC, SINE AFORMAT ASPLIT LOWPASS AMERGE AEVAL ARESAMPLE) += fate-filter-biquads-tdi-mix

fate-filter-biquads-tdi-disabled: CMD = framecrc -auto_conversion_filters -filter_complex "sine=f=440:r=48000:d=0.2,aformat=dblp,asplit[a][b];[b]lowpass=a=tdi:enable=0[y];[a][y]amerge,aeval=not(eq(val(0)\,val(1))):c=mono,aformat=s16"
FATE_AFILTER-$(call FILTERFRAMECRC, SINE AFORMAT ASPLIT LOWPASS AMERGE AEVAL ARESAMPLE) += fate-filter-biquads-tdi-disabled

# [x] ends in a short frame with loud samples past its end, [y] has that hop padded with silence
# n=64 is the hop at 16 kHz, so the short frame reaches the filter without a copy
LAST_FRAME_END    = 2583
LAST_FRAME_SQUARE = 0.75*(2*mod(floor(n/5)\,2)-1)
LAST_FRAME_SRC    = s=16000:n=64:d=0.2,aformat=fltp
LAST_FRAME_TRIM   = atrim=end_sample=$(LAST_FRAME_END)
LAST_FRAME_GRAPH  = aevalsrc=$(LAST_FRAME_SQUARE):$(LAST_FRAME_SRC),$(LAST_FRAME_TRIM),$(1)[x];aevalsrc=if(lt(n\,$(LAST_FRAME_END))\,$(LAST_FRAME_SQUARE)\,0):$(LAST_FRAME_SRC),$(1)[y];[x][y]amerge,aeval=not(eq(val(0)\,val(1))):c=mono,aformat=s16

fate-filter-apsyclip-last-frame: CMD = framecrc -auto_conversion_filters -filter_complex "$(call LAST_FRAME_GRAPH,apsyclip=clip=0.25)"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC AFORMAT ATRIM APSYCLIP AMERGE AEVAL ARESAMPLE) += fate-filter-apsyclip-last-frame

fate-filter-adrc-last-frame: CMD = framecrc -auto_conversion_filters -filter_complex "$(call LAST_FRAME_GRAPH,adrc=transfer=min(p\,-24))"
fate-filter-adrc-last-frame: REF = $(SRC_PATH)/tests/ref/fate/filter-apsyclip-last-frame
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC AFORMAT ATRIM ADRC AMERGE AEVAL ARESAMPLE) += fate-filter-adrc-last-frame

# 8 silent samples (the order) bring the delay line back to its start, so [y] is [x] delayed
fate-filter-arls-delay-line: CMD = framecrc -auto_conversion_filters -filter_complex "aevalsrc=mod(n\,7)/8-0.375|mod(3*n\,11)/16-0.3125:s=16000:d=0.1,aformat=dblp,asplit[a0][a1];aevalsrc=mod(n\,5)/8-0.25|mod(5*n\,13)/16-0.375:s=16000:d=0.1,aformat=dblp,asplit[b0][b1];[a0][b0]arls=order=8,adelay=8S:all=1[x];[a1]adelay=8S:all=1[a2];[b1]adelay=8S:all=1[b2];[a2][b2]arls=order=8[y];[x][y]amerge,aeval=not(eq(val(0)\,val(2))*eq(val(1)\,val(3))):c=mono,aformat=s16"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC AFORMAT ASPLIT ARLS ADELAY AMERGE AEVAL ARESAMPLE) += fate-filter-arls-delay-line

# the normalized coefficients and the mix are powers of two, so every product is exact and FMA cannot change the output
fate-filter-biquads-block: CMD = framecrc -filter_complex_threads 2 -lavfi "aevalsrc=(abs(mod(7*n\,64)-32)-16)/32+(mod(n\,5)-2)/16|(mod(11*n\,48)-24)/64:s=16000:d=0.3,biquad=b0=1:b1=1:b2=0.5:a0=2:a1=-1:a2=0.25:n=1:b=600:mix=0.5,aresample"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC BIQUAD ARESAMPLE) += fate-filter-biquads-block

fate-filter-ahistogram-separate: CMD = framecrc -lavfi "aevalsrc=exprs=0.5|-0.25:s=6400:d=0.08,aresample,aformat=sample_fmts=fltp:channel_layouts=stereo,ahistogram=s=64x32:r=25:scale=lin:dmode=separate"
FATE_AFILTER-$(call FILTERFRAMECRC, AEVALSRC ARESAMPLE AFORMAT AHISTOGRAM) += fate-filter-ahistogram-separate

FATE_AFILTER-yes += fate-filter-formats
fate-filter-formats: libavfilter/tests/formats$(EXESUF)
fate-filter-formats: CMD = run libavfilter/tests/formats$(EXESUF)

FATE_AFILTER-yes := $(if $(call FRAMECRC), $(FATE_AFILTER-yes))
FATE_SAMPLES_AVCONV += $(FATE_AFILTER_SAMPLES-yes)
FATE_FFMPEG += $(FATE_AFILTER-yes)
FATE-yes += $(FATE_AFILTER_API-yes)
fate-afilter: $(FATE_AFILTER-yes) $(FATE_AFILTER_SAMPLES-yes) $(FATE_AFILTER_API-yes)
