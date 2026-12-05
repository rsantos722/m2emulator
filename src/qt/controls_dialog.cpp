#include "controls_dialog.h"
#include "emulator_view.h"

#include <QApplication>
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
#include <QMouseEvent>
#include <QPixmap>
#include <QPushButton>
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
constexpr std::array device_order{
    InputGroup::Pad1, InputGroup::Pad2, InputGroup::Pad3, InputGroup::Pad4,
    InputGroup::Pad5, InputGroup::Pad6, InputGroup::Pad7, InputGroup::Pad8,
    InputGroup::Mouse, InputGroup::Flightstick, InputGroup::Lightgun, InputGroup::Lightgun2, InputGroup::Jamma};
constexpr std::size_t key_slot = 0, controller_slot = 2, mouse_slot = 4;

bool IsPad(InputGroup group) { return static_cast<int>(group) < static_cast<int>(InputGroup::Jamma); }
bool IsGun(InputGroup group) { return group == InputGroup::Lightgun || group == InputGroup::Lightgun2; }

QString ButtonLabel(const std::string& source) {
    static const std::map<std::string, const char*> names{
        {"dpadup", "D-pad Up"}, {"dpup", "D-pad Up"}, {"dpaddown", "D-pad Down"}, {"dpdown", "D-pad Down"},
        {"dpadleft", "D-pad Left"}, {"dpleft", "D-pad Left"}, {"dpadright", "D-pad Right"}, {"dpright", "D-pad Right"},
        {"south", "A"}, {"east", "B"}, {"west", "X"}, {"north", "Y"},
        {"leftshoulder", "LB"}, {"rightshoulder", "RB"}, {"start", "Start"},
        {"back", "Back"}, {"guide", "Guide"}, {"leftstick", "L3"}, {"rightstick", "R3"},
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
    constexpr std::array labels{"Left Stick X", "Left Stick Y", "Right Stick X", "Right Stick Y", "LT", "RT"};
    const auto it = std::find(axes.begin(), axes.end(), axis);
    const auto name = it == axes.end() ? "Axis " + axis : labels[static_cast<std::size_t>(it - axes.begin())];
    if (axis.ends_with("trigger") && source[sign] == '+') return QString::fromStdString(name);
    return QString::fromStdString(name + source[sign]);
}

QColor CrosshairColor(const CrosshairSettings& settings) {
    const auto& c = settings.color;
    return QColor::fromRgbF(c[0], c[1], c[2], c[3]);
}

std::vector<std::size_t> SlotsFor(InputManager::CaptureKind kind) {
    if (kind == InputManager::CaptureKind::Keyboard) return {key_slot, key_slot + 1, mouse_slot};
    if (kind == InputManager::CaptureKind::Controller) return {controller_slot, controller_slot + 1};
    return {controller_slot};
}
}

ControlsDialog::ControlsDialog(QWidget* parent, InputManager& input, LaunchConfig& config, Callbacks callbacks)
    : QDialog(parent), input_(input), config_(config), callbacks_(std::move(callbacks)) {
    setWindowTitle("Controllers");
    resize(860, 560);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(BuildPortBar());

    auto* split = new QSplitter;
    split->setChildrenCollapsible(false);
    devices_ = new QListWidget;
    devices_->setMinimumWidth(150);
    split->addWidget(devices_);
    split->addWidget(BuildDevicePage());
    split->setStretchFactor(1, 1);
    split->setSizes({170, 680});
    layout->addWidget(split, 1);

    buttons_ = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    reset_device_ = buttons_->addButton("Reset", QDialogButtonBox::ResetRole);
    layout->addWidget(buttons_);
    connect(buttons_, &QDialogButtonBox::accepted, this, [this] { if (Save()) accept(); });
    connect(buttons_->button(QDialogButtonBox::Cancel), &QPushButton::clicked, this, [this] { Discard(); });
    disconnect(buttons_, &QDialogButtonBox::rejected, nullptr, nullptr);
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

    connect(devices_, &QListWidget::currentRowChanged, this, [this] { ShowDevice(); });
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
        set(controller_slot, source);
    } else {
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

void ControlsDialog::ClearCell(const ButtonEntry& entry) {
    input_.CancelCapture();
    for (const std::size_t slot : SlotsFor(entry.kind))
        input_.SetBinding({entry.cell.group, entry.cell.row, slot}, "");
    UpdateBindingLabels();
    Changed();
}

QWidget* ControlsDialog::BuildPortBar() {
    auto* bar = new QWidget;
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);

    scope_label_ = new QLabel("Profile");
    scope_ = new QComboBox;
    scope_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    row->addWidget(scope_label_);
    row->addWidget(scope_);
    row->addSpacing(12);

    row->addWidget(new QLabel("Pads"));
    pad_count_ = new QSpinBox;
    pad_count_->setRange(1, 8);
    pad_count_->setMinimumWidth(52);
    row->addWidget(pad_count_);
    row->addSpacing(12);

    row->addWidget(new QLabel("Plugged-in Peripheral"));
    extra_device_ = new QComboBox;
    extra_device_->addItems({"None", "Mouse", "Flightstick", "Lightgun"});
    row->addWidget(extra_device_);
    row->addStretch();

    connect(scope_, &QComboBox::currentIndexChanged, this, [this](int index) {
        input_.edit_profile_ = index > 0 && has_title_;
        input_.CancelCapture();
        ShowDevice();
    });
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
    return bar;
}

