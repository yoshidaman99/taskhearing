# Focus / ADHD tools. th_focus_core needs no GPU; th_focus_ai adds "Break it down".
add_library(th_focus_core STATIC focus.cpp eod.cpp)
target_include_directories(th_focus_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(th_focus_core PUBLIC th_tasks_core)
if(TH_HAVE_ENGINE)
  add_library(th_focus_ai STATIC breakdown.cpp summary.cpp)
  target_link_libraries(th_focus_ai PUBLIC th_focus_core th_tasks_core th_engine)
  target_compile_options(th_focus_ai PRIVATE /external:anglebrackets /external:W0)
endif()
