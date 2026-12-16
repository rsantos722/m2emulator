#include "shell.h"
#include "about_dialog.h"
#include "controls_dialog.h"
#include "imgui_panel.h"

#include <QAction>
#include <QActionGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QFileDialog>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTableWidget>
#include <QToolBar>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace m2::qt {
using namespace frontend;
namespace {
const QString media_filter = "M2 media (*.iso *.cue *.toc *.chd *.image *.zip);;All files (*)";
const QString disc_filter = "Disc images (*.iso *.cue *.toc *.chd *.image);;All files (*)";
const QString profile_filter = "M2 profiles (*.m2profile.json);;JSON files (*.json)";

std::string FirmwareIssue(const LaunchConfig& config) {
    if (config.boot_rom.empty()) {
        if (config.preset == HardwarePreset::KonamiArcade)
            return "Konami boot ROM not found.";
        return std::string(PresetName(config.preset)) + " boot ROM is not configured.";
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(config.boot_rom, ec))
        return "Boot ROM not found: " + config.boot_rom;
    return {};
}

enum LibraryColumn { kStatusColumn, kTitleColumn, kSystemColumn, kRegionColumn, kTypeColumn, kFileColumn, kColumnCount };

// Sorts by an explicit key, so the icon-only Status column orders by severity.
class SortItem : public QTableWidgetItem {
public:
    using QTableWidgetItem::QTableWidgetItem;
    bool operator<(const QTableWidgetItem& other) const override {
        const auto a = data(Qt::UserRole + 1), b = other.data(Qt::UserRole + 1);
        if (a.isValid() && b.isValid()) return a.toInt() < b.toInt();
        return QTableWidgetItem::operator<(other);
    }
};

// Green check, amber dash or red cross, drawn so no icon assets are needed.
QIcon ReadinessIcon(Readiness level, qreal dpr) {
    if (level == Readiness::Unknown) return {};
    constexpr int size = 16;
    QPixmap pixmap(QSize(size, size) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor fill = level == Readiness::Ready ? QColor(46, 158, 79) : level == Readiness::Limited ? QColor(214, 160, 23) : QColor(208, 69, 59);
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawEllipse(QRectF(1, 1, size - 2, size - 2));
    p.setPen(QPen(Qt::white, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (level == Readiness::Ready) {
        QPainterPath check;
        check.moveTo(4.5, 8.5); check.lineTo(7, 11); check.lineTo(11.5, 5.5);
        p.drawPath(check);
    } else if (level == Readiness::Limited) {
        p.drawLine(QPointF(4.5, 8), QPointF(11.5, 8));
    } else {
        p.drawLine(QPointF(5.5, 5.5), QPointF(10.5, 10.5));
        p.drawLine(QPointF(10.5, 5.5), QPointF(5.5, 10.5));
    }
    return QIcon(pixmap);
}

QString ReadinessTooltip(const ReadinessReport& report) {
    QString text = QString("<b>%1</b>").arg(ReadinessName(report.level));
    if (report.level == Readiness::Unknown) text += "<br>Not in the software database; default settings are used.";
    for (const auto& item : report.missing) text += "<br>• " + QString::fromStdString(item).toHtmlEscaped();
    for (const auto& item : report.automatic) text += "<br>✓ " + QString::fromStdString(item).toHtmlEscaped();
    return text;
}

ImGuiPanel* AddPanel(QDialog* dialog, const QString& title, QSize size) {
    dialog->setWindowTitle(title);
    dialog->resize(size);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* panel = new ImGuiPanel(dialog);
    layout->addWidget(panel);
    return panel;
}
}

Shell::Shell(std::filesystem::path settings, GlobalSettings defaults, bool welcome)
    : global(std::move(defaults)), video(new EmulatorView(this)), stopped(welcome),
      paused(welcome), settings_(std::move(settings)) {
    setWindowTitle("m2emulator");
    setAcceptDrops(true);
    pages_ = new QStackedWidget;
    setCentralWidget(pages_);
    BuildLibrary();
    pages_->addWidget(video);
    BuildMenus();
    BuildToolBar();
    statusBar()->setSizeGripEnabled(false);
    pages_->setCurrentWidget(stopped ? library_ : video);
    if (stopped) {
        ClearSession();
        resize(900, 540);
        Rescan();
    } else {
        ResizeVideo(global.scale);
        video->setFocus();
    }
    SyncActions();
}

Shell::~Shell() {
    delete controls_;
    delete console_;
}

QAction* Shell::AddAction(QMenu* menu, const QString& label, std::function<void()> invoke) {
    auto* action = menu->addAction(label);
    connect(action, &QAction::triggered, this, std::move(invoke));
    return action;
}

void Shell::BuildMenus() {
    auto* file = menuBar()->addMenu("&File");
    auto* open = AddAction(file, "Open…", [this] { ChooseMedia(); });
    open->setShortcut(QKeySequence::Open);
    AddAction(file, "Add Folder…", [this] { ChooseFolder(); });
    refresh_action_ = AddAction(file, "Refresh", [this] { Rescan(); });
    refresh_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    file->addSeparator();
    AddAction(file, "New Custom System…", [this] { NewProfile(); });
    AddAction(file, "Load Profile…", [this] { LoadProfileFile(); });
    save_profile_action_ = AddAction(file, "Save Profile As…", [this] { SaveProfileFile(); });
    file->addSeparator();
    auto* settings = AddAction(file, "Settings…", [this] { GlobalSetup(); });
    settings->setShortcut(QKeySequence::Preferences);
    settings->setMenuRole(QAction::PreferencesRole);
    auto* about = AddAction(file, "About m2emulator…", [this] { ShowAboutDialog(this); });
    about->setMenuRole(QAction::AboutRole);
    file->addSeparator();
    auto* quit = AddAction(file, "Quit", [this] { confirm_close_ = true; close(); confirm_close_ = false; });
    quit->setShortcut(QKeySequence::Quit);
    quit->setMenuRole(QAction::QuitRole);

    auto* emulation = menuBar()->addMenu("&Emulation");
    play_pause_action_ = AddAction(emulation, "Play", [this] { PlayOrPause(); });
    running_actions_.push_back(AddAction(emulation, "Stop", [this] { if (CloseControlsIfOpen()) dispatch(Action::Stop); }));
    step_action_ = AddAction(emulation, "Step Frame\tF2", [this] { dispatch(Action::Step); });
    emulation->addSeparator();
    running_actions_.push_back(AddAction(emulation, "Hard Reset\tF5", [this] { dispatch(Action::HardReset); }));
    running_actions_.push_back(AddAction(emulation, "Soft Reset\tF6", [this] { dispatch(Action::SoftReset); }));
    emulation->addSeparator();
    uncapped_action_ = AddAction(emulation, "Unlimited Speed\tTab", [this] { ToggleUncapped(); });
    uncapped_action_->setCheckable(true);
    running_actions_.push_back(uncapped_action_);
    emulation->addSeparator();
    running_actions_.push_back(AddAction(emulation, "Swap Disc…", [this] { SwapDisc(); }));
    running_actions_.push_back(AddAction(emulation, "Eject Disc\tF7", [this] { dispatch(Action::Eject); }));
    running_actions_.push_back(AddAction(emulation, "Reinsert Disc\tF8", [this] { dispatch(Action::Reinsert); }));
    emulation->addSeparator();
    properties_action_ = AddAction(emulation, "Properties…", [this] { GameProperties(); });

    auto* controls = menuBar()->addMenu("&Controls");
    auto* configure_controls = AddAction(controls, "Configure…", [this] { OpenControls(); });
    configure_controls->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    addAction(configure_controls);
    controls->addSeparator();

    auto* pads_group = new QActionGroup(this);
    auto* pads = controls->addMenu("Control Pads");
    std::vector<QAction*> pad_actions;
    for (int n = 1; n <= 8; ++n) {
        auto* action = AddAction(pads, n == 1 ? QString("1 Pad") : QString("%1 Pads").arg(n), [this, n] {
            launch.pad_count = n;
            dispatch(Action::ApplyLive);
        });
        action->setCheckable(true);
        pads_group->addAction(action);
        pad_actions.push_back(action);
    }

    auto* extra_group = new QActionGroup(this);
    auto* extra = controls->addMenu("Plugged-in Peripheral");
    std::vector<QAction*> extra_actions;
    const QStringList modes{"None", "Mouse", "Flightstick", "Lightgun"};
    for (int n = 0; n < modes.size(); ++n) {
        const auto mode = static_cast<ControlPortMode>(n);
        auto* action = AddAction(extra, modes[n], [this, mode] {
            launch.control_port_mode = mode;
            dispatch(Action::ApplyLive);
        });
        action->setCheckable(true);
        extra_group->addAction(action);
        extra_actions.push_back(action);
    }

    controls->addSeparator();
    auto* crosshair = AddAction(controls, "Lightgun Crosshair", [this] {
        launch.arcade_lightgun_crosshair = !launch.arcade_lightgun_crosshair;
        dispatch(Action::ApplyLive);
    });
    crosshair->setCheckable(true);
    connect(controls, &QMenu::aboutToShow, this, [this, pads, extra, crosshair, pad_actions, extra_actions] {
        pads->setEnabled(!stopped);
        extra->setEnabled(!stopped);
        crosshair->setEnabled(!stopped);
        crosshair->setChecked(launch.arcade_lightgun_crosshair);
        for (int i = 0; i < static_cast<int>(pad_actions.size()); ++i)
            pad_actions[static_cast<std::size_t>(i)]->setChecked(launch.pad_count == i + 1);
        for (int i = 0; i < static_cast<int>(extra_actions.size()); ++i)
            extra_actions[static_cast<std::size_t>(i)]->setChecked(static_cast<int>(launch.control_port_mode) == i);
    });

    auto* view = menuBar()->addMenu("&View");
    auto* scale = view->addMenu("Scale");
    for (int n = 1; n <= 4; ++n) {
        auto* entry = AddAction(scale, QString("%1×").arg(n), [this, n] { ResizeVideo(n); SaveGlobal(true); });
        entry->setCheckable(true);
        connect(scale, &QMenu::aboutToShow, this, [this, n, entry] { entry->setChecked(global.scale == n); });
    }
    auto* aspect = AddAction(view, "Keep Aspect Ratio", [this] { global.keep_aspect = !global.keep_aspect; SaveGlobal(true); });
    aspect->setCheckable(true);
    auto* integer = AddAction(view, "Integer Scaling", [this] { global.integer_scale = !global.integer_scale; SaveGlobal(true); });
    integer->setCheckable(true);
    view->addSeparator();
    auto* fullscreen = AddAction(view, "Fullscreen\tF11", [this] { ToggleFullscreen(); });
    fullscreen->setCheckable(true);
    auto* menu_toggle = AddAction(view, "Menu && Toolbar\tF9", [this] { ToggleMenu(); });
    menu_toggle->setCheckable(true);
    connect(view, &QMenu::aboutToShow, this, [this, integer, aspect, fullscreen, menu_toggle] {
        integer->setChecked(global.integer_scale);
        aspect->setChecked(global.keep_aspect);
        fullscreen->setChecked(isFullScreen());
        menu_toggle->setChecked(!menuBar()->isHidden());
    });
    view->addSeparator();
    running_actions_.push_back(AddAction(view, "Screenshot\tF12", [this] {
        if (!stopped && video->shortcut) {
            QKeyEvent event(QEvent::KeyPress, Qt::Key_F12, Qt::NoModifier);
            video->shortcut(event);
        }
    }));

    auto* tools = menuBar()->addMenu("&Tools");
    auto* console_action = AddAction(tools, "DevKit Console\tF10", [this] { ToggleConsole(); });
    console_action->setCheckable(true);
    connect(tools, &QMenu::aboutToShow, this, [this, console_action] {
        console_action->setChecked(console_ && console_->isVisible());
    });
    tools->addSeparator();
    AddAction(tools, "New IDE Hard Disk Image…", [this] { CreateMedia(false); });
    AddAction(tools, "New SuperDisk Image…", [this] { CreateMedia(true); });

    auto* help = menuBar()->addMenu("&Help");
    AddAction(help, "Shortcuts", [this] { ShowShortcuts(); });

    for (const auto key : {Qt::Key_F9, Qt::Key_F10, Qt::Key_F11}) {
        auto* action = new QAction(this);
        action->setShortcut(QKeySequence(key));
        addAction(action);
        connect(action, &QAction::triggered, this, [this, key] {
            switch (key) {
            case Qt::Key_F9: ToggleMenu(); break;
            case Qt::Key_F10: ToggleConsole(); break;
            case Qt::Key_F11: ToggleFullscreen(); break;
            default: break;
            }
        });
    }

    find_shortcut_ = new QShortcut(QKeySequence::Find, this);
    connect(find_shortcut_, &QShortcut::activated, this, [this] {
        if (!stopped || !search_) return;
        search_->setFocus();
        search_->selectAll();
    });
}

void Shell::BuildToolBar() {
    toolbar_ = addToolBar("Toolbar");
    toolbar_->setObjectName("MainToolBar");
    toolbar_->setMovable(false);
    toolbar_->setFloatable(false);
    toolbar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar_->setContextMenuPolicy(Qt::PreventContextMenu);
    const auto icon = [this](const char* name, QStyle::StandardPixmap fallback) {
        return QIcon::fromTheme(name, style()->standardIcon(fallback));
    };
    const auto tool = [this](const QIcon& ic, const QString& label, const QString& tip, std::function<void()> invoke) {
        auto* action = toolbar_->addAction(ic, label);
        action->setToolTip(tip);
        connect(action, &QAction::triggered, this, std::move(invoke));
        return action;
    };
    tool(icon("folder-open", QStyle::SP_DialogOpenButton), "Open", "Open (Ctrl+O)", [this] { ChooseMedia(); });
    toolbar_->addSeparator();
    play_pause_action_->setIcon(icon("media-playback-start", QStyle::SP_MediaPlay));
    toolbar_->addAction(play_pause_action_);
    running_actions_.push_back(tool(icon("media-playback-stop", QStyle::SP_MediaStop), "Stop", "Stop",
        [this] { if (CloseControlsIfOpen()) dispatch(Action::Stop); }));
    running_actions_.push_back(tool(icon("view-refresh", QStyle::SP_BrowserReload), "Reset", "Hard Reset (F5)",
        [this] { dispatch(Action::HardReset); }));
    toolbar_->addSeparator();
    tool(icon("view-fullscreen", QStyle::SP_TitleBarMaxButton), "Fullscreen", "Fullscreen (F11)", [this] { ToggleFullscreen(); });
    toolbar_->addSeparator();
    properties_action_->setIcon(icon("document-properties", QStyle::SP_FileDialogDetailedView));
    properties_action_->setIconText("Properties");
    properties_action_->setToolTip("Properties");
    toolbar_->addAction(properties_action_);
    tool(icon("input-gaming", QStyle::SP_ComputerIcon), "Inputs", "Inputs (Ctrl+I)", [this] { OpenControls(); });
    tool(icon("preferences-system", QStyle::SP_FileDialogInfoView), "Settings", "Settings", [this] { GlobalSetup(); });
}

void Shell::SyncActions() {
    for (auto* action : running_actions_) action->setEnabled(!stopped);
    const auto icon = [this](const char* name, QStyle::StandardPixmap fallback) {
        return QIcon::fromTheme(name, style()->standardIcon(fallback));
    };
    const bool selected = table_ && !table_->selectedItems().empty();
    if (stopped) {
        play_pause_action_->setIcon(icon("media-playback-start", QStyle::SP_MediaPlay));
        play_pause_action_->setText("Play");
        play_pause_action_->setIconText("Play");
        play_pause_action_->setToolTip("Play");
        play_pause_action_->setEnabled(selected);
    } else if (paused) {
        play_pause_action_->setIcon(icon("media-playback-start", QStyle::SP_MediaPlay));
        play_pause_action_->setText("Resume\tF1");
        play_pause_action_->setIconText("Resume");
        play_pause_action_->setToolTip("Resume (F1)");
        play_pause_action_->setEnabled(true);
    } else {
        play_pause_action_->setIcon(icon("media-playback-pause", QStyle::SP_MediaPause));
        play_pause_action_->setText("Pause\tF1");
        play_pause_action_->setIconText("Pause");
        play_pause_action_->setToolTip("Pause (F1)");
        play_pause_action_->setEnabled(true);
    }
    step_action_->setEnabled(paused && !stopped);
    uncapped_action_->setChecked(uncapped);
    properties_action_->setEnabled(!stopped || selected);
    save_profile_action_->setEnabled(!stopped || !active_profile_path.empty());
    if (refresh_action_) refresh_action_->setEnabled(stopped);
    if (find_shortcut_) find_shortcut_->setEnabled(stopped);
}

void Shell::TogglePause() {
    if (stopped) return;
    paused = !paused;
    SyncActions();
    if (dispatch) dispatch(Action::PauseChanged);
    video->setFocus();
}

void Shell::ToggleUncapped() {
    if (stopped) return;
    uncapped = !uncapped;
    SyncActions();
    if (dispatch) dispatch(Action::PauseChanged);
    video->setFocus();
}

void Shell::ResizeVideo(int scale) {
    global.scale = scale;
    const int toolbar = toolbar_ && toolbar_->isVisible() ? toolbar_->sizeHint().height() : 0;
    const int status = statusBar()->isVisible() ? statusBar()->sizeHint().height() : 0;
    resize(640 * scale, 480 * scale + menuBar()->sizeHint().height() + toolbar + status);
}

void Shell::ToggleMenu() {
    const bool show = menuBar()->isHidden();
    menuBar()->setVisible(show);
    toolbar_->setVisible(show);
    statusBar()->setVisible(show);
}

void Shell::ToggleFullscreen() {
    if (isFullScreen()) {
        showNormal();
        if (global.auto_hide_menu_in_fullscreen) {
            menuBar()->show();
            toolbar_->show();
            statusBar()->show();
        }
    } else {
        if (global.auto_hide_menu_in_fullscreen) {
            menuBar()->hide();
            toolbar_->hide();
            statusBar()->hide();
        }
        showFullScreen();
    }
}

std::string Shell::ActiveTitle() const {
    if (custom_ && !profile_name_.empty()) return profile_name_;
    if (advisory_ && !advisory_->title.empty()) return advisory_->title;
    if (!media_display_name_.empty()) return media_display_name_;
    if (!active_profile_path.empty()) return active_profile_path.stem().string();
    return {};
}

const Shell::LibraryRow* Shell::SelectedRow() const {
    const auto* selected = table_->currentItem();
    if (!selected || table_->selectedItems().empty()) return nullptr;
    return &rows_.at(selected->data(Qt::UserRole).toULongLong());
}

std::string Shell::RowKey(const LibraryRow& row) const {
    return row.profile ? "p:" + row.profile->id : "m:" + row.media.fingerprint;
}

void Shell::PlayOrPause() {
    if (!stopped) {
        TogglePause();
        return;
    }
    OpenLibraryRow(false);
}

void Shell::GameProperties() {
    if (stopped) OpenLibraryRow(true);
    else ConfigureMachine();
}

void Shell::SwapDisc() {
    const auto path = QFileDialog::getOpenFileName(this, "Swap Disc", {}, disc_filter);
    if (!path.isEmpty()) OpenMedia(path.toStdString());
}

void Shell::ShowShortcuts() {
    QMessageBox box(this);
    box.setWindowTitle("Shortcuts");
    box.setTextFormat(Qt::RichText);
    box.setText(
        "<table cellspacing='4'>"
        "<tr><td><b>F1</b></td><td>Pause / Resume</td></tr>"
        "<tr><td><b>F2</b></td><td>Step frame</td></tr>"
        "<tr><td><b>F5</b> / <b>F6</b></td><td>Hard / Soft reset</td></tr>"
        "<tr><td><b>F7</b> / <b>F8</b></td><td>Eject / Reinsert disc</td></tr>"
        "<tr><td><b>Tab</b></td><td>Unlimited speed</td></tr>"
        "<tr><td><b>F9</b></td><td>Toggle interface</td></tr>"
        "<tr><td><b>F10</b></td><td>DevKit console</td></tr>"
        "<tr><td><b>F11</b>, <b>Alt+Enter</b></td><td>Fullscreen</td></tr>"
        "<tr><td><b>Esc</b></td><td>Exit fullscreen</td></tr>"
        "<tr><td><b>F12</b></td><td>Screenshot</td></tr>"
        "<tr><td><b>Ctrl+I</b></td><td>Inputs</td></tr>"
        "</table>");
    box.exec();
}

void Shell::closeEvent(QCloseEvent* event) {
    const bool user = event->spontaneous() || confirm_close_;
    if (user && !stopped && QMessageBox::question(this, "Quit m2emulator", "Stop emulation and quit?") != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    event->accept();
}

void Shell::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && isFullScreen()) { ToggleFullscreen(); return; }
    QMainWindow::keyPressEvent(event);
}

bool Shell::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (watched == search_ && key->key() == Qt::Key_Escape) {
            if (!search_->text().isEmpty()) search_->clear();
            table_->setFocus();
            return true;
        }
        if (watched == table_ && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            if (SelectedRow()) { OpenLibraryRow(false); return true; }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

bool Shell::CloseControlsIfOpen() {
    if (!controls_ || !controls_->isVisible()) return true;
    controls_->close();
    return !controls_->isVisible();
}

void Shell::ClearSession() {
    active_profile_path.clear();
    title_id_.clear();
    profile_name_.clear();
    profile_id_.clear();
    media_display_name_.clear();
    custom_ = false;
    advisory_.reset();
    generated_paths_.clear();
    pending_overrides_ = {};
    launch = ResolveLaunchConfig(global, HardwarePreset::FZ35S);
}

bool Shell::LoadRowContext(const LibraryRow& row) {
    active_profile_path.clear();
    generated_paths_.clear();
    if (row.profile) {
        advisory_.reset();
        custom_ = true;
        profile_name_ = row.profile->name;
        profile_id_ = title_id_ = row.profile->id;
        media_display_name_.clear();
        auto defaults = global;
        if (global.isolate_saves_per_title) defaults.saves_dir.clear();
        launch = ResolveLaunchConfig(defaults, *row.preset, {}, row.profile->overrides);
        return true;
    }
    const auto media = FingerprintMedia(row.media.path);
    if (!media.error.empty()) { ShowError(media.error); return false; }
    custom_ = false;
    profile_name_.clear();
    profile_id_.clear();
    title_id_ = media.fingerprint;
    media_display_name_ = media.display_name;
    LaunchConfigOverrides overrides;
    std::string error;
    if (media.media_kind != MediaKind::Folder)
        LoadTitleOverride(settings_.parent_path(), title_id_, overrides, error);
    SetAdvisory(media);
    auto defaults = global;
    if (global.isolate_saves_per_title) defaults.saves_dir.clear();
    launch = ResolveMediaLaunchConfig(defaults, media, advisory_ ? &*advisory_ : nullptr, overrides);
    return true;
}

void Shell::OpenControls(bool prefer_title_scope) {
    if (!controls_) {
        controls_ = new ControlsDialog(this, input, launch, {
            [this](bool title_scope, bool title_bindings) { return SaveInput(title_scope, title_bindings); },
            [this] { return InheritedInputBindings(); },
            [this] { PreviewInput(); }});
        connect(controls_, &QDialog::finished, this, [this] {
            input.CancelCapture();
            input.open = false;
            if (stopped) { ClearSession(); Rescan(); }
        });
    }
    if (!input.open) {
        if (stopped && !prefer_title_scope) ClearSession();
        input.shared_bindings = global.input_bindings;
        input.profile_bindings = launch.profile_bindings;
        input.assignments = global.controller_assignments;
        input.open = true;
        const bool has_profile = !active_profile_path.empty() || custom_ || !title_id_.empty();
        if (has_profile) {
            const auto name = ActiveTitle();
            controls_->Reload(QString::fromStdString(name.empty() ? "Current Game" : name), prefer_title_scope);
        } else {
            controls_->Reload({});
        }
    }
    controls_->show();
    controls_->activateWindow();
}

void Shell::ToggleConsole() {
    if (!console_) {
        console_ = new QDialog(this, Qt::Tool);
        console_panel_ = AddPanel(console_, "DevKit Console", {680, 300});
        console_panel_->draw = [this] { if (console_draw) console_draw(); };
        auto* shortcut = new QShortcut(QKeySequence(Qt::Key_F10), console_);
        connect(shortcut, &QShortcut::activated, console_, &QDialog::close);
    }
    if (console_->isVisible()) { console_->close(); return; }
    console_->show();
    console_->activateWindow();
    console_panel_->setFocus();
}

void Shell::UpdateTools() {
    if (controls_ && controls_->isVisible()) controls_->Refresh();
    if (console_ && console_->isVisible()) console_panel_->update();
}

void Shell::Toast(const std::string& text) {
    statusBar()->showMessage(QString::fromStdString(text), 3000);
}

void Shell::ShowError(const std::string& text) {
    QMessageBox::warning(this, "m2emulator", QString::fromStdString(text));
}

void Shell::BuildLibrary() {
    library_ = new QWidget;
    pages_->addWidget(library_);
    auto* outer = new QVBoxLayout(library_);
    outer->setContentsMargins(0, 0, 0, 0);
    library_pages_ = new QStackedWidget;
    outer->addWidget(library_pages_);

    library_list_ = new QWidget;
    library_pages_->addWidget(library_list_);
    auto* layout = new QVBoxLayout(library_list_);
    auto* bar = new QHBoxLayout;
    layout->addLayout(bar);
    search_ = new QLineEdit;
    search_->setPlaceholderText("Search");
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    bar->addWidget(search_, 1);
    system_filter_ = new QComboBox;
    system_filter_->addItems({"All Systems", "FZ-35S", "FZ-21S", "DevKit 16 MB", "Konami", "Unknown"});
    bar->addWidget(system_filter_);
    auto* refresh = new QPushButton("Refresh");
    bar->addWidget(refresh);
    connect(refresh, &QPushButton::clicked, this, [this] { Rescan(); });

    table_ = new QTableWidget(0, kColumnCount);
    table_->setHorizontalHeaderLabels({"", "Title", "System", "Region", "Type", "File"});
    table_->horizontalHeaderItem(kStatusColumn)->setToolTip("Status: whether the files this title needs have been found");
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setShowGrid(false);
    table_->setAlternatingRowColors(true);
    table_->sortByColumn(kTitleColumn, Qt::AscendingOrder);
    table_->setColumnWidth(kStatusColumn, 28);
    table_->horizontalHeader()->setSectionResizeMode(kStatusColumn, QHeaderView::Fixed);
    table_->setColumnWidth(kTitleColumn, 320);
    table_->setColumnWidth(kSystemColumn, 110);
    table_->setColumnWidth(kRegionColumn, 75);
    table_->setColumnWidth(kTypeColumn, 85);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    table_->installEventFilter(this);
    layout->addWidget(table_);

    connect(search_, &QLineEdit::textChanged, this, [this] { PopulateLibrary(); });
    connect(system_filter_, &QComboBox::currentIndexChanged, this, [this] { PopulateLibrary(); });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this] { OpenLibraryRow(false); });
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] { SyncActions(); });
    connect(table_, &QTableWidget::customContextMenuRequested, this, [this](QPoint point) {
        const int row = table_->rowAt(point.y());
        if (row < 0) return;
        table_->selectRow(row);
        const auto* selected = SelectedRow();
        if (!selected) return;
        QMenu menu(this);
        AddAction(&menu, "Play", [this] { OpenLibraryRow(false); });
        AddAction(&menu, "Properties…", [this] { OpenLibraryRow(true); });
        AddAction(&menu, "Inputs…", [this] { OpenRowControls(); });
        if (!selected->profile) {
            const auto folder = QString::fromStdString(selected->media.path.parent_path().string());
            AddAction(&menu, "Show in Folder", [folder] { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
        }
        if (selected->profile || selected->has_overrides) {
            menu.addSeparator();
            AddAction(&menu, selected->profile ? "Delete Custom System…" : "Reset Properties…", [this] { ResetLibraryRow(); });
        }
        menu.exec(table_->viewport()->mapToGlobal(point));
    });

    library_empty_ = BuildEmptyLibrary();
    library_pages_->addWidget(library_empty_);
}

QWidget* Shell::BuildEmptyLibrary() {
    auto* page = new QWidget;
    auto* outer = new QVBoxLayout(page);
    outer->addStretch(2);
    auto* column = new QVBoxLayout;
    auto* centered = new QHBoxLayout;
    centered->addStretch();
    centered->addLayout(column);
    centered->addStretch();
    outer->addLayout(centered);
    outer->addStretch(3);

    empty_label_ = new QLabel("No game folders added");
    column->addWidget(empty_label_, 0, Qt::AlignHCenter);
    column->addSpacing(8);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    auto* add_folder = new QPushButton("Add Folder…");
    add_folder->setDefault(true);
    buttons->addWidget(add_folder);
    connect(add_folder, &QPushButton::clicked, this, [this] { ChooseFolder(); });
    empty_secondary_ = new QPushButton("Open File…");
    buttons->addWidget(empty_secondary_);
    connect(empty_secondary_, &QPushButton::clicked, this, [this] {
        if (global.library_dirs.empty()) ChooseMedia();
        else Rescan();
    });
    buttons->addStretch();
    column->addLayout(buttons);
    return page;
}

void Shell::UpdateEmptyLibrary() {
    const bool no_dirs = global.library_dirs.empty();
    empty_label_->setText(no_dirs ? "No game folders added" : "No games found");
    empty_secondary_->setText(no_dirs ? "Open File…" : "Refresh");
    library_pages_->setCurrentWidget(rows_.empty() ? library_empty_ : library_list_);
}

void Shell::Rescan() {
    std::string previous_key;
    if (const auto* selected = SelectedRow()) previous_key = RowKey(*selected);
    rows_.clear();
    const auto dir = settings_.parent_path();
    const auto db = LoadSoftwareDatabase(dir, QCoreApplication::applicationDirPath().toStdString());
    const auto saves_root = global.saves_dir.empty() ? dir / "saves" : std::filesystem::path(global.saves_dir);
    for (auto& media : ScanLibraryDirectories(global.library_dirs)) {
        LibraryRow row;
        const auto* entry = db.Match(media);
        LaunchConfigOverrides overrides;
        std::string error;
        const bool configured = LoadTitleOverride(dir, media.fingerprint, overrides, error);
        row.has_overrides = configured;
        if (entry) {
            media.display_name = entry->title;
            row.region = entry->region;
        }
        // A /remote folder always boots the DevKit, matched or not.
        if (entry || configured || media.media_kind == MediaKind::Folder) {
            // Resolve as a launch would, so saves the game already wrote count.
            auto defaults = global;
            if (global.isolate_saves_per_title) defaults.saves_dir.clear();
            auto resolved = ResolveMediaLaunchConfig(defaults, media, entry, overrides);
            ApplyIsolatedSavePaths(resolved, saves_root, media.fingerprint, global.isolate_saves_per_title);
            row.preset = resolved.preset;
            row.readiness = AssessReadiness(resolved, entry);
        } else {
            row.readiness.level = Readiness::Unknown;
        }
        row.media = std::move(media);
        rows_.push_back(std::move(row));
    }
    for (auto& profile : ListCustomProfiles(dir)) {
        LibraryRow row;
        const auto resolved = ResolveLaunchConfig(global, HardwarePreset::FZ35S, {}, profile.overrides);
        row.preset = resolved.preset;
        row.readiness = AssessReadiness(resolved, nullptr);
        row.profile = std::move(profile);
        rows_.push_back(std::move(row));
    }
    PopulateLibrary(previous_key);
    UpdateEmptyLibrary();
    SyncActions();
}

void Shell::PopulateLibrary(const std::string& select_key) {
    std::string keep_key = select_key;
    if (keep_key.empty()) {
        if (const auto* selected = SelectedRow()) keep_key = RowKey(*selected);
    }
    const QString query = search_->text().trimmed();
    const int filter = system_filter_->currentIndex();

    table_->setSortingEnabled(false);
    table_->setRowCount(0);
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto& row = rows_[i];
        const QString system_name = row.preset ? PresetName(*row.preset) : "Unknown";
        if (filter == 1 && row.preset != HardwarePreset::FZ35S) continue;
        if (filter == 2 && row.preset != HardwarePreset::FZ21S) continue;
        if (filter == 3 && row.preset != HardwarePreset::DevKit16MB) continue;
        if (filter == 4 && row.preset != HardwarePreset::KonamiArcade) continue;
        if (filter == 5 && row.preset.has_value()) continue;

        const auto title = QString::fromStdString(row.profile ? row.profile->name : row.media.display_name);
        const QString region = QString::fromStdString(row.region);
        const QString kind = row.profile ? "Custom"
                           : row.media.media_kind == MediaKind::ArcadeZip ? "MAME ROM"
                           : row.media.media_kind == MediaKind::Folder ? "Folder" : "Disc";
        const QString filename = row.profile ? QString{} : QString::fromStdString(row.media.path.filename().string());
        if (!query.isEmpty() &&
            !title.contains(query, Qt::CaseInsensitive) &&
            !system_name.contains(query, Qt::CaseInsensitive) &&
            !region.contains(query, Qt::CaseInsensitive) &&
            !kind.contains(query, Qt::CaseInsensitive) &&
            !filename.contains(query, Qt::CaseInsensitive)) {
            continue;
        }

        const int index = table_->rowCount();
        table_->insertRow(index);
        const QStringList values{QString{}, title, system_name, region, kind, filename};
        for (int column = 0; column < values.size(); ++column) {
            auto* item = new SortItem(values[column]);
            item->setToolTip(column == kFileColumn && !row.profile ? QString::fromStdString(row.media.path.string()) : values[column]);
            item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(i));
            table_->setItem(index, column, item);
        }
        auto* status = table_->item(index, kStatusColumn);
        status->setIcon(ReadinessIcon(row.readiness.level, devicePixelRatioF()));
        status->setToolTip(ReadinessTooltip(row.readiness));
        // Most severe first when sorted ascending: Missing, Limited, Unknown, Ready.
        constexpr int rank[]{3, 1, 0, 2};
        status->setData(Qt::UserRole + 1, rank[static_cast<int>(row.readiness.level)]);
    }
    table_->setSortingEnabled(true);
    if (!keep_key.empty()) {
        for (int r = 0; r < table_->rowCount(); ++r) {
            const auto idx = table_->item(r, 0)->data(Qt::UserRole).toULongLong();
            if (RowKey(rows_.at(idx)) == keep_key) {
                table_->selectRow(r);
                break;
            }
        }
    }
}

