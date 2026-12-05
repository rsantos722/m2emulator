#include "controls_dialog.h"
#include "emulator_view.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cctype>
#include <map>

namespace m2::qt {
namespace {
using namespace frontend;

constexpr std::array device_names{
    "Player 1", "Player 2", "Player 3", "Player 4", "Player 5", "Player 6", "Player 7", "Player 8",
    "Konami JAMMA", "Mouse", "Flightstick", "Lightgun 1", "Lightgun 2"};
// Sidebar order: players first, then the extra Control Port devices, then the arcade panel.
constexpr std::array device_order{
    InputGroup::Pad1, InputGroup::Pad2, InputGroup::Pad3, InputGroup::Pad4,
    InputGroup::Pad5, InputGroup::Pad6, InputGroup::Pad7, InputGroup::Pad8,
    InputGroup::Mouse, InputGroup::Flightstick, InputGroup::Lightgun, InputGroup::Lightgun2, InputGroup::Jamma};
// InputBinding slots: two keys, two controller inputs and one mouse button.
constexpr std::size_t key_slot = 0, controller_slot = 2, mouse_slot = 4;

bool IsPad(InputGroup group) { return static_cast<int>(group) < static_cast<int>(InputGroup::Jamma); }
bool IsGun(InputGroup group) { return group == InputGroup::Lightgun || group == InputGroup::Lightgun2; }

// Stored gamepad names are SDL identifiers; show the familiar Xbox-style labels.
QString ButtonLabel(const std::string& source) {
    static const std::map<std::string, const char*> names{
        {"dpadup", "D-pad Up"}, {"dpup", "D-pad Up"}, {"dpaddown", "D-pad Down"}, {"dpdown", "D-pad Down"},
        {"dpadleft", "D-pad Left"}, {"dpleft", "D-pad Left"}, {"dpadright", "D-pad Right"}, {"dpright", "D-pad Right"},
        {"south", "A (South)"}, {"east", "B (East)"}, {"west", "X (West)"}, {"north", "Y (North)"},
        {"leftshoulder", "L shoulder"}, {"rightshoulder", "R shoulder"}, {"start", "Start"},
        {"back", "Back / Select"}, {"guide", "Guide"}, {"leftstick", "L stick press"}, {"rightstick", "R stick press"},
        {"touchpad", "Touchpad"}, {"misc1", "Misc"}};
    std::string key;
    for (const char c : source) key += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto it = names.find(key);
    return it == names.end() ? QString::fromStdString(source) : QString(it->second);
}

QString SourceLabel(const std::string& source) {
    if (source.empty()) return QString::fromUtf8("—");
    if (!source.starts_with("Axis:") && !source.starts_with("Raw axis:"))
        return ButtonLabel(source);
    const auto sign = source.find(':') + 1;
    if (source.size() <= sign + 1) return QString::fromStdString(source);
    const auto axis = source.substr(sign + 1);
    constexpr std::array axes{"leftx", "lefty", "rightx", "righty", "lefttrigger", "righttrigger"};
    constexpr std::array labels{"Left stick X", "Left stick Y", "Right stick X", "Right stick Y", "L trigger", "R trigger"};
    const auto it = std::find(axes.begin(), axes.end(), axis);
    const auto name = it == axes.end() ? "Axis " + axis : labels[static_cast<std::size_t>(it - axes.begin())];
    // Triggers only travel one way, so the sign adds nothing.
    if (axis.ends_with("trigger") && source[sign] == '+') return QString::fromStdString(name);
    return QString::fromStdString(name + " " + source[sign]);
}

QColor CrosshairColor(const CrosshairSettings& settings) {
    const auto& c = settings.color;
    return QColor::fromRgbF(c[0], c[1], c[2], c[3]);
}

QString DeviceTitle(InputGroup group) {
    switch (group) {
    case InputGroup::Jamma: return "Konami JAMMA";
    case InputGroup::Mouse: return "Mouse";
    case InputGroup::Flightstick: return "Flightstick";
    case InputGroup::Lightgun: return "Lightgun 1";
    case InputGroup::Lightgun2: return "Lightgun 2";
    default: return QString("%1 · Control Pad").arg(device_names[static_cast<std::size_t>(group)]);
    }
}
}

ControlsDialog::ControlsDialog(QWidget* parent, InputManager& input, LaunchConfig& config, Callbacks callbacks)
    : QDialog(parent), input_(input), config_(config), callbacks_(std::move(callbacks)) {
    setWindowTitle("Controllers");
    resize(900, 600);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(BuildPortBar());

    auto* split = new QSplitter;
    split->setChildrenCollapsible(false);
    auto* side = new QWidget;
    auto* side_layout = new QVBoxLayout(side);
    side_layout->setContentsMargins(0, 0, 0, 0);
    devices_ = new QListWidget;
    devices_->setMinimumWidth(170);
    side_layout->addWidget(devices_, 1);
    show_all_ = new QCheckBox("Show unconnected devices");
    side_layout->addWidget(show_all_);
    split->addWidget(side);
    split->addWidget(BuildDevicePage());
    split->setStretchFactor(1, 1);
    split->setSizes({190, 700});
    layout->addWidget(split, 1);

    buttons_ = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons_);
    connect(buttons_, &QDialogButtonBox::accepted, this, [this] { if (Save()) accept(); });
    connect(buttons_->button(QDialogButtonBox::Cancel), &QPushButton::clicked, this, [this] { Discard(); });
    disconnect(buttons_, &QDialogButtonBox::rejected, nullptr, nullptr);

