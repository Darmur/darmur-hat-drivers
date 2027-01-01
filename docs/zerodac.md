# ZeroDAC

```
dtoverlay=zerodac
```

The ALSA card is `ZeroDAC`.

* Playback: 44.1, 48, 88.2, 96, 176.4, 192, 352.8 and 384 kHz, `S16_LE`, `S24_LE` and `S32_LE`, the bit clock is always 64 fs
* DSD64 and DSD128 as DoP, recognised automatically
* The DAC runs from its own 50 MHz oscillator, the Raspberry Pi makes the I2S clocks
* White RCA jack is left, red is right

| Control | Values | Default |
|---|---|---|
| `Master Out` | 0 to 100, 0.5 dB steps: 100 is 0 dB, 1 is -49.5 dB, 0 is mute | 20 (-40 dB), not muted |
| `Filter` | Minimum Phase, Linear Phase Fast Apodizing, Linear Phase Fast, Linear Phase Fast Low Ripple, Linear Phase Slow, Minimum Phase Fast, Minimum Phase Slow, Minimum Phase Slow Low Dispersion | Minimum Phase |
| `Automute` | on, off: mutes the output when the music stays below -95 dBFS | off |
| `Phase` | Normal, Inverted | Normal |
| `Channels` | Stereo, Left, Right, Swapped | Stereo |
| `Balance` | Left 9 dB to Right 9 dB, 0.5 dB steps | Centre |

`Balance` follows the music, not the speaker: Left always favours the left music channel, also with `Channels` on Swapped.

| LED | On when |
|---|---|
| D5 | locked |
