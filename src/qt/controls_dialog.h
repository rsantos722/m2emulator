#pragma once

#include "ui_input.h"

#include <QDialog>
#include <functional>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QListWidget;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QTableWidget;
class QWidget;

namespace m2::qt {

// One window for everything plugged into the Control Port. Edits apply live so
// they can be tested in game; Save persists them, Cancel reverts them.
class ControlsDialog : public QDialog {
public:
    struct Callbacks {
        // title_scope: peripherals go to the title. title_bindings: the title's
        // binding overrides changed and must be written even in default scope.
        std::function<bool(bool title_scope, bool title_bindings)> save;
        std::function<frontend::InputBindings()> inherited;
        std::function<void()> preview;
    };

    ControlsDialog(QWidget* parent, InputManager&, frontend::LaunchConfig&, Callbacks);
    ~ControlsDialog() override;
    void Reload(const QString& title_name);
    void Refresh();
    void reject() override;

protected:
    bool eventFilter(QObject*, QEvent*) override;

private:
    struct State {
        frontend::InputBindings shared;
        frontend::BindingOverrides profile;
        frontend::ControllerAssignments assignments;
        frontend::ControlPortMode mode;
        int pads;
        bool crosshair;
        frontend::CrosshairSettings appearance;
        bool operator==(const State&) const = default;
    };

    QWidget* BuildPortBar();
    QWidget* BuildDevicePage();
    State Capture() const;
    void Restore(const State&);
    bool Dirty() const { return Capture() != snapshot_; }
    bool Save();
    void Discard();
    void Changed();
    frontend::InputGroup CurrentGroup() const;
    bool Connected(frontend::InputGroup) const;
    frontend::InputBindings Effective() const;
    void RebuildDeviceList();
    void ShowDevice();
    void Bind(InputManager::BindingCell, bool keyboard, bool append, const std::string& source);
    void RebuildBindings();
    void UpdateBindingLabels();
    void ShowBindingOptions(QPushButton*, InputManager::BindingCell, const QPoint&);
    void RefreshAssignment();
    void RefreshPort();

    InputManager& input_;
    frontend::LaunchConfig& config_;
    Callbacks callbacks_;
    State snapshot_{};

    QSpinBox* pad_count_;
    QComboBox* extra_device_;
    QWidget* scope_row_;
    QRadioButton* scope_default_;
    QRadioButton* scope_title_;
    QListWidget* devices_;
    QCheckBox* show_all_;
    QLabel* device_title_;
    QLabel* device_note_;
    QWidget* assignment_row_;
    QComboBox* assignment_;
    QTableWidget* bindings_;
    QLabel* binding_hint_;
    QPushButton* reset_device_;
    QGroupBox* crosshair_group_;
    QCheckBox* crosshair_;
    QComboBox* crosshair_style_;
    QDoubleSpinBox* crosshair_size_;
    QPushButton* crosshair_color_;
    QDialogButtonBox* buttons_;
    std::vector<std::pair<InputManager::BindingCell, QPushButton*>> binding_buttons_;
    std::size_t device_revision_ = 0;
    bool was_capturing_ = false;
};

} // namespace m2::qt
