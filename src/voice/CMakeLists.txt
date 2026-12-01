# Who is speaking (voiceprints for "Them"), on the CPU with ONNX Runtime.
add_library(th_voice STATIC voice.cpp)
target_include_directories(th_voice PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(th_voice PUBLIC th_audio)
