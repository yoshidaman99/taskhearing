# GPU engine: whisper.cpp + llama.cpp (one shared ggml), built once by
# third_party/build_engine_deps.ps1 into third_party/engine (CUDA) or third_party/engine_vulkan
# (-Vulkan). TH_ENGINE_DIR and TH_GPU come from the top-level CMakeLists.txt.
# ProgramW6432 is the 64-bit Program Files even when the build shell reports the x86 one.
set(TH_CUDA_BIN "$ENV{ProgramW6432}/NVIDIA GPU Computing Toolkit/CUDA/v13.4/bin/x64")

foreach(lib ggml-base ggml llama whisper)
  add_library(th_${lib} SHARED IMPORTED GLOBAL)
  set_target_properties(th_${lib} PROPERTIES
    IMPORTED_LOCATION ${TH_ENGINE_DIR}/bin/${lib}.dll
    IMPORTED_IMPLIB ${TH_ENGINE_DIR}/lib/${lib}.lib
    INTERFACE_INCLUDE_DIRECTORIES ${TH_ENGINE_DIR}/include)
endforeach()

file(GLOB TH_ENGINE_DLLS ${TH_ENGINE_DIR}/bin/*.dll)
# Vulkan needs nothing extra: vulkan-1.dll comes with every GPU driver.
if(TH_GPU STREQUAL "vulkan")
  set(TH_ENGINE_RUNTIME ${TH_ENGINE_DLLS} CACHE INTERNAL "")
else()
  set(TH_ENGINE_RUNTIME ${TH_ENGINE_DLLS}
    ${TH_CUDA_BIN}/cudart64_13.dll ${TH_CUDA_BIN}/cublas64_13.dll ${TH_CUDA_BIN}/cublasLt64_13.dll
    CACHE INTERNAL "")
endif()

# The app code is the same for both engines (Setup picks the DLL set per PC); TH_GPU only chooses
# which set the dev build links against and copies next to the exe.
add_library(th_engine STATIC vram.cpp asr_whisper.cpp llm_qwen.cpp gpu_scheduler.cpp engine.cpp)
target_include_directories(th_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(th_engine PUBLIC th_whisper th_llama th_ggml th_ggml-base dxgi)
# Third-party headers: keep our /W4 strict for our code only.
target_compile_options(th_engine PRIVATE /external:anglebrackets /external:W0)

function(th_copy_engine_runtime target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${TH_ENGINE_RUNTIME} $<TARGET_FILE_DIR:${target}>)
endfunction()
