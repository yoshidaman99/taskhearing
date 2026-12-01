# TaskHearing.exe: the Qt Quick desktop app (Qt 6.8 LTS in third_party/qt, LGPL, linked as DLLs).
find_package(Qt6 6.8 REQUIRED COMPONENTS Quick QuickControls2 Widgets)
qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(TaskHearing WIN32 main.cpp controller.cpp focus_controller.cpp train_controller.cpp gcal_controller.cpp meeting_controller.cpp people_controller.cpp eod_controller.cpp guard_controller.cpp frameless.cpp frameless.h controller.h taskhearing.rc)

set(TH_QML Main.qml Theme.qml MeetingClock.qml BottomNav.qml LivePage.qml InboxPage.qml TasksPage.qml CalendarPage.qml
    AlarmBanner.qml SmallButton.qml Chip.qml AgendaItem.qml EventDialog.qml Icon.qml
    TodayPage.qml SettingsPage.qml TaskDetailDialog.qml FocusRing.qml NowCard.qml ParkingPopup.qml MiniBar.qml Stepper.qml MeetingsPage.qml
    MeetingBadge.qml NameSpeakerDialog.qml EodDialog.qml FocusGuardWindow.qml GuardTrainWindow.qml CaptionButtons.qml)
set(TH_QML_FILES)
foreach(f ${TH_QML})
  set_source_files_properties(qml/${f} PROPERTIES QT_RESOURCE_ALIAS ${f})
  list(APPEND TH_QML_FILES qml/${f})
endforeach()
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/MeetingClock.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(TaskHearing
  URI TaskHearing
  VERSION 1.0
  QML_FILES ${TH_QML_FILES}
  RESOURCES icons/taskhearing.png
  NO_RESOURCE_TARGET_PATH)

# The app's control style (dialogs, combo boxes, tooltips, fields, switches, check boxes): the QML
# module TaskHearingStyle in qrc:/qt/qml, on top of Qt's Basic style. Selected in main.cpp.
set(TH_STYLE qmldir ScrollBar.qml RadioButton.qml Dialog.qml ComboBox.qml ToolTip.qml TextField.qml TextArea.qml Switch.qml CheckBox.qml ToolButton.qml)
list(TRANSFORM TH_STYLE PREPEND style/)
qt_add_resources(TaskHearing "th_style" PREFIX "/qt/qml/TaskHearingStyle" BASE style FILES ${TH_STYLE})

target_link_libraries(TaskHearing PRIVATE Qt6::Quick Qt6::GuiPrivate Qt6::QuickControls2 Qt6::Widgets th_pipeline th_notify th_focus_core th_focus_ai th_trainer th_gcal_core th_vision winmm dwmapi)
target_compile_options(TaskHearing PRIVATE /external:anglebrackets /external:W0)
th_copy_runtime(TaskHearing)
th_copy_engine_runtime(TaskHearing)

# Qt's DLLs and QML plugins next to the exe (only what changed is copied).
get_target_property(TH_QMAKE Qt6::qmake IMPORTED_LOCATION)
get_filename_component(TH_QT_BIN ${TH_QMAKE} DIRECTORY)
add_custom_command(TARGET TaskHearing POST_BUILD
  COMMAND ${TH_QT_BIN}/windeployqt.exe --release --qmldir ${CMAKE_CURRENT_SOURCE_DIR}/qml --no-translations
          --no-system-d3d-compiler --no-opengl-sw --no-compiler-runtime --verbose 0 $<TARGET_FILE:TaskHearing>)
