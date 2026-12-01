# Tasks, calendar and alarms. th_tasks_core needs no GPU; th_tasks_ai adds the task extractor.
add_library(th_tasks_core STATIC dates.cpp recurrence.cpp planner.cpp ics.cpp json.cpp)
target_include_directories(th_tasks_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(th_tasks_core PUBLIC th_laya_core)
if(TH_HAVE_ENGINE)
  add_library(th_tasks_ai STATIC extractor.cpp)
  target_link_libraries(th_tasks_ai PUBLIC th_tasks_core th_engine)
  target_compile_options(th_tasks_ai PRIVATE /external:anglebrackets /external:W0)
endif()
