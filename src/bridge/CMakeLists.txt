# The Brave extension's helper (Native Messaging over stdin/stdout; no network). Needs no GPU.
add_executable(th_native_host native_host.cpp)
target_link_libraries(th_native_host PRIVATE th_focus_core th_tasks_core)
set_target_properties(th_native_host PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/src/app)  # next to TaskHearing.exe
