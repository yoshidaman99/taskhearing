# Phase 7 trainer: training data export, the Python worker runner, version registry and the
# quality gate. Training itself runs in trainer/train_lora.py (PyTorch), started only on demand.
add_library(th_trainer STATIC train.cpp gate.cpp)
target_link_libraries(th_trainer PUBLIC th_laya_clean th_tasks_ai th_engine)
target_compile_options(th_trainer PRIVATE /external:anglebrackets /external:W0)