    connect(devices_, &QListWidget::currentRowChanged, this, [this] { ShowDevice(); });
    connect(show_all_, &QCheckBox::toggled, this, [this] { RebuildDeviceList(); });
    input_.on_capture_ = [this](InputManager::BindingCell cell, bool keyboard, bool append, const std::string& source) {
        Bind(cell, keyboard, append, source);
    };
    qApp->installEventFilter(this);
}

ControlsDialog::~ControlsDialog() { input_.on_capture_ = nullptr; }

void ControlsDialog::Bind(InputManager::BindingCell cell, bool keyboard, bool append, const std::string& source) {
    const auto set = [&](std::size_t slot, const std::string& value) { input_.SetBinding({cell.group, cell.row, slot}, value); };
    auto effective = Effective();
    const auto& binding = Controls(effective, cell.group)[cell.row];
    if (IsAxis(cell.group, cell.row)) {
        set(controller_slot, source);  // Analog controls hold exactly one source.
    } else {
        // Keys and controller inputs each have two slots. A plain bind replaces only
        // inputs of the same kind, so rebinding a key keeps the controller binding.
        const std::size_t first = keyboard ? key_slot : controller_slot, second = first + 1;
        const auto& primary = binding.*BindingSlots[first];
        const auto& alternate = binding.*BindingSlots[second];
        if (!append) {
            set(first, source);
            if (!alternate.empty()) set(second, "");
        } else if (primary != source && alternate != source) {
            set(primary.empty() ? first : second, source);
        }
    }
    UpdateBindingLabels();
    Changed();
}

