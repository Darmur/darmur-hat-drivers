# darmur-hat-drivers

Kernel modules and device tree overlays for my Raspberry Pi HATs, packaged for the Volumio image.

| HAT | Overlay | Module | Usage |
|---|---|---|---|
| [BassFly-uHAT](https://github.com/Darmur/bassfly-uhat) | `bassfly` | `snd-soc-tfa9879`, `snd-soc-inmp441` (microphones) | [options and controls](docs/bassfly-uhat.md) |
| BassMantis-uHAT | `bassmantis` | `snd-soc-aw8898`, `snd-soc-inmp441` (microphones) | [options and controls](docs/bassmantis-uhat.md) |
| [BassOwl-HAT](https://github.com/Darmur/bassowl-hat) | `bassowl` | `snd-soc-tas5825m` | [options and controls](docs/bassowl-hat.md) |
| [BassCrab-uHAT](https://github.com/Darmur/basscrab-uhat) | `basscrab` | `snd-soc-basscrab` | [options and controls](docs/basscrab-uhat.md) |
| [LightSABRE DAC](https://github.com/Darmur/lightsabre-dac) | `lightsabre` | `snd-soc-es9018k2m` | [options and controls](docs/lightsabre-dac.md) |
| ZeroDAC | `zerodac` | `snd-soc-es9039q2m` | [options and controls](docs/zerodac.md) |

## Build

```
cd build-script
./download_build.sh    # download the kernel source, apply the patch, build, create the package
./re-build.sh          # build again after a change in the source tree
```

The package is `output/modules-rpi-<kernel version>-darmur-hat.tar.gz`. It has the modules for all the kernels
of the Volumio image (`+`, `-v7+`, `-v7l+`, `-v8+`) and the overlays.

`install_deps_gcc_11.sh` installs the needed packages and compilers. The changed files are in `source_files/`, for reading.

The patches are in `patch/<kernel series>/`, one for each HAT. They are applied in the order of their number, so each patch
must be made on top of the previous ones. For a new HAT, also add its modules and overlay to both build scripts, and its page to `docs/`.

For a new kernel version, add its `rpi-firmware` commit and patch folder to `download_build.sh` and `re-build.sh`.
