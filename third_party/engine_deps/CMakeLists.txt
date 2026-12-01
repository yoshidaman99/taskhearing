# One-time build of the GPU engine dependencies: llama.cpp + whisper.cpp sharing ONE ggml
# (llama.cpp's copy, a superset of whisper's), so both run in one process on one GPU context.
#
# Built by build_engine_deps.ps1 and installed to third_party/engine (CUDA, NVIDIA) or
# third_party/engine_vulkan (-Vulkan: AMD, Intel Arc, any Vulkan 1.2 GPU). Each has include/, lib/, bin/.
# Every network feature is off: no curl, no OpenSSL, no model downloads, no RPC.

cmake_minimum_required(VERSION 3.25)
project(th_engine_deps C CXX)

set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)

# ggml, portable so one installer runs on other PCs:
# - CPU: the AVX2 baseline (Intel Haswell 2013+, every AMD Ryzen), not tuned to the build PC.
#   No AVX-VNNI or AVX-512: those would crash ("illegal instruction") on CPUs without them.
# - CUDA: real code for RTX 20 (sm_75), 30 (sm_86), 40 (sm_89) and 50 (sm_120), plus sm_120 PTX
#   so newer cards can compile it on first run. CUDA 13 dropped GTX 10-series and older.
# - Vulkan (TH_GPU=vulkan): one build for every vendor; shaders are compiled to SPIR-V at build time.
set(TH_GPU "cuda" CACHE STRING "GPU backend: cuda or vulkan")
if(TH_GPU STREQUAL "vulkan")
  set(GGML_VULKAN ON CACHE BOOL "" FORCE)
  set(GGML_CUDA OFF CACHE BOOL "" FORCE)
else()
  set(GGML_CUDA ON CACHE BOOL "" FORCE)
  set(GGML_VULKAN OFF CACHE BOOL "" FORCE)
endif()
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
foreach(opt GGML_SSE42 GGML_AVX GGML_AVX2 GGML_BMI2 GGML_FMA GGML_F16C)
  set(${opt} ON CACHE BOOL "" FORCE)
endforeach()
foreach(opt GGML_AVX_VNNI GGML_AVX512 GGML_AVX512_VBMI GGML_AVX512_VNNI GGML_AVX512_BF16 GGML_AMX_TILE GGML_AMX_INT8 GGML_AMX_BF16)
  set(${opt} OFF CACHE BOOL "" FORCE)
endforeach()
set(GGML_RPC OFF CACHE BOOL "" FORCE)
set(GGML_BACKEND_DL OFF CACHE BOOL "" FORCE)
set(CMAKE_CUDA_ARCHITECTURES "75-real;86-real;89-real;120-real;120-virtual" CACHE STRING "" FORCE)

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
