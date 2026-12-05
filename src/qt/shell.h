#pragma once

#include "emulator_view.h"
#include "software_db.h"
#include "ui_input.h"
#include <QMainWindow>

class QAction;
class QDialog;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QTableWidget;
class QToolBar;

namespace m2::qt {

class ImGuiPanel;
class ControlsDialog;
enum class Action { Stop, Boot, ApplyLive, HardReset, SoftReset, Step, Eject, Reinsert, Insert };
enum class MachineEdit { Cancel, Save, Boot };

class Shell : public QMainWindow {
public:
    Shell(std::filesystem::path settings, frontend::GlobalSettings defaults, bool welcome);
    ~Shell() override;

    frontend::GlobalSettings global;
    frontend::LaunchConfig launch;
    std::filesystem::path active_profile_path;
    InputManager input;
    EmulatorView* video;
    bool stopped;
    bool paused;
    bool uncapped = false;
    std::function<bool(Action)> dispatch;

    void Toast(const std::string& text);
    void SetAdvisory(const frontend::MediaFingerprint&, bool restore_bindings = false);
    bool PrepareBoot();
    void MachineBooted();
    void MachineStopped();
    void SyncActions();
    void OpenControls();
    void ToggleConsole();
    void ToggleFullscreen();
    void ToggleMenu();
    void UpdateTools();
    bool SaveInput(bool title_scope, bool title_bindings);
    void PreviewInput();
    void ResizeVideo(int scale);
    std::function<void()> console_draw;

protected:
    void closeEvent(QCloseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;

private:
    struct LibraryRow {
        frontend::MediaFingerprint media;
        std::optional<frontend::CustomProfile> profile;
        std::string region;
        std::optional<frontend::HardwarePreset> preset;
        std::string firmware_issue;
    };

    QAction* AddAction(QMenu*, const QString&, std::function<void()>);
    void BuildMenus();
    void BuildToolBar();
    void BuildLibrary();
    QWidget* BuildEmptyLibrary();
    void UpdateEmptyLibrary();
    const LibraryRow* SelectedRow() const;
    void Play();
    void GameConfig();
    void SwapDisc();
    void ShowShortcuts();
    void ShowAbout();
    void Rescan();
    void PopulateLibrary();
    void ChooseFolder();
    void ChooseMedia();
    void ResetLibraryRow();
    void OpenLibraryRow(bool properties);
    void OpenMedia(const std::filesystem::path&, bool properties = false);
    void NewProfile();
    void LoadProfileFile();
    void SaveProfileFile();
    void GlobalSetup();
    void ConfigureMachine();
    void CreateMedia(bool superdisk);
    void SaveGlobal();
    frontend::InputBindings InheritedInputBindings() const;
    bool SaveTitle();
    frontend::LaunchConfigOverrides StoredOverrides(bool sparse = true) const;

    std::vector<std::string> generated_paths_;
    std::string title_id_, profile_name_, profile_id_;
    bool custom_ = false;
    bool confirm_close_ = false;
    std::optional<frontend::SoftwareEntry> advisory_;
    frontend::LaunchConfig recommended_;
    frontend::LaunchConfigOverrides pending_overrides_;
    std::filesystem::path settings_;
    std::vector<LibraryRow> rows_;
    QStackedWidget* pages_ = nullptr;
    QStackedWidget* library_pages_ = nullptr;
    QWidget* library_ = nullptr;
    QWidget* library_list_ = nullptr;
    QWidget* library_empty_ = nullptr;
    QLabel* firmware_status_ = nullptr;
    QToolBar* toolbar_ = nullptr;
    QAction* play_action_ = nullptr;
    QAction* game_config_action_ = nullptr;
    QLineEdit* search_ = nullptr;
    QTableWidget* table_ = nullptr;
    ControlsDialog* controls_ = nullptr;
    QDialog* console_ = nullptr;
    ImGuiPanel* console_panel_ = nullptr;
    QAction* pause_action_ = nullptr;
    QAction* step_action_ = nullptr;
    QAction* uncapped_action_ = nullptr;
    std::vector<QAction*> running_actions_;
};

bool EditGlobalSettings(QWidget*, frontend::GlobalSettings&);
MachineEdit EditMachine(QWidget*, frontend::LaunchConfig&, std::string* profileName,
                        const frontend::GlobalSettings&, const frontend::SoftwareEntry*,
                        const frontend::LaunchConfig& recommended, bool stopped);
bool CreateBlankMedia(QWidget*, bool superdisk, std::string& destination);

}
