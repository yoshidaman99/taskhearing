# Laya v1. th_laya_core needs no GPU (text, database, corrections memory, data folder);
# th_laya_clean adds the Qwen cleanup on top of the GPU engine.
add_library(th_laya_core STATIC text.cpp store.cpp memory.cpp files.cpp db.cpp)
target_include_directories(th_laya_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
# SQLite: SQLite3 Multiple Ciphers (third_party/sqlite3mc), encrypted; key wrapped by DPAPI (crypt32).
target_link_libraries(th_laya_core PUBLIC th_sqlite bcrypt crypt32 advapi32)
if(TH_HAVE_ENGINE)
  add_library(th_laya_clean STATIC laya.cpp app_setup.cpp)
  target_link_libraries(th_laya_clean PUBLIC th_laya_core th_engine th_audio)
  target_compile_options(th_laya_clean PRIVATE /external:anglebrackets /external:W0)
endif()
