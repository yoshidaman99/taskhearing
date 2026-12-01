# Focus guard: webcam frames (Media Foundation), face + landmarks (ONNX Runtime, CPU) and the
# looking / away logic. th_vision_core (attention only) needs no camera or models, for tests.
add_library(th_vision_core STATIC attention.cpp)
target_include_directories(th_vision_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)

add_library(th_vision STATIC camera.cpp face.cpp)
target_link_libraries(th_vision PUBLIC th_vision_core th_audio mfplat mf mfreadwrite mfuuid ole32)