void Shell::ChooseFolder() {
    const auto path = QFileDialog::getExistingDirectory(this, "Add Game Folder").toStdString();
    if (path.empty()) return;
    if (std::find(global.library_dirs.begin(), global.library_dirs.end(), path) == global.library_dirs.end()) {
        global.library_dirs.push_back(path);
        SaveGlobal(true);
    }
    Rescan();
}

void Shell::ChooseMedia() {
    const auto path = QFileDialog::getOpenFileName(this, "Open", {}, media_filter);
    if (path.isEmpty()) return;
    if (!stopped) {
        if (QMessageBox::question(this, "Open", "Stop emulation and open this file?") != QMessageBox::Yes) return;
        if (!CloseControlsIfOpen() || !dispatch(Action::Stop)) return;
    }
    OpenMedia(path.toStdString());
}

bool Shell::EnsureFirmwareReady(const std::optional<MediaFingerprint>& media,
                                const std::optional<CustomProfile>& profile) {
    const auto issue = FirmwareIssue(launch);
    if (issue.empty()) return true;

    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle("Missing Firmware");
    box.setText(QString::fromStdString(issue));
    auto* settings_btn = box.addButton("Settings…", QMessageBox::AcceptRole);
    auto* props_btn = box.addButton("Properties…", QMessageBox::ActionRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(settings_btn);
    box.exec();

    if (box.clickedButton() == props_btn) {
        ConfigureMachine(0);
        return false;
    }
    if (box.clickedButton() != settings_btn) {
        if (stopped) ClearSession();
        return false;
    }

    if (!EditGlobalSettings(this, global, kSettingsFirmware)) {
        if (stopped) ClearSession();
        return false;
    }
    SaveGlobal(true);
    Rescan();

    auto defaults = global;
    if (global.isolate_saves_per_title) defaults.saves_dir.clear();
    if (profile) {
        launch = ResolveLaunchConfig(defaults, profile->overrides.preset.value_or(launch.preset), {}, profile->overrides);
    } else if (media) {
        LaunchConfigOverrides overrides;
        std::string error;
        if (media->media_kind != MediaKind::Folder)
            LoadTitleOverride(settings_.parent_path(), title_id_, overrides, error);
        recommended_ = ResolveMediaLaunchConfig(defaults, *media, advisory_ ? &*advisory_ : nullptr);
        launch = ResolveMediaLaunchConfig(defaults, *media, advisory_ ? &*advisory_ : nullptr, overrides);
    }
    if (!FirmwareIssue(launch).empty()) {
        if (stopped) ClearSession();
        return false;
    }
    return true;
}

void Shell::OpenLibraryRow(bool properties) {
    const auto* selected = SelectedRow();
    if (!selected) return;
    const auto row = *selected;
    if (!row.profile) { OpenMedia(row.media.path, properties); return; }
    if (!CloseControlsIfOpen()) return;
    if (!LoadRowContext(row)) return;
    if (properties) {
        ConfigureMachine();
        return;
    }
    if (!EnsureFirmwareReady(std::nullopt, row.profile)) return;
    dispatch(Action::Boot);
}

void Shell::OpenRowControls() {
    const auto* selected = SelectedRow();
    if (!selected) return;
    const auto row = *selected;
    if (!CloseControlsIfOpen()) return;
    if (!LoadRowContext(row)) return;
    OpenControls(true);
}

void Shell::ResetLibraryRow() {
    const auto* selected = SelectedRow();
    if (!selected) return;
    const auto row = *selected;
    const auto prompt = row.profile ? "Delete this custom system?" : "Reset properties for this game?";
    if (QMessageBox::question(this, "m2emulator", prompt) != QMessageBox::Yes) return;
    std::string error;
    const auto dir = settings_.parent_path();
    const bool ok = row.profile ? DeleteCustomProfile(dir, row.profile->id, error)
                                : DeleteTitleOverride(dir, row.media.fingerprint, error);
    if (!row.profile) {
        const auto prefix = row.media.fingerprint + ":";
        if (std::erase_if(global.dismissed_media_prompts, [&](const std::string& key) { return key.starts_with(prefix); }))
            SaveGlobal(true);
    }
    Rescan();
    if (!ok) ShowError(error);
}

void Shell::OpenMedia(const std::filesystem::path& path, bool properties) {
    auto extension = QString::fromStdString(path.extension().string()).toLower();
    const bool disc = extension == ".iso" || extension == ".cue" || extension == ".toc" || extension == ".chd" ||
                      extension == ".image";
    if (!stopped) {
        if (!disc) { ShowError("Select a disc image to swap media."); return; }
        const auto previous = launch.disc_path;
        launch.disc_path = path.string();
        if (!dispatch(Action::Insert)) launch.disc_path = previous;
        return;
    }
    std::error_code ec;
    const bool folder = std::filesystem::is_directory(path, ec);
    if (!disc && !folder && extension != ".zip") { ShowError("Unsupported file format."); return; }
    const auto media = FingerprintMedia(path);
    if (!media.error.empty()) { ShowError(media.error); return; }
    if (!CloseControlsIfOpen()) return;
    active_profile_path.clear();
    generated_paths_.clear();
    custom_ = false;
    profile_name_.clear();
    profile_id_.clear();
    title_id_ = media.fingerprint;
    media_display_name_ = media.display_name;
    LaunchConfigOverrides overrides;
    std::string error;
    if (!folder) LoadTitleOverride(settings_.parent_path(), title_id_, overrides, error);
    SetAdvisory(media);
    auto defaults = global;
    if (global.isolate_saves_per_title) defaults.saves_dir.clear();
    launch = ResolveMediaLaunchConfig(defaults, media, advisory_ ? &*advisory_ : nullptr, overrides);

    if (properties) {
        ConfigureMachine(0);
        return;
    }
    if (!EnsureFirmwareReady(media, std::nullopt)) return;
    dispatch(Action::Boot);
}

void Shell::NewProfile() {
    if (!CloseControlsIfOpen()) return;
    active_profile_path.clear();
    generated_paths_.clear();
    advisory_.reset();
    custom_ = true;
    profile_name_ = "Custom System";
    profile_id_.clear();
    title_id_.clear();
    media_display_name_.clear();
    auto defaults = global;
    if (global.isolate_saves_per_title) defaults.saves_dir.clear();
    launch = ResolveLaunchConfig(defaults, HardwarePreset::DevKit16MB);
    ConfigureMachine(0);
}

void Shell::LoadProfileFile() {
    const auto file = QFileDialog::getOpenFileName(this, "Load Profile", {}, profile_filter);
    if (file.isEmpty()) return;
    LaunchConfigOverrides overrides;
    std::string error;
    if (!LoadProfile(file.toStdString(), overrides, error)) { ShowError(error); return; }
    if (!CloseControlsIfOpen()) return;
    active_profile_path = file.toStdString();
    generated_paths_.clear();
    custom_ = false;
    title_id_.clear();
    profile_name_.clear();
    profile_id_.clear();
    media_display_name_.clear();
    advisory_.reset();
    launch = ResolveLaunchConfig(global, HardwarePreset::FZ35S, {}, overrides);
    ConfigureMachine(0);
}

void Shell::SaveProfileFile() {
    QFileDialog dialog(this, "Save Profile", {}, profile_filter);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("m2profile.json");
    if (dialog.exec() != QDialog::Accepted) return;
    const auto path = dialog.selectedFiles().front();
    std::string error;
    if (SaveProfile(path.toStdString(), StoredOverrides(false), error)) {
        active_profile_path = path.toStdString();
        SyncActions();
        Toast("Profile saved");
    } else ShowError(error);
}

void Shell::GlobalSetup(int initial_tab) {
    const int previous_scale = global.scale;
    if (!EditGlobalSettings(this, global, initial_tab)) return;
    if (!stopped && global.scale != previous_scale) ResizeVideo(global.scale);
    SaveGlobal(true);
    if (stopped) Rescan();
}

void Shell::ConfigureMachine(int initial_tab) {
    const auto edit = EditMachine(this, launch, custom_ ? &profile_name_ : nullptr, global,
        advisory_ ? &*advisory_ : nullptr, recommended_, stopped, SavesRoot(), initial_tab);
    if (edit == MachineEdit::Cancel) {
        if (stopped) ClearSession();
        return;
    }
    if (edit == MachineEdit::Save) {
        if (SaveTitle()) {
            if (stopped) { ClearSession(); Rescan(); }
            Toast("Saved");
        }
        return;
    }
    if (edit == MachineEdit::Boot) {
        SaveTitle();
        if (!dispatch(Action::Boot) && stopped) Rescan();
    }
}

std::filesystem::path Shell::SavesRoot() const {
    return global.saves_dir.empty() ? settings_.parent_path() / "saves" : std::filesystem::path(global.saves_dir);
}

void Shell::CreateMedia(bool superdisk) {
    std::string path;
    const auto suggested = SavesRoot() / (superdisk ? "superdisks" : "hard_disks") / (superdisk ? "SuperDisk.img" : "Hard Disk.img");
    if (!CreateBlankMedia(this, nullptr, superdisk, suggested, path)) return;
    const auto file = std::filesystem::path(path);
    Toast("Created " + file.filename().string() + " in " + file.parent_path().string() + "; set it in Properties › Media");
}

void Shell::SaveGlobal(bool quiet) {
    std::string error;
    if (SaveSettings(settings_, global, error)) {
        if (!quiet) Toast("Settings saved");
    } else {
        ShowError(error);
    }
}

InputBindings Shell::InheritedInputBindings() const {
    auto base = global;
    if (input.open) base.input_bindings = input.shared_bindings;
    return ResolveInputBindings(base, advisory_ ? advisory_->recommended : LaunchConfigOverrides{});
}

void Shell::PreviewInput() {
    launch.profile_bindings = input.profile_bindings;
    launch.input_bindings = InheritedInputBindings();
    ApplyBindingOverrides(launch.input_bindings, launch.profile_bindings);
    if (dispatch) dispatch(Action::ApplyLive);
}

bool Shell::SaveInput(bool title_scope, bool title_bindings) {
    std::string error;
    auto updated = global;
    updated.input_bindings = input.shared_bindings;
    updated.controller_assignments = input.assignments;
    if (!title_scope) {
        updated.control_port_mode = launch.control_port_mode;
        updated.pad_count = launch.pad_count;
        updated.crosshair = launch.crosshair;
        updated.show_crosshair = launch.arcade_lightgun_crosshair;
    }
    if (updated != global) {
        if (!SaveSettings(settings_, updated, error)) { ShowError(error); return false; }
        global = std::move(updated);
    }
    PreviewInput();
    if (!title_scope && !title_bindings) return true;

    bool ok = true;
    if (active_profile_path.empty()) {
        ok = SaveTitle();
    } else {
        LaunchConfigOverrides saved;
        ok = LoadProfile(active_profile_path, saved, error);
        if (ok) {
            saved.input_bindings.reset();
            saved.binding_overrides = launch.profile_bindings;
            if (title_scope) {
                saved.crosshair = launch.crosshair;
                saved.control_port_mode = launch.control_port_mode;
                saved.pad_count = launch.pad_count;
                saved.arcade_lightgun_crosshair = launch.arcade_lightgun_crosshair;
            }
            ok = SaveProfile(active_profile_path, saved, error);
        }
        if (!ok) ShowError(error);
    }
    return ok;
}

void Shell::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls() && event->mimeData()->urls().front().isLocalFile())
        event->acceptProposedAction();
}

