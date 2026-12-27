# Xenium-Tools
A tool to perform some basic functions to support the OpenXenium modchip on the Original Xbox console.  
See https://github.com/Ryzee119/OpenXenium. Shout out to Ryzee119 for making the inital application!

* Basic detection that the Xenium modchip is working
* Cycle the RGB led
* Dump the full flash memory of the modchip to the Xbox harddrive.
* Write a full flash dump to the Xenium
* Write a XeniumOS v2.3.1 update file to the modchip.
* Supports 4MB OpenXeniums, to write PrometheOS or XeniumOS, once they have the updated CPLD code and a 4MB flash.
- Macronix MX29LV320T / MX29LV320ET AMD / Spansion AM29LV320DT, S29AL032D Fujitsu MBM29LV320TE ST / Numonyx M29W320DT
* Run the shell script to build xbe if you ever need to.

<img src=".github/image.png" alt="basic" width="75%"/>

## CPLD update
- https://github.com/n0tarman/OpenXenium has the CPLD code for 4MB support

## Build (Original Xbox)
Setup [nxdk](https://github.com/XboxDev/nxdk/) dependancies.
```
git clone --recursive https://github.com/Ryzee119/Xenium-Tools.git
cd lib/nxdk
./bin/active
make NXDK_ONLY=y
make tools
cd ../../
mkdir build && cd build
cmake .. -DCMAKE_TOOLCHAIN_FILE=lib/nxdk/share/toolchain-nxdk.cmake
cmake --build .
```


