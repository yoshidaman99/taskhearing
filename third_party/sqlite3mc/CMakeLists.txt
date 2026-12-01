# SQLite3 Multiple Ciphers 2.7.1 (SQLite 3.54.1), MIT licence: utelle/SQLite3MultipleCiphers.
# Downloaded once (SHA-256 checked against the release's SHA256SUMS), built into the programs.
# Encryption in SQLCipher 4 format (AES-256-CBC, HMAC-SHA512 per page); the key comes from
# Windows DPAPI (src/laya/db.cpp). Temp tables stay in memory, deleted data is overwritten.
add_library(th_sqlite STATIC sqlite3mc_amalgamation.c)
target_include_directories(th_sqlite PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(th_sqlite PUBLIC SQLITE_API=)
target_compile_definitions(th_sqlite PRIVATE
  CODEC_TYPE=CODEC_TYPE_SQLCIPHER
  SQLITE_THREADSAFE=1
  SQLITE_TEMP_STORE=3
  SQLITE_SECURE_DELETE=1
  SQLITE_DQS=0
  SQLITE_OMIT_LOAD_EXTENSION=1
  SQLITE_DEFAULT_WAL_SYNCHRONOUS=1)
target_compile_options(th_sqlite PRIVATE /W0 /wd4996)
target_link_libraries(th_sqlite PUBLIC bcrypt)
