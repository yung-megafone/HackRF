# With its app each of these has to fit in 40 KB, hence -Os; the hot loops have the time.
set(mode_flags_before "${MODE_FLAGS}")
set(MODE_FLAGS "-Os")
set(MODE_CPPSRC
	proc_p25_voice.cpp
)
DeclareTargets(PP2V p25_voice)
set(MODE_CPPSRC
	proc_m17_voice.cpp
	../common/codec2_dec.c
)
DeclareTargets(PM1V m17_voice)
set(MODE_CPPSRC
	proc_nxdn_voice.cpp
)
DeclareTargets(PNXV nxdn_voice)
set(MODE_CPPSRC
	proc_dmr_voice.cpp
)
# DMR Voice has no room for the operating system and setup code as the firmware has them, built for speed. A library of its own, since options set
# on the files would change the other images too.
add_library(voice_kernel OBJECT ${KERNSRC} baseband_dma.cpp baseband_processor.cpp baseband_thread.cpp
	debug.cpp event_m4.cpp rssi_dma.cpp rssi_thread.cpp ${COMMON}/baseband_sgpio.cpp ${COMMON}/gpdma.cpp)
target_compile_options(voice_kernel PRIVATE -Os -falign-functions=2)
# Nor for the checks of how the kernel is called, with their texts. Neither changes its data structures.
target_compile_definitions(voice_kernel PRIVATE CH_DBG_ENABLE_ASSERTS=FALSE CH_DBG_ENABLE_CHECKS=FALSE)
DeclareTargets(PDMV dmr_voice
	"$<FILTER:$<TARGET_OBJECTS:baseband_shared>,EXCLUDE,/(os/kernel/src/[a-z]+[.]c|(baseband_dma|baseband_processor|baseband_thread|debug|event_m4|rssi_dma|rssi_thread|baseband_sgpio|gpdma)[.]cpp)[.](o|obj)$>"
	"$<TARGET_OBJECTS:voice_kernel>")
set(MODE_FLAGS "${mode_flags_before}")
