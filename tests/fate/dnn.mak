# DNN processing filter tests (LibTorch backend)
#
# These tests use a tiny identity TorchScript model that returns
# its input unchanged, so each output CRC must match what the
# corresponding source filter alone would produce.

FATE_DNN_TORCH += fate-filter-dnn-processing-torch-rgb24
fate-filter-dnn-processing-torch-rgb24: CMD = framecrc -lavfi "rgbtestsrc=rate=1:duration=1:size=32x32,dnn_processing=dnn_backend=torch:model=$(TARGET_SAMPLES)/dnn_processing/identity_torch.pt" -pix_fmt rgb24

FATE_DNN_TORCH += fate-filter-dnn-processing-torch-batch
fate-filter-dnn-processing-torch-batch: CMD = framecrc -lavfi "testsrc=rate=3:duration=1:size=32x32,dnn_processing=dnn_backend=torch:model=$(TARGET_SAMPLES)/dnn_processing/identity_torch.pt:batch_size=2" -pix_fmt rgb24

FATE_DNN_TORCH-$(call FILTERFRAMECRC, RGBTESTSRC TESTSRC DNN_PROCESSING, LIBTORCH) += $(FATE_DNN_TORCH)
FATE_SAMPLES_FFMPEG-yes += $(FATE_DNN_TORCH-yes)
fate-dnn: $(FATE_DNN_TORCH-yes)