QWidget* ControlsDialog::BuildPortBar() {
    auto* bar = new QWidget;
    auto* rows = new QVBoxLayout(bar);
    rows->setContentsMargins(0, 0, 0, 0);

    auto* port = new QHBoxLayout;
    port->addWidget(new QLabel("<b>Control Port</b>"));
    port->addSpacing(12);
    port->addWidget(new QLabel("Control pads"));
    pad_count_ = new QSpinBox;
    pad_count_->setRange(1, 8);
    pad_count_->setMinimumWidth(56);
    port->addWidget(pad_count_);
    port->addSpacing(12);
    port->addWidget(new QLabel("Extra device"));
    extra_device_ = new QComboBox;
    // Indices match ControlPortMode; Pads means no extra device on the chain.
    extra_device_->addItems({"None", "Mouse", "Flightstick", "Lightgun"});
    port->addWidget(extra_device_);
    port->addStretch();
    rows->addLayout(port);

    scope_row_ = new QWidget;
    auto* scope = new QHBoxLayout(scope_row_);
    scope->setContentsMargins(0, 0, 0, 0);
    scope->addWidget(new QLabel("<b>Save changes for</b>"));
    scope->addSpacing(12);
    scope_default_ = new QRadioButton("All titles");
    scope_title_ = new QRadioButton;
    auto* group = new QButtonGroup(scope_row_);
    group->addButton(scope_default_);
    group->addButton(scope_title_);
    scope->addWidget(scope_default_);
    scope->addWidget(scope_title_);
    scope->addStretch();
    rows->addWidget(scope_row_);

    connect(pad_count_, &QSpinBox::valueChanged, this, [this](int value) {
        config_.pad_count = value;
        RebuildDeviceList();
        Changed();
    });
    connect(extra_device_, &QComboBox::currentIndexChanged, this, [this](int value) {
        config_.control_port_mode = static_cast<ControlPortMode>(value);
        RebuildDeviceList();
        Changed();
    });
    connect(scope_title_, &QRadioButton::toggled, this, [this](bool title) {
        input_.edit_profile_ = title;
        input_.CancelCapture();
        ShowDevice();
    });
    return bar;
}

QWidget* ControlsDialog::BuildDevicePage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 0, 0, 0);
    device_title_ = new QLabel;
    auto font = device_title_->font();
    font.setPointSizeF(font.pointSizeF() * 1.3);
    font.setBold(true);
    device_title_->setFont(font);
    layout->addWidget(device_title_);
    device_note_ = new QLabel;
    device_note_->setWordWrap(true);
    layout->addWidget(device_note_);

    assignment_row_ = new QWidget;
    auto* assignment = new QFormLayout(assignment_row_);
    assignment->setContentsMargins(0, 4, 0, 4);
    assignment->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    assignment_ = new QComboBox;
    assignment_->setToolTip("Which physical controller this player uses. Shared by all titles.");
    assignment->addRow("Physical controller", assignment_);
    layout->addWidget(assignment_row_);

    bindings_ = new QTableWidget(0, 2);
    bindings_->setHorizontalHeaderLabels({"Control", "Inputs"});
    bindings_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    bindings_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    bindings_->verticalHeader()->hide();
    bindings_->verticalHeader()->setDefaultSectionSize(QPushButton("—").sizeHint().height() + 4);
    bindings_->setSelectionMode(QAbstractItemView::NoSelection);
    bindings_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    bindings_->setFocusPolicy(Qt::NoFocus);
    bindings_->setShowGrid(false);
    layout->addWidget(bindings_, 1);

    binding_hint_ = new QLabel;
    binding_hint_->setWordWrap(true);
    layout->addWidget(binding_hint_);

    crosshair_group_ = new QGroupBox("Crosshairs (both guns; gun 2 uses the opposite color)");
    auto* crosshair = new QHBoxLayout(crosshair_group_);
    crosshair_ = new QCheckBox("Show crosshair");
    crosshair_style_ = new QComboBox;
    crosshair_style_->addItems({"Cross", "Dot", "Circle"});
    crosshair_size_ = new QDoubleSpinBox;
    crosshair_size_->setRange(1, 100);
    crosshair_size_->setDecimals(1);
    crosshair_size_->setSuffix(" px");
    crosshair_color_ = new QPushButton;
    crosshair->addWidget(crosshair_);
    crosshair->addSpacing(12);
    crosshair->addWidget(new QLabel("Style"));
    crosshair->addWidget(crosshair_style_);
    crosshair->addWidget(new QLabel("Size"));
    crosshair->addWidget(crosshair_size_);
    crosshair->addWidget(new QLabel("Color"));
    crosshair->addWidget(crosshair_color_);
    crosshair->addStretch();
    layout->addWidget(crosshair_group_);

    auto* actions = new QHBoxLayout;
    reset_device_ = new QPushButton;
    actions->addWidget(reset_device_);
    actions->addStretch();
    layout->addLayout(actions);

    connect(assignment_, &QComboBox::activated, this, [this] {
        const auto player = static_cast<std::size_t>(CurrentGroup());
        const auto identity = assignment_->currentData().toString().toStdString();
        if (!identity.empty() && identity != "none")
            for (auto& assigned : input_.assignments) if (assigned == identity) assigned.clear();
        input_.assignments[player] = identity;
        RefreshAssignment();
        Changed();
    });
    connect(reset_device_, &QPushButton::clicked, this, [this] {
        const auto group = CurrentGroup();
        if (input_.edit_profile_) {
            const auto count = ControlNames(group).size();
            for (std::size_t row = 0; row < count; ++row)
                for (std::size_t slot = 0; slot < BindingSlots.size(); ++slot)
                    input_.profile_bindings.erase(BindingId(group, row, slot));
        } else {
            auto defaults = DefaultInputBindings();
            std::ranges::copy(Controls(defaults, group), Controls(input_.shared_bindings, group).begin());
        }
        input_.CancelCapture();
        RebuildBindings();
        Changed();
    });
    connect(crosshair_, &QCheckBox::toggled, this, [this](bool checked) {
        config_.arcade_lightgun_crosshair = checked;
        Changed();
    });
    connect(crosshair_style_, &QComboBox::currentIndexChanged, this, [this](int value) {
        config_.crosshair.style = static_cast<CrosshairStyle>(value);
        Changed();
    });
    connect(crosshair_size_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        config_.crosshair.size = static_cast<float>(value);
        Changed();
    });
    connect(crosshair_color_, &QPushButton::clicked, this, [this] {
        const auto selected = QColorDialog::getColor(CrosshairColor(config_.crosshair), this,
            "Crosshair Color", QColorDialog::ShowAlphaChannel);
        if (!selected.isValid()) return;
        config_.crosshair.color = {selected.redF(), selected.greenF(), selected.blueF(), selected.alphaF()};
        RefreshPort();
        Changed();
    });
    return page;
}

