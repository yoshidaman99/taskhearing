# Windows toasts (C++/WinRT from the Windows SDK) and small generated sounds (waveOut): nothing downloaded.
add_library(th_notify STATIC toast.cpp sound.cpp speech.cpp)
target_include_directories(th_notify PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(th_notify PUBLIC windowsapp winmm ole32 sapi)
target_compile_options(th_notify PRIVATE /external:anglebrackets /external:W0 /bigobj)
