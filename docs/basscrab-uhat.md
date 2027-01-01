# BassCrab-uHAT

```
dtoverlay=basscrab                   # line-out and headphone output
dtoverlay=basscrab,line-in           # also enable the line input
dtoverlay=basscrab,mic-in            # also enable the microphone input
dtoverlay=basscrab,line-in,mic-in    # both, one at a time
```

The codec supports an I2C bus speed up to 400 kHz. If `/boot/userconfig.txt` sets a higher `i2c_arm_baudrate`, lower it:
above 400 kHz, volume and mute commands can fail.

The ALSA card is `BassCrab`.

* Playback: 44.1, 48 and 96 kHz, `S16_LE`, `S24_LE` and `S32_LE`, the bit clock is always 64 fs
* The codec makes the I2S clocks from its own 12.288 MHz oscillator

| Control | Values | Default |
|---|---|---|
| `Master Out` | 0 to 100, 0.5 dB steps: 100 is 0 dB, 1 is -49.5 dB, 0 is mute | 20 (-40 dB), not muted |
| `Headphone Level` | -20 to +6 dB, 0.5 dB steps, and mute | 0 dB, not muted |
| `Line Level` | -8.5 to +6 dB, 0.5 dB steps, and mute | +0.5 dB, the highest without clipping, not muted |
| `Bass` (low shelf, 600 Hz), `Treble` (high shelf, 6 kHz) | -12 to +6 dB | 0 dB |
| `EQ1 125 Hz`, `EQ2 400 Hz`, `EQ3 1.25 kHz`, `EQ4 4 kHz`, `EQ5 12.5 kHz` | -12 to +6 dB | 0 dB |

`Headphone Level` and `Line Level` act on one output only, all other controls on both.

With `line-in`, with `mic-in`, or with both:

| Control | Values | Default |
|---|---|---|
| `Input Level` | 0 to 22.5 dB, 1.5 dB steps, and mute | 0 dB, not muted |
| `Input -6 dB` | on, off: lowers `Input Level` by 6 dB | off |

Only with `mic-in`, alone or together with `line-in`:

| Control | Values | Default |
|---|---|---|
| `Mic Gain` | 0, 20, 30, 40 dB | 30 dB |
| `Mic Supply` | 1.25 to 3.00 V, 0.25 V steps | 3.00 V |
| `Mic Resistor` | 2, 4, 8 kOhm, in series with the supply | 2 kOhm |

Only with both `line-in` and `mic-in`:

| Control | Values | Default |
|---|---|---|
| `Input Source` | Mic In, Line In | Line In |

Playback and recording must use the same sample rate.