ControlsDialog::State ControlsDialog::Capture() const {
    return {input_.shared_bindings, input_.profile_bindings, input_.assignments, config_.control_port_mode,
            config_.pad_count, config_.arcade_lightgun_crosshair, config_.crosshair};
}

void ControlsDialog::Restore(const State& state) {
    input_.shared_bindings = state.shared;
    input_.profile_bindings = state.profile;
    input_.assignments = state.assignments;
    config_.control_port_mode = state.mode;
    config_.pad_count = state.pads;
    config_.arcade_lightgun_crosshair = state.crosshair;
    config_.crosshair = state.appearance;
}

void ControlsDialog::Changed() {
    if (callbacks_.preview) callbacks_.preview();
    buttons_->button(QDialogButtonBox::Save)->setEnabled(Dirty());
}

bool ControlsDialog::Save() {
    input_.CancelCapture();
    if (!Dirty()) return true;
    const bool title_bindings = input_.profile_bindings != snapshot_.profile;
    if (!callbacks_.save(scope_title_->isChecked() && scope_row_->isVisible(), title_bindings)) return false;
    snapshot_ = Capture();
    Changed();
    return true;
}

void ControlsDialog::Discard() {
    input_.CancelCapture();
    Restore(snapshot_);
    Changed();
    QDialog::reject();
}

