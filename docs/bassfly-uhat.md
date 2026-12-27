# BassFly-uHAT

```
dtoverlay=bassfly         # left and right amplifier
dtoverlay=bassfly,mono    # both amplifiers play (left + right) / 2
dtoverlay=bassfly,swap    # swap the left and right amplifier
dtoverlay=bassfly,mic     # enable the two I2S microphones, off by default
```

The parameters can be combined: `dtoverlay=bassfly,mono,mic`. With both `mono` and `swap`, `mono` is used.
`swap` does not change the microphones.

The ALSA card is `BassFly`: device 0 is the playback, device 1 the microphones (only with `mic`).

Playback and recording share the sample rate: the first one that starts sets it. Use the `plughw` device for both,
then they work together at any rate and in any format. On the I2S bus the samples are always 24 bit, 64 fs.

* Playback: 44.1, 48, 88.2 and 96 kHz, `S24_LE` only (ALSA `plug` converts the other formats), the bit clock is always 64 fs
* All the controls act on both amplifiers

| Control | Values | Default |
|---|---|---|
| `Master Out` | 0 to 100, 0.5 dB steps: 100 is 0 dB, 1 is -49.5 dB, 0 is mute | 20 (-40 dB) |
| `EQ1 125 Hz`, `EQ2 400 Hz`, `EQ3 1.25 kHz`, `EQ4 4 kHz`, `EQ5 12.5 kHz` | -12 to +12 dB | 0 dB |
| `Bass`, `Treble` | -18 to +18 dB | 0 dB |
| `Bass Corner Freq`, `Treble Corner Freq` | Low, Mid, High | Mid |
| `DRC` | on, off | off |
| `DRC Attack Level` | -12 to 10 dBFS | 0 dBFS |
| `DRC Attack Rate` | 0.05 to 3 dB/ms | 2.25 dB/ms |
| `DRC Release Level` | -29 to 0 dB, relative to the attack level | -4 dB |
| `DRC Release Rate` | 0.01 to 0.5 dB/ms | 0.015 dB/ms |
| `High-Pass Filter` | on, off | on |
| `High-Pass Filter Freq` | 8 to 500 Hz | 8 Hz |
| `De-emphasis` | on, off | off |
| `Power Limiter` | -124 to 0 dB | 0 dB (no limit) |
| `Soft Clipping` | on, off | on |
| `Zero-Crossing` | on, off: change the volume only at a zero crossing of the signal | on |

The equalizer is bypassed when all its bands are at 0 dB.

De-emphasis works only at 44.1 and 48 kHz, the chip does not support it at the higher rates.

The signal path is: high-pass filter, `Master Out` volume, equalizer, bass and treble, power limiter.

The DRC measures the signal after bass and treble. When the peaks are above the attack level it lowers the volume, and
when the RMS value is below the release level it raises it again, up to the `Master Out` setting. It never makes the sound
louder. Because the volume comes first, at low volume the signal may never reach the attack level. With the default
attack level of 0 dBFS the DRC acts only when the EQ, bass or treble boost pushes the signal above full scale.
