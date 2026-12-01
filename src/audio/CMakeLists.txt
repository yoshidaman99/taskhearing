set(TH_ORT_DIR ${CMAKE_SOURCE_DIR}/third_party/onnxruntime)
set(TH_DML_DIR ${CMAKE_SOURCE_DIR}/third_party/directml/bin/x64-win)

add_library(onnxruntime SHARED IMPORTED GLOBAL)
set_target_properties(onnxruntime PROPERTIES
  IMPORTED_LOCATION ${TH_ORT_DIR}/runtimes/win-x64/native/onnxruntime.dll
  IMPORTED_IMPLIB ${TH_ORT_DIR}/runtimes/win-x64/native/onnxruntime.lib
  INTERFACE_INCLUDE_DIRECTORIES ${TH_ORT_DIR}/build/native/include)

# DLLs every exe using th_audio needs beside it (Windows ships an older onnxruntime.dll in
# System32; the copy next to the exe wins).
set(TH_RUNTIME_DLLS
  ${TH_ORT_DIR}/runtimes/win-x64/native/onnxruntime.dll
  ${TH_ORT_DIR}/runtimes/win-x64/native/onnxruntime_providers_shared.dll
  ${TH_DML_DIR}/DirectML.dll
  CACHE INTERNAL "")

add_library(th_audio STATIC
  echo_guard.cpp
  live_source.cpp
  resampler.cpp
  wasapi_capture.cpp
  segmenter.cpp
  vad.cpp
  silero_vad.cpp
  onnx_session.cpp
  fft.cpp
  deep_filter.cpp
  model_paths.cpp
  wav_writer.cpp
  process_util.cpp
)
target_include_directories(th_audio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(th_audio PUBLIC ole32 avrt mmdevapi uuid dxgi onnxruntime)

function(th_copy_runtime target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${TH_RUNTIME_DLLS} $<TARGET_FILE_DIR:${target}>)
endfunction()
