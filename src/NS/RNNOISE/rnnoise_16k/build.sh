export PATH=/opt/arm-sigmastar-linux-uclibcgnueabihf-9.1.0/bin:$PATH
export CXX=arm-sigmastar-linux-uclibcgnueabihf-g++
export CC=arm-sigmastar-linux-uclibcgnueabihf-gcc
./autogen.sh --host=arm-sigmastar-linux-uclibcgnueabihf
./configure --host=arm-sigmastar-linux-uclibcgnueabihf
make