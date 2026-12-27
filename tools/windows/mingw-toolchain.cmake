# CMake toolchain for the Windows x64 cross build (tools/windows/build.sh): llvm-mingw's clang,
# targeting x86_64-w64-mingw32 (UCRT). LLVM_MINGW names the toolchain's root (its bin/ holds the
# x86_64-w64-mingw32-* wrappers); SM_WIN_PREFIX the cross-built dependencies (zlib, zstd, libusb, SDL3).
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(NOT LLVM_MINGW)
  set(LLVM_MINGW "$ENV{LLVM_MINGW}")
endif()
if(NOT SM_WIN_PREFIX)
  set(SM_WIN_PREFIX "$ENV{SM_WIN_PREFIX}")
endif()
# try_compile projects re-read this file: pass both through.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LLVM_MINGW SM_WIN_PREFIX)

set(CMAKE_C_COMPILER "${LLVM_MINGW}/bin/x86_64-w64-mingw32-clang")
set(CMAKE_CXX_COMPILER "${LLVM_MINGW}/bin/x86_64-w64-mingw32-clang++")
set(CMAKE_RC_COMPILER "${LLVM_MINGW}/bin/x86_64-w64-mingw32-windres")
set(CMAKE_AR "${LLVM_MINGW}/bin/llvm-ar")
set(CMAKE_RANLIB "${LLVM_MINGW}/bin/llvm-ranlib")

set(CMAKE_FIND_ROOT_PATH "${LLVM_MINGW}/x86_64-w64-mingw32" "${SM_WIN_PREFIX}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# 64-bit off_t, fseeko/ftello and struct stat's st_size: disc images and data.arc are larger than 2 GB.
add_compile_definitions(_FILE_OFFSET_BITS=64)
# No libgcc_s / libc++ DLLs next to the exe: the runtime is linked in (the UCRT itself ships with Windows 10).
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