void Shell::dropEvent(QDropEvent* event) {
    if (!event->mimeData()->hasUrls()) return;
    const auto path = event->mimeData()->urls().front().toLocalFile();
    if (path.isEmpty()) return;
    event->acceptProposedAction();
    OpenMedia(path.toStdString());
}

void Shell::MachineStopped() {
    if (controls_ && controls_->isVisible()) controls_->close();
    stopped = paused = true;
    uncapped = false;
    video->SetRelativeMouse(false);
    pages_->setCurrentWidget(library_);
    setWindowTitle("m2emulator");
    ClearSession();
    Rescan();
    SyncActions();
}

void Shell::SetAdvisory(const MediaFingerprint& media, bool restore_bindings) {
    if (title_id_.empty()) title_id_ = media.fingerprint;
    if (media_display_name_.empty()) media_display_name_ = media.display_name;
    const auto db = LoadSoftwareDatabase(settings_.parent_path(), QCoreApplication::applicationDirPath().toStdString());
    const auto* entry = db.Match(media);
    advisory_ = entry ? std::optional<SoftwareEntry>(*entry) : std::nullopt;
    hard_disk_key_ = HardDiskKey(media);
    media_prompted_ = false;
    auto defaults = global;
    if (global.isolate_saves_per_title) defaults.saves_dir.clear();
    recommended_ = ResolveMediaLaunchConfig(defaults, media, entry);
    if (restore_bindings && active_profile_path.empty()) {
        LaunchConfigOverrides saved;
        std::string error;
        if (LoadTitleOverride(settings_.parent_path(), title_id_, saved, error)) {
            const auto controls = ResolveLaunchConfig(defaults, launch.preset,
                entry ? entry->recommended : LaunchConfigOverrides{}, saved);
            launch.input_bindings = controls.input_bindings;
            launch.profile_bindings = controls.profile_bindings;
        }
    }
}

