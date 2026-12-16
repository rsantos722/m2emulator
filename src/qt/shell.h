#pragma once

#include "emulator_view.h"
#include "readiness.h"
#include "software_db.h"
#include "ui_input.h"
#include <QMainWindow>

class QAction;
class QComboBox;
class QDialog;
class QLabel;
class QLineEdit;
class QPushButton;
class QShortcut;
class QStackedWidget;
class QTableWidget;
class QToolBar;

namespace m2::qt {

class ImGuiPanel;
class ControlsDialog;
enum class Action { Stop, Boot, ApplyLive, PauseChanged, HardReset, SoftReset, Step, Eject, Reinsert, Insert };
enum class MachineEdit { Cancel, Save, Boot };
/// Settings dialog tabs, in display order.
enum SettingsTab : int { kSettingsGeneral, kSettingsFirmware, kSettingsFolders };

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
    void ShowError(const std::string& text);
    std::string ActiveTitle() const;
    void SetAdvisory(const frontend::MediaFingerprint&, bool restore_bindings = false);
    bool PrepareBoot();
    void MachineBooted();
    void MachineStopped();
    void SyncActions();
    void TogglePause();
    void ToggleUncapped();
    void OpenControls(bool prefer_title_scope = false);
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
    bool eventFilter(QObject*, QEvent*) override;

private:
    struct LibraryRow {
        frontend::MediaFingerprint media;
        std::optional<frontend::CustomProfile> profile;
        std::string region;
        std::optional<frontend::HardwarePreset> preset;
        frontend::ReadinessReport readiness;
        bool has_overrides = false;
    };

    QAction* AddAction(QMenu*, const QString&, std::function<void()>);
    void BuildMenus();
    void BuildToolBar();
    void BuildLibrary();
    QWidget* BuildEmptyLibrary();
    void UpdateEmptyLibrary();
    const LibraryRow* SelectedRow() const;
    std::string RowKey(const LibraryRow&) const;
    bool CloseControlsIfOpen();
    void ClearSession();
    bool LoadRowContext(const LibraryRow&);
    bool EnsureFirmwareReady(const std::optional<frontend::MediaFingerprint>& media,
                             const std::optional<frontend::CustomProfile>& profile);
    void PlayOrPause();
    void GameProperties();
    void SwapDisc();
    void ShowShortcuts();
    void Rescan();
    void PopulateLibrary(const std::string& select_key = {});
    void ChooseFolder();
    void ChooseMedia();
    void ResetLibraryRow();
    void OpenLibraryRow(bool properties);
    void OpenRowControls();
    void OpenMedia(const std::filesystem::path&, bool properties = false);
    void NewProfile();
    void LoadProfileFile();
    void SaveProfileFile();
    void GlobalSetup(int initial_tab = kSettingsGeneral);
    void ConfigureMachine(int initial_tab = 0);
    void CreateMedia(bool superdisk);
    std::filesystem::path SavesRoot() const;
    void SaveGlobal(bool quiet = false);
    frontend::InputBindings InheritedInputBindings() const;
    bool SaveTitle();
    frontend::LaunchConfigOverrides StoredOverrides(bool sparse = true) const;
    // Before a boot, offers to create or attach the hard disk or SuperDisk
    // the title is known to need. Asked once per opened title.
    bool OfferMissingMedia();
    bool media_prompted_ = false;

    std::vector<std::string> generated_paths_;
    std::string title_id_, profile_name_, profile_id_, media_display_name_;
    bool custom_ = false;
    bool confirm_close_ = false;
    std::optional<frontend::SoftwareEntry> advisory_;
    std::string hard_disk_key_;
    frontend::LaunchConfig recommended_;
    frontend::LaunchConfigOverrides pending_overrides_;
    std::filesystem::path settings_;
    std::vector<LibraryRow> rows_;
    QStackedWidget* pages_ = nullptr;
    QStackedWidget* library_pages_ = nullptr;
    QWidget* library_ = nullptr;
    QWidget* library_list_ = nullptr;
    QWidget* library_empty_ = nullptr;
    QLabel* empty_label_ = nullptr;
    QPushButton* empty_secondary_ = nullptr;
    QToolBar* toolbar_ = nullptr;
    QAction* play_pause_action_ = nullptr;
    QAction* properties_action_ = nullptr;
    QAction* save_profile_action_ = nullptr;
    QAction* refresh_action_ = nullptr;
    QShortcut* find_shortcut_ = nullptr;
    QLineEdit* search_ = nullptr;
    QComboBox* system_filter_ = nullptr;
    QTableWidget* table_ = nullptr;
    ControlsDialog* controls_ = nullptr;
    QDialog* console_ = nullptr;
    ImGuiPanel* console_panel_ = nullptr;
    QAction* step_action_ = nullptr;
    QAction* uncapped_action_ = nullptr;
    std::vector<QAction*> running_actions_;
};

bool EditGlobalSettings(QWidget*, frontend::GlobalSettings&, int initial_tab = kSettingsGeneral);
MachineEdit EditMachine(QWidget*, frontend::LaunchConfig&, std::string* profileName,
                        const frontend::GlobalSettings&, const frontend::SoftwareEntry*,
                        const frontend::LaunchConfig& recommended, bool stopped,
                        const std::filesystem::path& saves_root, int initial_tab = 0);
// Asks for a size (hard disk, from a menu at `anchor`) and a file name, starting
// from `suggested`, then creates the blank image and stores its path.
bool CreateBlankMedia(QWidget* parent, QWidget* anchor, bool superdisk, const std::filesystem::path& suggested,
                      std::string& destination);

}
