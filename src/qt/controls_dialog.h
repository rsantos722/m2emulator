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
class QSpinBox;
class QTableWidget;
class QWidget;

namespace m2::qt {

class ControlsDialog : public QDialog {
public:
    struct Callbacks {
        std::function<bool(bool title_scope, bool title_bindings)> save;
        std::function<frontend::InputBindings()> inherited;
        std::function<void()> preview;
    };

    ControlsDialog(QWidget* parent, InputManager&, frontend::LaunchConfig&, Callbacks);
    ~ControlsDialog() override;
    void Reload(const QString& title_name, bool prefer_title_scope = false);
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

    struct ButtonEntry {
        InputManager::BindingCell cell;
        InputManager::CaptureKind kind;
        QPushButton* button;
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
    void ClearCell(const ButtonEntry&);
    void RebuildBindings();
    void UpdateBindingLabels();
    void ShowBindingOptions(const ButtonEntry&, const QPoint&);
    void RefreshAssignment();
    void RefreshPort();

    InputManager& input_;
    frontend::LaunchConfig& config_;
    Callbacks callbacks_;
    State snapshot_{};
    bool has_title_ = false;

    QLabel* scope_label_;
    QComboBox* scope_;
    QSpinBox* pad_count_;
    QComboBox* extra_device_;
    QListWidget* devices_;
    QWidget* assignment_row_;
    QComboBox* assignment_;
    QTableWidget* bindings_;
    QGroupBox* crosshair_group_;
    QCheckBox* crosshair_;
    QComboBox* crosshair_style_;
    QDoubleSpinBox* crosshair_size_;
    QPushButton* crosshair_color_;
    QDialogButtonBox* buttons_;
    QPushButton* reset_device_;
    std::vector<ButtonEntry> binding_buttons_;
    std::size_t device_revision_ = 0;
    bool was_capturing_ = false;
};

} // namespace m2::qt