LaunchConfigOverrides Shell::StoredOverrides(bool sparse) const {
    auto copy = launch;
    for (auto* field : {&copy.nvram_path, &copy.storage_card_path, &copy.sram_path,
                        &copy.eeprom_path, &copy.timekeeper_path, &copy.hard_disk_path}) {
        if (std::find(generated_paths_.begin(), generated_paths_.end(), *field) != generated_paths_.end())
            field->clear();
    }
    const bool title_override = sparse && !custom_ && active_profile_path.empty() && !title_id_.empty();
    auto stored = title_override ? DiffOverrides(recommended_, copy) : AsOverrides(copy);
    stored.input_bindings.reset();
    return stored;
}

bool Shell::SaveTitle() {
    std::string error;
    bool saved = true;
    const auto dir = settings_.parent_path();
    if (custom_) saved = SaveCustomProfile(dir, profile_name_, StoredOverrides(), error);
    else if (!active_profile_path.empty()) saved = SaveProfile(active_profile_path, StoredOverrides(), error);
    else if (!title_id_.empty()) {
        const auto stored = StoredOverrides();
        if (stored == LaunchConfigOverrides{}) {
            DeleteTitleOverride(dir, title_id_, error);
            error.clear();
        } else {
            saved = SaveTitleOverride(dir, title_id_, stored, error);
        }
    }
    if (saved && custom_) {
        const auto id = CustomProfileId(profile_name_);
        if (!profile_id_.empty() && profile_id_ != id)
            saved = DeleteCustomProfile(dir, profile_id_, error);
        if (saved) profile_id_ = id;
    }
    if (!saved) ShowError(error);
    return saved;
}

