# LightSABRE DAC

```
dtoverlay=lightsabre
```

The ALSA card is `LightSABRE`.

* Playback: 44.1, 48, 88.2, 96, 176.4, 192, 352.8 and 384 kHz, `S16_LE`, `S24_LE` and `S32_LE`, the bit clock is always 64 fs
* PCM only, no DSD and no DoP: DSD files must be converted to PCM
* The DAC runs from its own 100 MHz oscillator, the Raspberry Pi makes the I2S clocks

| Control | Values | Default |
|---|---|---|
| `Master Out` | 0 to 100, 0.5 dB steps: 100 is 0 dB, 1 is -49.5 dB, 0 is mute | 20 (-40 dB), not muted |
| `Filter` | Fast Roll-Off, Slow Roll-Off, Minimum Phase | Fast Roll-Off |
| `De-emphasis` | on, off: only at 44.1 and 48 kHz | off |
| `Automute` | on, off: mutes the output when the music stays below -95 dBFS | off |
| `Phase` | Normal, Inverted | Normal |
| `Channels` | Stereo, Left, Right, Swapped | Stereo |
| `Balance` | Left 9 dB to Right 9 dB, 0.5 dB steps | Centre |

`Balance` follows the music, not the speaker: Left always favours the left music channel, also with `Channels` on Swapped.

| LED | On when |
|---|---|
| D3 | muted |
| D4 | locked |
