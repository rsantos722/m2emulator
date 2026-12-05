include(ImGui)
add_executable(m2emu
  app.cpp
  emulator_view.cpp
  shell.cpp
  settings_dialogs.cpp
  controls_dialog.cpp
  imgui_panel.cpp
  ui_input.cpp
  ui_console.cpp
)
target_link_libraries(m2emu PRIVATE m2frontend m2_project_options Qt6::Widgets Qt6::OpenGLWidgets SDL3::SDL3 imgui)
