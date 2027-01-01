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
set(MODE_FLAGS "${mode_flags_before}")
