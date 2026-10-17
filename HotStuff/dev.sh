#!/bin/sh
# dev.sh <target...> : configure (once) + build Release targets from Git Bash.
export PATH="/c/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin:$PATH"
unset CXX CC
cd "$(dirname "$0")"
[ -f build/CMakeCache.txt ] || cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -T "version=14.44" \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../vcpkg/scripts/buildsystems/vcpkg.cmake" ${HOTSTUFF_CMAKE_ARGS} >/dev/null || exit 1
for t in "$@"; do cmake --build build --config Release --target "$t" -- -m -v:q -nologo 2>&1 | grep -E " error |warning C4(244|305|267)?[0-9]*:" | grep -v "C4244\|C4305\|C4267" ; done
exit 0
