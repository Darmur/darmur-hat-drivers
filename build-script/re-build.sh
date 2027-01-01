#!/bin/bash

CPU=8
KERNEL_VERSION="6.12.75"

case $KERNEL_VERSION in
    "6.12.75")
      KERNEL_COMMIT="98655d3ccedba33aeadd0e550229f1496c5bf6f9"
      PATCH="6.12.x"
      ;;
esac

echo "!!!  Build modules for kernel ${KERNEL_VERSION}  !!!"

echo "!!!  Build RPi0 kernel and modules  !!!"
cd linux-${KERNEL_VERSION}+/
KERNEL=kernel
make -j${CPU} ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- bcmrpi_defconfig
make -j${CPU} ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- zImage modules dtbs
cd ..
echo "!!!  RPi0 build done  !!!"
echo "-------------------------"

echo "!!!  Build RPi2 kernel and modules  !!!"
cd linux-${KERNEL_VERSION}-v7+/
KERNEL=kernel7
make -j${CPU} ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- bcm2709_defconfig
make -j${CPU} ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- zImage modules dtbs
cd ..
echo "!!!  RPi2 build done  !!!"
echo "-------------------------"

echo "!!!  Build RPi3/4 32-bit kernel and modules  !!!"
cd linux-${KERNEL_VERSION}-v7l+/
KERNEL=kernel7l
make -j${CPU} ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- bcm2711_defconfig
make -j${CPU} ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- zImage modules dtbs
cd ..
echo "!!!  RPi3/4 build 32-bit done  !!!"
echo "-------------------------"

echo "!!!  Build RPi3/4/5 64-bit kernel and modules  !!!"
cd linux-${KERNEL_VERSION}-v8+/
KERNEL=kernel8
make -j${CPU} ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- bcm2711_defconfig
make -j${CPU} ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- Image modules dtbs
cd ..
echo "!!!  RPi3/4/5 64-bit build done  !!!"
echo "-------------------------"

echo "!!!  Compressing modules with XZ  !!!"

xz -f linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-tfa9879.ko
xz -f linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-tfa9879.ko
xz -f linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-tfa9879.ko
xz -f linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-tfa9879.ko

xz -f linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-inmp441.ko
xz -f linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-inmp441.ko
xz -f linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-inmp441.ko
xz -f linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-inmp441.ko

xz -f linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-aw8898.ko
xz -f linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-aw8898.ko
xz -f linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-aw8898.ko
xz -f linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-aw8898.ko

xz -f linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-tas5825m.ko
xz -f linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-tas5825m.ko
xz -f linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-tas5825m.ko
xz -f linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-tas5825m.ko

xz -f linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-basscrab.ko
xz -f linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-basscrab.ko
xz -f linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-basscrab.ko
xz -f linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-basscrab.ko

xz -f linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-es9018k2m.ko
xz -f linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-es9018k2m.ko
xz -f linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-es9018k2m.ko
xz -f linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-es9018k2m.ko

xz -f linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-es9039q2m.ko
xz -f linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-es9039q2m.ko
xz -f linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-es9039q2m.ko
xz -f linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-es9039q2m.ko

echo "!!!  Creating archive  !!!"
rm -rf modules-rpi-${KERNEL_VERSION}-darmur-hat/

mkdir -p modules-rpi-${KERNEL_VERSION}-darmur-hat/boot/overlays
mkdir -p modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}+/kernel/sound/soc/codecs/
mkdir -p modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7+/kernel/sound/soc/codecs/
mkdir -p modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7l+/kernel/sound/soc/codecs/
mkdir -p modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v8+/kernel/sound/soc/codecs/

cp linux-${KERNEL_VERSION}+/arch/arm/boot/dts/overlays/bassfly.dtbo modules-rpi-${KERNEL_VERSION}-darmur-hat/boot/overlays
cp linux-${KERNEL_VERSION}+/arch/arm/boot/dts/overlays/bassmantis.dtbo modules-rpi-${KERNEL_VERSION}-darmur-hat/boot/overlays
cp linux-${KERNEL_VERSION}+/arch/arm/boot/dts/overlays/bassowl.dtbo modules-rpi-${KERNEL_VERSION}-darmur-hat/boot/overlays
cp linux-${KERNEL_VERSION}+/arch/arm/boot/dts/overlays/basscrab.dtbo modules-rpi-${KERNEL_VERSION}-darmur-hat/boot/overlays
cp linux-${KERNEL_VERSION}+/arch/arm/boot/dts/overlays/lightsabre.dtbo modules-rpi-${KERNEL_VERSION}-darmur-hat/boot/overlays
cp linux-${KERNEL_VERSION}+/arch/arm/boot/dts/overlays/zerodac.dtbo modules-rpi-${KERNEL_VERSION}-darmur-hat/boot/overlays

cp linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-tfa9879.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-tfa9879.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-tfa9879.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7l+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-tfa9879.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v8+/kernel/sound/soc/codecs/

cp linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-inmp441.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-inmp441.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-inmp441.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7l+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-inmp441.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v8+/kernel/sound/soc/codecs/

cp linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-aw8898.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-aw8898.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-aw8898.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7l+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-aw8898.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v8+/kernel/sound/soc/codecs/

cp linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-tas5825m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-tas5825m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-tas5825m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7l+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-tas5825m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v8+/kernel/sound/soc/codecs/

cp linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-basscrab.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-basscrab.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-basscrab.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7l+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-basscrab.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v8+/kernel/sound/soc/codecs/

cp linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-es9018k2m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-es9018k2m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-es9018k2m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7l+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-es9018k2m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v8+/kernel/sound/soc/codecs/

cp linux-${KERNEL_VERSION}+/sound/soc/codecs/snd-soc-es9039q2m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7+/sound/soc/codecs/snd-soc-es9039q2m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v7l+/sound/soc/codecs/snd-soc-es9039q2m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v7l+/kernel/sound/soc/codecs/
cp linux-${KERNEL_VERSION}-v8+/sound/soc/codecs/snd-soc-es9039q2m.ko* modules-rpi-${KERNEL_VERSION}-darmur-hat/lib/modules/${KERNEL_VERSION}-v8+/kernel/sound/soc/codecs/

tar -czvf modules-rpi-${KERNEL_VERSION}-darmur-hat.tar.gz modules-rpi-${KERNEL_VERSION}-darmur-hat/ --owner=0 --group=0
md5sum modules-rpi-${KERNEL_VERSION}-darmur-hat.tar.gz > modules-rpi-${KERNEL_VERSION}-darmur-hat.md5sum.txt
sha1sum modules-rpi-${KERNEL_VERSION}-darmur-hat.tar.gz > modules-rpi-${KERNEL_VERSION}-darmur-hat.sha1sum.txt
rm -rf modules-rpi-${KERNEL_VERSION}-darmur-hat/
mkdir -p ../output
mv modules-rpi-${KERNEL_VERSION}-darmur-hat* ../output/

echo "!!!  Done  !!!"