bool Shell::OfferMissingMedia() {
    if (!advisory_ || media_prompted_) return true;
    media_prompted_ = true;
    std::vector<std::string> wanted;
    if (!advisory_->required_media.empty()) wanted.push_back(advisory_->required_media);
    for (const auto& media : advisory_->uses_media)
        if (std::find(wanted.begin(), wanted.end(), media) == wanted.end()) wanted.push_back(media);
    const bool shared_slot = launch.preset != HardwarePreset::KonamiArcade;
    for (const auto& media : wanted) {
        const bool superdisk = media == "superdisk";
        if (!superdisk && media != "hard_disk") continue;  // Storage cards are made with the saves.
        if (!(superdisk ? launch.superdisk_path : launch.hard_disk_path).empty()) continue;
        // The IDE HDD and SuperDisk share one slot; never displace the user's choice.
        if (shared_slot && !(superdisk ? launch.hard_disk_path : launch.superdisk_path).empty()) continue;
        const auto key = title_id_ + ":" + media;
        auto& dismissed = global.dismissed_media_prompts;
        if (std::find(dismissed.begin(), dismissed.end(), key) != dismissed.end()) continue;

        const auto path = frontend::DefaultMediaImagePath(SavesRoot(), hard_disk_key_, media);
        std::error_code ec;
        const bool exists = std::filesystem::exists(path, ec);
        const QString kind = superdisk ? "SuperDisk" : "IDE hard disk";
        QMessageBox box(QMessageBox::Question, "m2emulator",
            QString("This software is known to need %1 %2 image to function properly. %3")
                .arg(superdisk ? "a" : "an", kind,
                     exists ? "Would you like to use the one in your saves folder?" : "Would you like to create one now?"),
            QMessageBox::NoButton, this);
        box.setInformativeText(QString("%1 %2. You can change it later in Properties › Media.")
            .arg(exists ? "Image:" : superdisk ? "A blank 1.44 MB disk will be saved as" : "A blank 64 MiB disk will be saved as",
                 QString::fromStdString(path.string())));
        auto* yes = box.addButton(exists ? "Use It" : "Create", QMessageBox::AcceptRole);
        auto* no = box.addButton("Not Now", QMessageBox::RejectRole);
        auto* never = box.addButton("Don't Show Again", QMessageBox::DestructiveRole);
        box.setDefaultButton(yes);
        box.setEscapeButton(no);
        box.exec();
        if (box.clickedButton() == never) {
            dismissed.push_back(key);
            SaveGlobal(true);
        } else if (box.clickedButton() == yes) {
            std::string error;
            if (!frontend::ProvideMediaImage(launch, SavesRoot(), hard_disk_key_, media, error)) {
                ShowError(error);
                return false;
            }
            if (!exists) Toast("Created " + path.filename().string() + " in " + path.parent_path().string());
        }
    }
    return true;
}

