# labiq: signals without hardware

`python3 -m labiq prep` turns a generator's output into the two formats HackRF can play:

| Output | Plays with | Format |
|---|---|---|
| `NAME.C16` + `NAME.TXT` | PortaPack **Replay** app | int16 I/Q at 96 kS/s; Mayhem interpolates to the DAC rate |
| `NAME.c8` (`--host`) | `hackrf_transfer` on a PC | int8 I/Q at 2 MS/s |

Always copy the `.TXT` with the `.C16`. Without it Replay uses the last TX frequency and 500 kS/s.

## Feeding it from SABLE

| SABLE writes | Command |
|---|---|
| Raw complex I/Q (`cf32`, `c16`/`cs16`, `c8`/`cs8`) | `prep x.cf32 --rate 48000 --freq 440.5e6 --out x` |
| Stereo WAV, left = I, right = Q | `prep x.wav --freq 440.5e6 --out x` |
| Mono WAV of FM audio or 4-level symbols (DMR, P25) | `prep x.wav --fm-deviation 5000 --freq 440.5e6 --out x` |

`--fm-deviation` is the deviation in Hz that full scale in the WAV represents. For DMR the outer symbols must come out at ±1944 Hz, for P25 Phase 1 at ±1800 Hz; `gen dmr` and `gen p25` make files to compare against.

`prep` sets the peak to 0.7 of full scale, rejects signals wider than the output rate, and refuses center frequencies outside the US amateur bands in `labiq/txguard.py`. The bands are a typo guard. Your licence class, sub-band, mode, identification and the no-encryption rule are still yours to follow, on a dummy load too if it leaks.

## How the signals are checked

- `pytest` demodulates each generated file and checks sync words, colour code/NAC, symbol error and occupied bandwidth.
- `DSD=/path/to/dsd-fme ./check_with_dsd.sh` sends DMR and P25 through the GNU Radio receiver into DSD-FME, which shares no code with this. It must report the right colour code and NAC.

The built-in DMR is base-station idle and the P25 is terminator frames. Both are real frames without voice.
