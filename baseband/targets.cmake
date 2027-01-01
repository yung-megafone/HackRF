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
# DMR Voice, P25 Trunk 2 and P25 P2 Keyed have no room for the operating system and setup code as the firmware has them, built for speed. A library of its own,
# since options set on the files would change the other images too.
add_library(voice_kernel OBJECT ${KERNSRC} ${PORTSRC} audio_dma.cpp baseband.cpp baseband_dma.cpp baseband_processor.cpp baseband_thread.cpp
	debug.cpp event_m4.cpp rssi_dma.cpp rssi_thread.cpp ${COMMON}/baseband_sgpio.cpp ${COMMON}/gpdma.cpp ${COMMON}/thread_wait.cpp)
target_compile_options(voice_kernel PRIVATE -Os -falign-functions=2)
# Nor for the checks of how the kernel is called, with their texts. They do not change its data structures. All or none: a file that still
# has them does not link.
set(voice_kernel_defines CH_DBG_ENABLE_ASSERTS=FALSE CH_DBG_ENABLE_CHECKS=FALSE CH_DBG_SYSTEM_STATE_CHECK=FALSE)
target_compile_definitions(voice_kernel PRIVATE ${voice_kernel_defines})
set(voice_objects
	"$<FILTER:$<TARGET_OBJECTS:baseband_shared>,EXCLUDE,/(os/kernel/src/[a-z]+[.]c|os/ports/.*[.]c|(audio_dma|baseband|baseband_dma|baseband_processor|baseband_thread|debug|event_m4|rssi_dma|rssi_thread|baseband_sgpio|gpdma|thread_wait)[.]cpp)[.](o|obj)$>"
	"$<TARGET_OBJECTS:voice_kernel>")
set(MODE_CPPSRC
	proc_dmr_voice.cpp
)
DeclareTargets(PDMV dmr_voice ${voice_objects})
target_compile_definitions(baseband_dmr_voice.elf PRIVATE ${voice_kernel_defines})
# These make it 450 bytes smaller and no slower.
set(MODE_FLAGS "-Os -fno-move-loop-invariants -fno-tree-fre -fno-schedule-insns2 -fno-caller-saves -fno-tree-dominator-opts -fipa-pta")
set(MODE_CPPSRC
	proc_p25_trunk2.cpp
)
DeclareTargets(PP2T p25_trunk2 ${voice_objects})
set(MODE_CPPSRC
	proc_p25_p2_keyed.cpp
)
DeclareTargets(PP2K p25_p2_keyed ${voice_objects})
# The usual 32 KB leave every app at least 8 KB. These need less; the build checks that the two fit together.
foreach(image p25_trunk2 p25_p2_keyed)
	target_compile_definitions(baseband_${image}.elf PRIVATE ${voice_kernel_defines})
	target_link_options(baseband_${image}.elf PRIVATE -Wl,--defsym=LD_M4_FLASH_LEN=40960)
endforeach()
set(MODE_FLAGS "${mode_flags_before}")
# WTF: two receivers for which the time is short.
set(MODE_FLAGS "-O2")
set(MODE_CPPSRC
	proc_wtf.cpp
)
DeclareTargets(PWTF wtf)
set(MODE_FLAGS "${mode_flags_before}")