void ControlsDialog::reject() {
    // Esc or the window close button. Cancel goes through Discard() directly.
    if (!Dirty()) { QDialog::reject(); return; }
    const auto choice = QMessageBox::question(this, "Controllers", "Save changes to your controls?",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (choice == QMessageBox::Save) { if (Save()) QDialog::reject(); }
    else if (choice == QMessageBox::Discard) Discard();
}

InputGroup ControlsDialog::CurrentGroup() const {
    const auto* item = devices_->currentItem();
    return item ? static_cast<InputGroup>(item->data(Qt::UserRole).toInt()) : InputGroup::Pad1;
}

bool ControlsDialog::Connected(InputGroup group) const {
    const bool arcade = config_.preset == HardwarePreset::KonamiArcade;
    switch (group) {
    case InputGroup::Jamma: return arcade;
    case InputGroup::Mouse: return config_.control_port_mode == ControlPortMode::Mouse;
    case InputGroup::Flightstick: return config_.control_port_mode == ControlPortMode::Flightstick;
    case InputGroup::Lightgun: return arcade || config_.control_port_mode == ControlPortMode::Lightgun;
    case InputGroup::Lightgun2: return arcade;
    default: return static_cast<int>(group) < config_.pad_count;
    }
}

InputBindings ControlsDialog::Effective() const {
    if (!input_.edit_profile_) return input_.shared_bindings;
    auto effective = callbacks_.inherited();
    ApplyBindingOverrides(effective, input_.profile_bindings);
    return effective;
}

void ControlsDialog::RebuildDeviceList() {
    const auto previous = devices_->currentItem() ? CurrentGroup() : InputGroup::Pad1;
    const QSignalBlocker blocker(devices_);
    devices_->clear();
    int select = -1;
    for (const auto group : device_order) {
        const bool connected = Connected(group);
        if (!connected && !show_all_->isChecked()) continue;
        auto* item = new QListWidgetItem(device_names[static_cast<std::size_t>(group)]);
        item->setData(Qt::UserRole, static_cast<int>(group));
        if (!connected) {
            item->setForeground(palette().brush(QPalette::Disabled, QPalette::Text));
            item->setToolTip("Not connected");
        }
        devices_->addItem(item);
        if (group == previous) select = devices_->count() - 1;
    }
    devices_->setCurrentRow(select >= 0 ? select : 0);
    ShowDevice();
}

void ControlsDialog::ShowDevice() {
    input_.CancelCapture();
    const auto group = CurrentGroup();
    device_title_->setText(DeviceTitle(group));
    QString note;
    switch (group) {
    case InputGroup::Jamma:
        note = "Coin, service and test switches for Konami M2 cabinets. Player 1 uses the Player 1 bindings; "
               "the P2 inputs here add to the Player 2 bindings.";
        break;
    case InputGroup::Mouse: note = "Controller inputs come from Player 1's physical controller."; break;
    case InputGroup::Flightstick: note = "Axes and buttons come from Player 1's physical controller."; break;
    case InputGroup::Lightgun:
        note = "The Control Port lightgun, and gun 1 on Konami M2 cabinets. Controller inputs use Player 1's "
               "physical controller. Shooting outside the picture reloads, like Reload.";
        break;
    case InputGroup::Lightgun2:
        note = "Gun 2 on Konami M2 cabinets (Hell Night's shotgun: Reload works the pump). Controller inputs use "
               "Player 2's physical controller. Bind Aim X/Y to Mouse X/Y to aim it with the mouse instead.";
        break;
    default: break;
    }
    if (!Connected(group)) {
        const QString hint = IsPad(group)
            ? QString("Set Control pads to %1 or more to connect it.").arg(static_cast<int>(group) + 1)
            : group == InputGroup::Jamma || group == InputGroup::Lightgun2 ? QString("Used by the Konami preset.")
                                         : QString("Choose it as the extra device to connect it.");
        note = QString("<i>Not connected.</i> %1 %2").arg(hint, note);
    }
    device_note_->setText(note);
    device_note_->setVisible(!note.isEmpty());
    assignment_row_->setVisible(IsPad(group));
    crosshair_group_->setVisible(IsGun(group));
    RefreshAssignment();
    RebuildBindings();
}

void ControlsDialog::RebuildBindings() {
    input_.CancelCapture();
    binding_buttons_.clear();
    bindings_->setRowCount(0);
    const auto group = CurrentGroup();
    const auto names = ControlNames(group);
    for (std::size_t row = 0; row < names.size(); ++row) {
        // The JAMMA board exposes directions, A/B/C and Start, but none of these pad-only controls.
        if (group == InputGroup::Jamma && (row == 11 || row == 12 || row == 14)) continue;
        const int table_row = bindings_->rowCount();
        bindings_->insertRow(table_row);
        bindings_->setItem(table_row, 0, new QTableWidgetItem(names[row]));
        // One button per control. The slot is unused here: Bind() chooses it.
        const InputManager::BindingCell cell{group, row, 0};
        auto* button = new QPushButton;
        button->setAutoDefault(false);
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        button->setStyleSheet("QPushButton { text-align: left; padding-left: 8px; }");
        bindings_->setCellWidget(table_row, 1, button);
        binding_buttons_.emplace_back(cell, button);
        connect(button, &QPushButton::clicked, this, [this, cell] {
            if (input_.capture_ == cell) input_.CancelCapture();
            else input_.BeginCapture(cell, QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier));
            UpdateBindingLabels();
        });
        connect(button, &QPushButton::customContextMenuRequested, this,
            [this, button, cell](const QPoint& point) { ShowBindingOptions(button, cell, point); });
    }
    UpdateBindingLabels();
}

