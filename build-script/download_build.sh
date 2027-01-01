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
echo "!!!  Download kernel hash info  !!!"
wget -N https://raw.githubusercontent.com/raspberrypi/rpi-firmware/${KERNEL_COMMIT}/git_hash
GIT_HASH="$(cat git_hash)"
rm git_hash

echo "!!!  Download kernel source  !!!"
wget https://github.com/raspberrypi/linux/archive/${GIT_HASH}.tar.gz

echo "!!!  Extract kernel source  !!!"
rm -rf linux-${KERNEL_VERSION}+/
tar xvzf ${GIT_HASH}.tar.gz
rm ${GIT_HASH}.tar.gz
mv linux-${GIT_HASH}/ linux-${KERNEL_VERSION}+/

echo "!!!  Create git repo and apply patches  !!!"
cd linux-${KERNEL_VERSION}+/
git init
git add --all
git commit -m "extracted files"
if ls ../../patch/${PATCH}/*.patch > /dev/null 2>&1; then
  cp ../../patch/${PATCH}/*.patch .
  for p in *.patch; do
    echo "!!!  Apply ${p}  !!!"
    git apply ${p} || { echo "!!!  ${p} failed, stop  !!!"; exit 1; }
  done
else
  echo "!!!  WARNING: no patches in patch/${PATCH}/, build without patches  !!!"
fi
git status
cd ..

echo "!!!  Copy source files for other variants  !!!"
rm -rf linux-${KERNEL_VERSION}-v7+/
rm -rf linux-${KERNEL_VERSION}-v7l+/
rm -rf linux-${KERNEL_VERSION}-v8+/
cp -r linux-${KERNEL_VERSION}+/ linux-${KERNEL_VERSION}-v7+/
cp -r linux-${KERNEL_VERSION}+/ linux-${KERNEL_VERSION}-v7l+/
cp -r linux-${KERNEL_VERSION}+/ linux-${KERNEL_VERSION}-v8+/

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
