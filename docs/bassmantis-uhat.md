# BassMantis-uHAT

```
dtoverlay=bassmantis         # left and right amplifier
dtoverlay=bassmantis,mono    # both amplifiers play (left + right) / 2
dtoverlay=bassmantis,swap    # swap the left and right amplifier
dtoverlay=bassmantis,mic     # enable the two I2S microphones, off by default
```

The parameters can be combined: `dtoverlay=bassmantis,mono,mic`. With both `mono` and `swap`, `mono` is used.
`swap` does not change the microphones.

The ALSA card is `BassMantis`: device 0 is the playback, device 1 the microphones (only with `mic`).

Playback and recording share the sample rate, as on the BassFly-uHAT: use the `plughw` device for both.

* Playback: 44.1, 48 and 96 kHz, `S24_LE` only (ALSA `plug` converts the other formats and rates), the bit clock is always 64 fs
* All the controls act on both amplifiers

| Control | Values | Default |
|---|---|---|
| `Master Out` | 0 to 100, 0.5 dB steps: 100 is 0 dB, 1 is -49.5 dB, 0 is -95.5 dB | 20 (-40 dB) |
| `Input Level` | 0 dB, -6 dB | -6 dB |
| `Boost Mode` | Disabled, Force, Adaptive, Smart | Smart |
| `Boost Voltage` | 6.5 to 9.5 V | 7.5 V |
| `Boost Current Limit` | 2.75 to 4.5 A | 3 A |
| `Boost Hold Time` | 1.3 ms to 2.7 s | 340 ms |
| `Limiter` | on, off | off |
| `Limiter Attack Level` | -18 to 0 dBFS | -8 dBFS |
| `Limiter Attack Time` | 0.1 to 1000 ms for 0.5 dB | 20 ms |
| `Limiter Release Level` | -18 to 0 dBFS | -9 dBFS |
| `Limiter Release Time` | 0.1 to 1000 ms for 0.5 dB | 20 ms |
| `Limiter Hold Time` | 0.2 to 40 ms | 1.2 ms |

The boost converter raises the supply of the output stage above 5 V:

* `Disabled`: never, the output stage runs from the 5 V supply
* `Force`: always
* `Adaptive`: only when the signal is loud, always to the full `Boost Voltage`
* `Smart`: only when the signal is loud, in steps up to the `Boost Voltage`

The signal path is: `Input Level`, limiter, `Master Out` volume.
