# Google Calendar sync. th_gcal_core has no network code (the HTTP function is passed in), so the
# app and the tests can link it; th_gcal.exe adds WinHTTP and is the only program that goes online.
add_library(th_gcal_core STATIC gcal.cpp)
target_include_directories(th_gcal_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(th_gcal_core PUBLIC th_tasks_core)

add_executable(th_gcal th_gcal.cpp)
target_link_libraries(th_gcal PRIVATE th_gcal_core winhttp ws2_32 bcrypt shell32)
set_target_properties(th_gcal PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/src/app)  # next to TaskHearing.exe