bool Shell::PrepareBoot() {
    if (custom_ && profile_name_.empty()) { ShowError("Custom system name is required."); return false; }
    if (!OfferMissingMedia()) return false;
    if (custom_) title_id_ = CustomProfileId(profile_name_);
    pending_overrides_ = StoredOverrides();
    const auto root = global.saves_dir.empty() ? settings_.parent_path() / "saves" : std::filesystem::path(global.saves_dir);
    constexpr std::array fields{&LaunchConfig::nvram_path, &LaunchConfig::storage_card_path,
                               &LaunchConfig::sram_path, &LaunchConfig::eeprom_path, &LaunchConfig::timekeeper_path,
                               &LaunchConfig::hard_disk_path};
    for (auto field : fields) {
        auto& path = launch.*field;
        if (std::find(generated_paths_.begin(), generated_paths_.end(), path) != generated_paths_.end()) path.clear();
    }
    generated_paths_.clear();
    const auto before = launch;
    ApplyIsolatedSavePaths(launch, root, title_id_, global.isolate_saves_per_title);
    for (auto field : fields) {
        if ((before.*field).empty() && !(launch.*field).empty()) generated_paths_.push_back(launch.*field);
    }
    for (auto field : fields) {
        const auto parent = std::filesystem::path(launch.*field).parent_path();
        if (parent.empty()) continue;
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec) { ShowError(ec.message()); return false; }
    }
    return true;
}

void Shell::MachineBooted() {
    std::string error;
    const auto dir = settings_.parent_path();
    bool saved = true;
    if (custom_) saved = SaveCustomProfile(dir, profile_name_, pending_overrides_, error);
    else if (!active_profile_path.empty()) saved = true;
    else if (!title_id_.empty()) {
        if (pending_overrides_ == LaunchConfigOverrides{}) {
            DeleteTitleOverride(dir, title_id_, error);
            error.clear();
        } else {
            saved = SaveTitleOverride(dir, title_id_, pending_overrides_, error);
        }
    }
    if (saved && custom_) {
        const auto id = CustomProfileId(profile_name_);
        if (!profile_id_.empty() && profile_id_ != id) DeleteCustomProfile(dir, profile_id_, error);
        profile_id_ = id;
    }
    stopped = paused = false;
    pages_->setCurrentWidget(video);
    video->setFocus();
    SyncActions();
    if (!error.empty()) ShowError(error);
}

}
