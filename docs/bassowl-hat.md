# BassOwl-HAT

```
dtoverlay=bassowl         # left and right channel
dtoverlay=bassowl,mono    # both outputs play (left + right) / 2
dtoverlay=bassowl,swap    # swap the left and right channel
```

With both `mono` and `swap`, `mono` is used.

From Rev1.0 to Rev1.2 the printed labels are swapped: left is OUT-B, right is OUT-A.

The ALSA card is `BassOwl`.

* Playback: 44.1, 48, 88.2, 96, 176.4 and 192 kHz, `S16_LE`, `S24_LE` and `S32_LE`, the bit clock is always 64 fs

| Control | Values | Default |
|---|---|---|
| `Master Out` | 0 to 100, 0.5 dB steps: 100 is 0 dB, 1 is -49.5 dB, 0 is mute | 20 (-40 dB) |
| `Bass` (low shelf, 600 Hz), `Treble` (high shelf, 6 kHz) | -12 to +12 dB | 0 dB |
| `Balance` | Left 12 dB to Right 12 dB | Centre |
| `EQ1 63 Hz`, `EQ2 160 Hz`, `EQ3 400 Hz`, `EQ4 1 kHz`, `EQ5 2.5 kHz`, `EQ6 6.3 kHz`, `EQ7 16 kHz` | -12 to +12 dB | 0 dB |
| `High-Pass Filter` | Off, 20 to 80 Hz | 20 Hz |
| `Limiter` | On, Off | Off |
| `Limiter Attack Time` | 1 to 100 ms | 5 ms |
| `Limiter Level` | -24 to 0 dBFS | -6 dBFS |
| `Limiter Release Time` | 50 to 1000 ms | 200 ms |
| `Output Analog Gain` | -15.5 to 0 dB | -8 dB |
| `Output Auto Mute` | On, Off | On |
| `Output Modulation` | BD, 1SPW | BD |
| `Output Switching Freq` | 384, 480, 576, 768 kHz | 384 kHz |

`Output Analog Gain`: 0 dB is 29.5 V peak, -8 dB is 11.7 V peak. Set it according to the power supply voltage.

`Output Modulation` and `Output Switching Freq` change at the next playback start.