void ControlsDialog::UpdateBindingLabels() {
    const bool title = input_.edit_profile_;
    const auto group = CurrentGroup();
    auto effective = Effective();
    const auto controls = Controls(effective, group);
    const auto names = ControlNames(group);
    bool any_override = false;
    for (const auto& [cell, button] : binding_buttons_) {
        const auto& binding = controls[cell.row];
        QStringList inputs;
        bool overridden = false;
        for (std::size_t slot = 0; slot < BindingSlots.size(); ++slot) {
            overridden = overridden || (title && input_.profile_bindings.contains(BindingId(cell.group, cell.row, slot)));
            const auto& source = binding.*BindingSlots[slot];
            if (source.empty()) continue;
            inputs << (slot == mouse_slot ? "Mouse " + QString::fromStdString(source) : SourceLabel(source));
        }
        any_override = any_override || overridden;
        const auto joined = inputs.isEmpty() ? QString::fromUtf8("—") : inputs.join(QString::fromUtf8("  ·  "));
        QString label = overridden ? "* " + joined : joined;
        if (input_.capture_ == cell)
            label = input_.append_ ? QString("Press another input to add…") : QString("Press a key or controller input…");
        button->setText(QString(label).replace("&", "&&"));
        auto font = button->font();
        font.setBold(input_.capture_ == cell || overridden);
        button->setFont(font);
        button->setAccessibleName(QString("%1: %2").arg(names[cell.row], label));
        button->setToolTip(inputs.isEmpty() ? QString("Unbound") : inputs.join('\n') +
            (title ? (overridden ? "\n(changed for this title)" : "\n(default)") : QString()));
    }
    was_capturing_ = input_.Capturing();
    QString hint;
    if (was_capturing_) {
        const auto cell = *input_.capture_;
        hint = QString("<b>Press a key or controller input for “%1”.</b> Esc cancels.").arg(names[cell.row]);
    } else {
        hint = "Click a control and press a key or controller input to bind it. <b>Shift+click</b> adds another "
               "input. Right-click for mouse buttons, removing one input, or inverting an axis.";
        if (title && any_override) hint += " <b>*</b> marks controls changed for this title.";
    }
    binding_hint_->setText(hint);
    const auto device = QString(device_names[static_cast<std::size_t>(group)]);
    reset_device_->setText(title ? QString("Use Defaults for %1").arg(device) : QString("Reset %1 to Defaults").arg(device));
}

