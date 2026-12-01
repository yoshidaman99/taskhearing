# The app's listening pipeline: capture -> Whisper -> Laya -> task organizer (needs the engine).
add_library(th_pipeline STATIC listener.cpp)
target_include_directories(th_pipeline PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(th_pipeline PUBLIC th_laya_clean th_tasks_ai th_audio th_engine th_voice)
target_compile_options(th_pipeline PRIVATE /external:anglebrackets /external:W0)
