# Native Linux build of one app's GUI against Mayhem's real widget sources.
#   make            build/bench_meter
#   make run        interactive window (needs python3-tk)
#   make test       unit tests and scripted GUI tests
#   make LAB_EXTRA=<dir> APP=<name>   an app kept in <dir>/apps
# Needs g++-multilib: the firmware assumes 32-bit pointers, so this is -m32.
APP ?= bench_meter
APPS := $(if $(LAB_EXTRA),$(LAB_EXTRA),..)/apps
FW  ?= ../mayhem-firmware/firmware
OUT := build
CXX := g++

CH  := $(FW)/chibios
CHP := $(FW)/chibios-portapack
HRF := $(FW)/../hackrf/firmware

INCLUDES := $(addprefix -I,. $(wildcard $(APPS)/../common) $(FW)/common $(addprefix $(FW)/application,/. /ui /hw /apps /bmps /protocols /external) \
	$(CHP)/boards/PORTAPACK_APPLICATION $(CHP)/ext/fatfs/src $(CHP)/os/hal/platforms/LPC43xx \
	$(CHP)/os/hal/platforms/LPC43xx_M0 $(CHP)/os/ports/GCC/ARMCMx/LPC43xx_M0 \
	$(CH)/os/hal/include $(CH)/os/kernel/include $(CH)/os/ports/GCC/ARMCMx $(CH)/os/ports/common/ARMCMx \
	$(CH)/os/ports/common/ARMCMx/CMSIS/include $(CH)/os/various \
	$(HRF) $(HRF)/common $(HRF)/libopencm3/include)
DEFINES := -DLPC43XX -DLPC43XX_M0 -D__NEWLIB__ -DHACKRF_ONE -DTOOLCHAIN_GCC -DTOOLCHAIN_GCC_ARM -DTHUMB \
	-DTHUMB_PRESENT -DCORTEX_USE_FPU=FALSE -D_RANDOM_TCC=0 -DFLASH_TIER=0 -DFLASH_SIZE_MB=2 -DVERSION_MD5=0 \
	-DPORTAPACK_M4_CODE_SIZE=40960 -DPORTAPACK_M4_RAM_SIZE=90112 -DGCC_VERSION_MISMATCH=0 \
	-DVERSION_STRING='"host"' -DAPP=$(APP)
# -w: upstream code is not written for x86 and would drown real errors
FLAGS := -m32 -std=c++20 -O1 -g -fpermissive -w -ffunction-sections -fdata-sections -MMD -MP \
	-include prelude.hpp $(DEFINES) $(INCLUDES)

FW_SRC := $(addprefix $(FW)/,common/ui.cpp common/ui_focus.cpp common/ui_painter.cpp common/ui_text.cpp \
	common/ui_widget.cpp common/utility.cpp application/theme.cpp application/string_format.cpp \
	application/file.cpp application/file_path.cpp application/log_file.cpp application/ui/ui_receiver.cpp \
	application/ui/ui_rssi.cpp application/ui/ui_channel.cpp \
	application/ui/ui_font_fixed_5x8.cpp application/ui/ui_font_fixed_8x16.cpp)
APP_SRC := $(wildcard $(APPS)/$(APP)/*.cpp)
OBJ := $(patsubst $(FW)/%.cpp,$(OUT)/fw/%.o,$(FW_SRC)) $(patsubst $(APPS)/%.cpp,$(OUT)/apps/%.o,$(APP_SRC)) \
	$(OUT)/hal.o $(OUT)/main-$(APP).o

# Load/Save on the frequency keypad would pull in the whole file manager
UNSUPPORTED := _ZN2ui17FrequencySaveViewC1ERNS_14NavigationViewEx _ZN2ui17FrequencyLoadViewC1ERNS_14NavigationViewE

$(OUT)/$(APP): $(OBJ)
	$(CXX) -m32 -Wl,--gc-sections $(UNSUPPORTED:%=-Wl,--defsym=%=host_unsupported) $^ -o $@

$(OUT)/fw/%.o: $(FW)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -c $< -o $@
$(OUT)/apps/%.o: $(APPS)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -c $< -o $@
$(OUT)/hal.o: hal.cpp
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -c $< -o $@
$(OUT)/main-$(APP).o: main.cpp
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -c $< -o $@

.PHONY: run test clean
run: $(OUT)/$(APP)
	python3 viewer.py $<
test: $(OUT)/bench_meter
	$(CXX) -std=c++17 -Wall -Wextra -Werror -I.. test_meter_stats.cpp -o $(OUT)/test_meter_stats
	$(OUT)/test_meter_stats
	python3 test_gui.py $(OUT)/bench_meter
clean:
	rm -rf $(OUT)

-include $(OBJ:.o=.d)
