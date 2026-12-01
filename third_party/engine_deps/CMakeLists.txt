# One-time build of the GPU engine dependencies: llama.cpp + whisper.cpp sharing ONE ggml
# (llama.cpp's copy, a superset of whisper's), so both run in one process on one CUDA context.
#
# Built by build_engine_deps.ps1 and installed to third_party/engine (include/, lib/, bin/).
# Every network feature is off: no curl, no OpenSSL, no model downloads, no RPC.

cmake_minimum_required(VERSION 3.25)
project(th_engine_deps C CXX)

set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)

# ggml: CUDA for the RTX 3050 (sm_86) only, CPU backend tuned to this CPU.
set(GGML_CUDA ON CACHE BOOL "" FORCE)
set(GGML_NATIVE ON CACHE BOOL "" FORCE)
set(GGML_RPC OFF CACHE BOOL "" FORCE)
set(GGML_BACKEND_DL OFF CACHE BOOL "" FORCE)
set(CMAKE_CUDA_ARCHITECTURES 86 CACHE STRING "" FORCE)

# llama.cpp: library only.
set(LLAMA_BUILD_COMMON OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_APP OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_UI OFF CACHE BOOL "" FORCE)
set(LLAMA_USE_PREBUILT_UI OFF CACHE BOOL "" FORCE)
set(LLAMA_CONNECT OFF CACHE BOOL "" FORCE)
set(LLAMA_OPENSSL OFF CACHE BOOL "" FORCE)
set(LLAMA_SUBPROCESS OFF CACHE BOOL "" FORCE)
set(LLAMA_TESTS_INSTALL OFF CACHE BOOL "" FORCE)
set(LLAMA_TOOLS_INSTALL OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_IS_DEV OFF CACHE BOOL "" FORCE)
add_subdirectory(../src/llama.cpp llama)

# whisper.cpp: library only, reuses the ggml target defined above.
set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(WHISPER_CURL OFF CACHE BOOL "" FORCE)
set(WHISPER_SDL2 OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_IS_DEV OFF CACHE BOOL "" FORCE)
add_subdirectory(../src/whisper.cpp whisper)