void ControlsDialog::ShowBindingOptions(QPushButton* button, InputManager::BindingCell cell, const QPoint& point) {
    input_.CancelCapture();
    UpdateBindingLabels();
    const auto set = [this, cell](std::size_t slot, const std::string& value) {
        input_.SetBinding({cell.group, cell.row, slot}, value);
        UpdateBindingLabels();
        Changed();
    };
    auto effective = Effective();
    const auto binding = Controls(effective, cell.group)[cell.row];
    const bool analog = IsAxis(cell.group, cell.row);
    QMenu menu(this);
    if (!analog) {
        menu.addAction("Add Another Input (Shift+Click)", this, [this, cell] {
            input_.BeginCapture(cell, true);
            UpdateBindingLabels();
        });
        auto* mouse = menu.addMenu("Mouse Button");
        for (const auto* name : MouseButtonNames) {
            auto* action = mouse->addAction(name, this, [set, name] { set(mouse_slot, name); });
            action->setCheckable(true);
            action->setChecked(binding.mouse == name);
        }
        if (!binding.mouse.empty()) mouse->addAction("None", this, [set] { set(mouse_slot, ""); });
    } else {
        if (cell.group == InputGroup::Mouse || IsGun(cell.group)) {
            menu.addAction("Use Mouse X", this, [set] { set(controller_slot, "Mouse X"); });
            menu.addAction("Use Mouse Y", this, [set] { set(controller_slot, "Mouse Y"); });
        }
        auto source = binding.gamepad_button;
        if (source.starts_with("Axis:") || source.starts_with("Raw axis:")) {
            const auto sign = source.find(':') + 1;
            if (sign < source.size()) {
                source[sign] = source[sign] == '+' ? '-' : '+';
                menu.addAction("Invert Axis", this, [set, source] { set(controller_slot, source); });
            }
        }
    }
    // One entry per bound input so a single binding can be removed without retyping the rest.
    bool any = false;
    for (std::size_t slot = 0; slot < BindingSlots.size(); ++slot) {
        const auto& source = binding.*BindingSlots[slot];
        if (source.empty()) continue;
        if (!any) menu.addSeparator();
        any = true;
        const auto label = slot == mouse_slot ? "Mouse " + QString::fromStdString(source) : SourceLabel(source);
        menu.addAction(QString("Remove %1").arg(label), this, [set, slot] { set(slot, ""); });
    }
    if (any) {
        menu.addAction("Clear All", this, [set] {
            for (std::size_t slot = 0; slot < BindingSlots.size(); ++slot) set(slot, "");
        });
    }
    if (input_.edit_profile_) {
        const auto row_overridden = [this, cell] {
            for (std::size_t slot = 0; slot < BindingSlots.size(); ++slot)
                if (input_.profile_bindings.contains(BindingId(cell.group, cell.row, slot))) return true;
            return false;
        };
        if (row_overridden()) {
            menu.addSeparator();
            menu.addAction("Use Default Binding", this, [this, cell] {
                for (std::size_t slot = 0; slot < BindingSlots.size(); ++slot)
                    input_.profile_bindings.erase(BindingId(cell.group, cell.row, slot));
                UpdateBindingLabels();
                Changed();
            });
        }
    }
    menu.exec(button->mapToGlobal(point));
}