QWidget* ControlsDialog::BuildDevicePage() {
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 0, 0, 0);

    assignment_row_ = new QWidget;
    auto* assignment = new QFormLayout(assignment_row_);
    assignment->setContentsMargins(0, 0, 0, 4);
    assignment->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    assignment_ = new QComboBox;
    assignment->addRow("Controller", assignment_);
    layout->addWidget(assignment_row_);

    bindings_ = new QTableWidget(0, 3);
    bindings_->setHorizontalHeaderLabels({"Control", "Keyboard / Mouse", "Controller"});
    bindings_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    bindings_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    bindings_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    bindings_->verticalHeader()->hide();
    bindings_->verticalHeader()->setDefaultSectionSize(QPushButton("—").sizeHint().height() + 4);
    bindings_->setSelectionMode(QAbstractItemView::NoSelection);
    bindings_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    bindings_->setFocusPolicy(Qt::NoFocus);
    bindings_->setShowGrid(false);
    layout->addWidget(bindings_, 1);

    crosshair_group_ = new QGroupBox("Crosshair");
    auto* crosshair = new QHBoxLayout(crosshair_group_);
    crosshair_ = new QCheckBox("Show");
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

    connect(assignment_, &QComboBox::activated, this, [this] {
        const auto player = static_cast<std::size_t>(CurrentGroup());
        const auto identity = assignment_->currentData().toString().toStdString();
        if (!identity.empty() && identity != "none")
            for (auto& assigned : input_.assignments) if (assigned == identity) assigned.clear();
        input_.assignments[player] = identity;
        RefreshAssignment();
        Changed();
    });
    connect(crosshair_, &QCheckBox::toggled, this, [this](bool checked) {
        config_.arcade_lightgun_crosshair = checked;
        crosshair_style_->setEnabled(checked);
        crosshair_size_->setEnabled(checked);
        crosshair_color_->setEnabled(checked);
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
    const bool title_scope = has_title_ && scope_->currentIndex() > 0;
    const bool title_bindings = input_.profile_bindings != snapshot_.profile;
    if (!callbacks_.save(title_scope, title_bindings)) return false;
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
    if (!Dirty()) { QDialog::reject(); return; }
    const auto choice = QMessageBox::question(this, "Controllers", "Save changes?",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (choice == QMessageBox::Save) { if (Save()) QDialog::reject(); }
    else if (choice == QMessageBox::Discard) Discard();
}

InputGroup ControlsDialog::CurrentGroup() const {
    const auto* item = devices_->currentItem();
    return item ? static_cast<InputGroup>(item->data(Qt::UserRole).toInt()) : InputGroup::Pad1;
}

bool ControlsDialog::Connected(InputGroup group) const {
    if (!has_title_) return true;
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
        auto* item = new QListWidgetItem(device_names[static_cast<std::size_t>(group)]);
        item->setData(Qt::UserRole, static_cast<int>(group));
        if (!connected)
            item->setForeground(palette().brush(QPalette::Disabled, QPalette::Text));
        devices_->addItem(item);
        if (group == previous) select = devices_->count() - 1;
    }
    devices_->setCurrentRow(select >= 0 ? select : 0);
    ShowDevice();
}

void ControlsDialog::ShowDevice() {
    input_.CancelCapture();
    const auto group = CurrentGroup();
    assignment_row_->setVisible(IsPad(group));
    crosshair_group_->setVisible(IsGun(group));
    RefreshAssignment();
    RebuildBindings();
}

void ControlsDialog::RebuildBindings() {
    input_.CancelCapture();
    binding_buttons_.clear();
    bindings_->clearSpans();
    bindings_->setRowCount(0);
    const auto group = CurrentGroup();
    const auto names = ControlNames(group);

    const auto make_button = [&](InputManager::BindingCell cell, InputManager::CaptureKind kind) {
        auto* button = new QPushButton;
        button->setAutoDefault(false);
        button->setContextMenuPolicy(Qt::CustomContextMenu);
        button->setStyleSheet("QPushButton { text-align: left; padding-left: 8px; }");
        button->installEventFilter(this);
        const ButtonEntry entry{cell, kind, button};
        binding_buttons_.push_back(entry);
        connect(button, &QPushButton::clicked, this, [this, cell, kind] {
            if (input_.capture_ == cell) input_.CancelCapture();
            else input_.BeginCapture(cell, kind, QApplication::keyboardModifiers().testFlag(Qt::ShiftModifier));
            UpdateBindingLabels();
        });
        connect(button, &QPushButton::customContextMenuRequested, this,
            [this, entry](const QPoint& point) { ShowBindingOptions(entry, point); });
        return button;
    };

    for (std::size_t row = 0; row < names.size(); ++row) {
        if (group == InputGroup::Jamma && (row == 11 || row == 12 || row == 14)) continue;
        const int table_row = bindings_->rowCount();
        bindings_->insertRow(table_row);
        bindings_->setItem(table_row, 0, new QTableWidgetItem(names[row]));
        if (IsAxis(group, row)) {
            bindings_->setSpan(table_row, 1, 1, 2);
            bindings_->setCellWidget(table_row, 1, make_button({group, row, 0}, InputManager::CaptureKind::Axis));
        } else {
            bindings_->setCellWidget(table_row, 1, make_button({group, row, 0}, InputManager::CaptureKind::Keyboard));
            bindings_->setCellWidget(table_row, 2, make_button({group, row, 1}, InputManager::CaptureKind::Controller));
        }
    }
    UpdateBindingLabels();
}

void ControlsDialog::UpdateBindingLabels() {
    const bool title = input_.edit_profile_;
    const auto group = CurrentGroup();
    auto effective = Effective();
    const auto controls = Controls(effective, group);
    const auto names = ControlNames(group);
    for (const auto& entry : binding_buttons_) {
        const auto& binding = controls[entry.cell.row];
        QStringList inputs;
        bool overridden = false;
        for (const std::size_t slot : SlotsFor(entry.kind)) {
            overridden = overridden || (title && input_.profile_bindings.contains(BindingId(entry.cell.group, entry.cell.row, slot)));
            const auto& source = binding.*BindingSlots[slot];
            if (source.empty()) continue;
            inputs << (slot == mouse_slot ? "Mouse " + QString::fromStdString(source) : SourceLabel(source));
        }
        QString label = inputs.isEmpty() ? QString::fromUtf8("—") : inputs.join(", ");
        const bool capturing = input_.capture_ == entry.cell;
        if (capturing) {
            if (entry.kind == InputManager::CaptureKind::Axis) label = "Move axis…";
            else if (entry.kind == InputManager::CaptureKind::Keyboard) label = input_.append_ ? "Add key…" : "Press key…";
            else label = input_.append_ ? "Add input…" : "Press button…";
        }
        entry.button->setText(QString(label).replace("&", "&&"));
        auto font = entry.button->font();
        font.setBold(capturing || overridden);
        entry.button->setFont(font);
        entry.button->setAccessibleName(QString("%1: %2").arg(names[entry.cell.row], label));
        entry.button->setToolTip(inputs.isEmpty() ? QString() : inputs.join('\n'));
    }
    was_capturing_ = input_.Capturing();
    reset_device_->setText(title ? "Use Defaults" : "Reset");
}

void ControlsDialog::ShowBindingOptions(const ButtonEntry& entry, const QPoint& point) {
    input_.CancelCapture();
    UpdateBindingLabels();
    const auto cell = entry.cell;
    const auto set = [this, cell](std::size_t slot, const std::string& value) {
        input_.SetBinding({cell.group, cell.row, slot}, value);
        UpdateBindingLabels();
        Changed();
    };
    auto effective = Effective();
    const auto binding = Controls(effective, cell.group)[cell.row];
    QMenu menu(this);
    if (entry.kind == InputManager::CaptureKind::Keyboard) {
        menu.addAction("Add Alternate Key…", this, [this, entry] {
            input_.BeginCapture(entry.cell, entry.kind, true);
            UpdateBindingLabels();
        });
        auto* mouse = menu.addMenu("Mouse Button");
        for (const auto* name : MouseButtonNames) {
            auto* action = mouse->addAction(name, this, [set, name] { set(mouse_slot, name); });
            action->setCheckable(true);
            action->setChecked(binding.mouse == name);
        }
        if (!binding.mouse.empty()) mouse->addAction("None", this, [set] { set(mouse_slot, ""); });
    } else if (entry.kind == InputManager::CaptureKind::Controller) {
        menu.addAction("Add Alternate Input…", this, [this, entry] {
            input_.BeginCapture(entry.cell, entry.kind, true);
            UpdateBindingLabels();
        });
    } else {
        if (cell.group == InputGroup::Mouse || IsGun(cell.group)) {
            menu.addAction("Mouse X", this, [set] { set(controller_slot, "Mouse X"); });
            menu.addAction("Mouse Y", this, [set] { set(controller_slot, "Mouse Y"); });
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

    const auto slot_list = SlotsFor(entry.kind);
    bool any = false;
    for (const std::size_t slot : slot_list) {
        const auto& source = binding.*BindingSlots[slot];
        if (source.empty()) continue;
        if (!any) menu.addSeparator();
        any = true;
        const auto label = slot == mouse_slot ? "Mouse " + QString::fromStdString(source) : SourceLabel(source);
        menu.addAction(QString("Remove %1").arg(label), this, [set, slot] { set(slot, ""); });
    }
    if (any)
        menu.addAction("Clear", this, [this, entry] { ClearCell(entry); });

    if (input_.edit_profile_) {
        const bool overridden = std::ranges::any_of(slot_list, [&](std::size_t slot) {
            return input_.profile_bindings.contains(BindingId(cell.group, cell.row, slot));
        });
        if (overridden) {
            menu.addSeparator();
            menu.addAction("Use Default", this, [this, cell, slot_list] {
                for (const std::size_t slot : slot_list)
                    input_.profile_bindings.erase(BindingId(cell.group, cell.row, slot));
                UpdateBindingLabels();
                Changed();
            });
        }
    }
    menu.exec(entry.button->mapToGlobal(point));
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
        ? QString::fromUtf8("Auto — ") + QString::fromStdString(active->name)
        : QString("Auto"), "");
    assignment_->addItem("None", "none");
    for (const auto& device : input_.devices_) {
        const auto count = std::ranges::count(input_.devices_, device.identity, &Controller::identity);
        const int index = assignment_->count();
        assignment_->addItem(QString::fromStdString(device.name), QString::fromStdString(device.identity));
        if (count > 1) {
            auto* model = qobject_cast<QStandardItemModel*>(assignment_->model());
            auto* item = model->item(index);
            item->setEnabled(false);
        }
    }
    if (!assigned.empty() && assigned != "none" && !active) {
        assignment_->addItem("Disconnected", selection);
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
    crosshair_style_->setEnabled(config_.arcade_lightgun_crosshair);
    crosshair_size_->setEnabled(config_.arcade_lightgun_crosshair);
    crosshair_color_->setEnabled(config_.arcade_lightgun_crosshair);
    const auto color = CrosshairColor(config_.crosshair);
    QPixmap swatch(14, 14);
    swatch.fill(color);
    crosshair_color_->setIcon(QIcon(swatch));
    crosshair_color_->setText(color.name(QColor::HexRgb).toUpper());
}

void ControlsDialog::Reload(const QString& title_name, bool prefer_title_scope) {
    snapshot_ = Capture();
    has_title_ = !title_name.isEmpty();
    {
        const QSignalBlocker blocker(scope_);
        scope_->clear();
        scope_->addItem("Global", false);
        if (has_title_) scope_->addItem(title_name, true);
        scope_label_->setVisible(has_title_);
        scope_->setVisible(has_title_);
        const bool use_title = has_title_ && (prefer_title_scope || !input_.profile_bindings.empty());
        input_.edit_profile_ = use_title;
        scope_->setCurrentIndex(use_title ? 1 : 0);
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
    if (pad_count_->value() != config_.pad_count ||
        extra_device_->currentIndex() != static_cast<int>(config_.control_port_mode) ||
        crosshair_->isChecked() != config_.arcade_lightgun_crosshair) {
        RefreshPort();
        RebuildDeviceList();
        buttons_->button(QDialogButtonBox::Save)->setEnabled(Dirty());
    }
}

bool ControlsDialog::eventFilter(QObject* watched, QEvent* event) {
    if (!isVisible()) return false;
    if (event->type() == QEvent::MouseButtonPress) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::MiddleButton) {
            for (const auto& entry : binding_buttons_) {
                if (watched == entry.button) {
                    ClearCell(entry);
                    return true;
                }
            }
        }
    }
    if (!input_.Capturing()) return false;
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
