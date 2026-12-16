include(ImGui)
include(SoundTouch)
add_executable(m2emulator
  about_dialog.cpp
  app.cpp
  audio_output.cpp
  emu_thread.cpp
  emulator_view.cpp
  shell.cpp
  settings_dialogs.cpp
  controls_dialog.cpp
  imgui_panel.cpp
  ui_input.cpp
  ui_console.cpp
)
target_link_libraries(m2emulator PRIVATE m2frontend m2_project_options Qt6::Widgets Qt6::OpenGLWidgets Qt6::Network SDL3::SDL3 imgui soundtouch)