void ControlsDialog::RefreshAssignment() {
    input_.AssignControllers(input_.assignments);
    device_revision_ = input_.device_revision_;
    const auto group = CurrentGroup();
    if (!IsPad(group)) return;
    const auto player = static_cast<std::size_t>(group);
    const QSignalBlocker blocker(assignment_);
    const auto* active = input_.Pad(static_cast<unsigned>(player));
    const auto& assigned = input_.assignments[player];
    const auto selection = QString::fromStdString(assigned);
    assignment_->clear();
    assignment_->addItem(assigned.empty() && active
        ? "Automatic · " + QString::fromStdString(active->name)
        : QString("Automatic (next connected controller)"), "");
    assignment_->addItem("None (keyboard only)", "none");
    for (const auto& device : input_.devices_) {
        const auto count = std::ranges::count(input_.devices_, device.identity, &Controller::identity);
        const int index = assignment_->count();
        assignment_->addItem(QString::fromStdString(device.name), QString::fromStdString(device.identity));
        if (count > 1) {
            auto* model = qobject_cast<QStandardItemModel*>(assignment_->model());
            auto* item = model->item(index);
            item->setEnabled(false);
            item->setToolTip("These controllers report the same identifier. Use Automatic to assign them in connection order.");
        }
    }
    if (!assigned.empty() && assigned != "none" && !active) {
        assignment_->addItem("Saved controller (not connected)", selection);
        assignment_->setCurrentIndex(assignment_->count() - 1);
    } else {
        assignment_->setCurrentIndex(std::max(0, assignment_->findData(selection)));
    }
}

void ControlsDialog::RefreshPort() {
    const QSignalBlocker blockers[]{QSignalBlocker(pad_count_), QSignalBlocker(extra_device_),
        QSignalBlocker(crosshair_), QSignalBlocker(crosshair_style_), QSignalBlocker(crosshair_size_)};
    pad_count_->setValue(config_.pad_count);
    extra_device_->setCurrentIndex(static_cast<int>(config_.control_port_mode));
    crosshair_->setChecked(config_.arcade_lightgun_crosshair);
    crosshair_style_->setCurrentIndex(static_cast<int>(config_.crosshair.style));
    crosshair_size_->setValue(config_.crosshair.size);
    const auto color = CrosshairColor(config_.crosshair);
    QPixmap swatch(14, 14);
    swatch.fill(color);
    crosshair_color_->setIcon(QIcon(swatch));
    crosshair_color_->setText(color.name(QColor::HexArgb));
}

void ControlsDialog::Reload(const QString& title_name) {
    snapshot_ = Capture();
    {
        const QSignalBlocker a(scope_default_), b(scope_title_);
        scope_row_->setVisible(!title_name.isEmpty());
        scope_title_->setText("Only " + title_name);
        input_.edit_profile_ = input_.edit_profile_ && !title_name.isEmpty();
        (input_.edit_profile_ ? scope_title_ : scope_default_)->setChecked(true);
    }
    RefreshPort();
    RebuildDeviceList();
    buttons_->button(QDialogButtonBox::Save)->setEnabled(false);
}

void ControlsDialog::Refresh() {
    if (device_revision_ != input_.device_revision_) RefreshAssignment();
    if (was_capturing_ != input_.Capturing()) {
        UpdateBindingLabels();
        buttons_->button(QDialogButtonBox::Save)->setEnabled(Dirty());
    }
    // The Controls menu quick picks can change the port while this window is open.
    if (pad_count_->value() != config_.pad_count ||
        extra_device_->currentIndex() != static_cast<int>(config_.control_port_mode) ||
        crosshair_->isChecked() != config_.arcade_lightgun_crosshair) {
        RefreshPort();
        RebuildDeviceList();
        buttons_->button(QDialogButtonBox::Save)->setEnabled(Dirty());
    }
}

bool ControlsDialog::eventFilter(QObject* watched, QEvent* event) {
    if (!isVisible() || !input_.Capturing()) return false;
    if (watched == this && event->type() == QEvent::WindowDeactivate) {
        input_.CancelCapture();
        UpdateBindingLabels();
    }
    const auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget || (widget != this && !isAncestorOf(widget))) return false;
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease) return false;
    const auto& key = *static_cast<QKeyEvent*>(event);
    SDL_Event translated{};
    translated.type = key.type() == QEvent::KeyPress ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    translated.key.scancode = Scancode(key);
    translated.key.repeat = key.isAutoRepeat();
    const bool handled = input_.ProcessEvent(translated);
    Refresh();
    return handled;
}

} // namespace m2::qt
