#include "shell.h"
#include "controls_dialog.h"
#include "imgui_panel.h"

#include <QAction>
#include <QActionGroup>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QStyle>
#include <QToolBar>
#include <QUrl>
#include <QCoreApplication>
#include <QDialog>
#include <QFileDialog>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QShortcut>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace m2::qt {
using namespace frontend;
namespace {
const QString media_filter = "M2 media (*.iso *.cue *.toc *.chd *.zip);;All files (*)";
const QString disc_filter = "Disc images (*.iso *.cue *.toc *.chd);;All files (*)";

// Empty when the resolved configuration can boot; otherwise a short reason.
std::string FirmwareIssue(const LaunchConfig& config) {
    if (config.boot_rom.empty()) return std::string("No ") + PresetName(config.preset) + " boot ROM configured";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(config.boot_rom, ec)) return "Boot ROM not found: " + config.boot_rom;
    return {};
}
const QString profile_filter = "M2 profiles (*.m2profile.json);;JSON files (*.json)";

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
    setWindowTitle("m2emu");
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
    AddAction(file, "Add Game Folder…", [this] { ChooseFolder(); });
    AddAction(file, "Refresh Game List", [this] { Rescan(); });
    file->addSeparator();
    AddAction(file, "New Custom System…", [this] { NewProfile(); });
    file->addSeparator();
    auto* settings = AddAction(file, "Settings…", [this] { GlobalSetup(); });
    settings->setShortcut(QKeySequence::Preferences);
    settings->setMenuRole(QAction::PreferencesRole);
    file->addSeparator();
    auto* quit = AddAction(file, "Quit", [this] { confirm_close_ = true; close(); confirm_close_ = false; });
    quit->setShortcut(QKeySequence::Quit);
    quit->setMenuRole(QAction::QuitRole);

    auto* emulation = menuBar()->addMenu("&Emulation");
    play_action_ = AddAction(emulation, "Play", [this] { Play(); });
    pause_action_ = AddAction(emulation, "Pause\tF1", [this] { paused = !paused; SyncActions(); });
    running_actions_.push_back(pause_action_);
    running_actions_.push_back(AddAction(emulation, "Stop", [this] { dispatch(Action::Stop); }));
    emulation->addSeparator();
    running_actions_.push_back(AddAction(emulation, "Hard Reset\tF5", [this] { dispatch(Action::HardReset); }));
    running_actions_.push_back(AddAction(emulation, "Soft Reset\tF6", [this] { dispatch(Action::SoftReset); }));
    emulation->addSeparator();
    uncapped_action_ = AddAction(emulation, "Unlimited Speed\tTab", [this] { uncapped = !uncapped; SyncActions(); });
    uncapped_action_->setCheckable(true);
    emulation->addSeparator();
    game_config_action_ = AddAction(emulation, "Game Configuration…", [this] { GameConfig(); });

    auto* media = menuBar()->addMenu("&Media");
    running_actions_.push_back(AddAction(media, "Swap Disc…", [this] { SwapDisc(); }));
    running_actions_.push_back(AddAction(media, "Eject Disc\tF7", [this] { dispatch(Action::Eject); }));
    running_actions_.push_back(AddAction(media, "Reinsert Disc\tF8", [this] { dispatch(Action::Reinsert); }));
    media->addSeparator();
    AddAction(media, "Create Blank IDE HDD…", [this] { CreateMedia(false); });
    AddAction(media, "Create Blank SuperDisk…", [this] { CreateMedia(true); });

    auto* controls = menuBar()->addMenu("&Controls");
    auto* configure_controls = AddAction(controls, "Configure Controllers…", [this] { OpenControls(); });
    configure_controls->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    addAction(configure_controls);
    controls->addSeparator();
    // Quick picks edit the same live values as Controllers → Peripherals.
    auto* port_group = new QActionGroup(this);
    std::vector<std::pair<QAction*, std::pair<ControlPortMode, int>>> port_actions;
    auto* pads = controls->addMenu("Control Pads");
    for (int n = 1; n <= 8; ++n) {
        auto* action = AddAction(pads, n == 1 ? QString("1 Pad") : QString("%1 Pads").arg(n), [this, n] {
            launch.control_port_mode = ControlPortMode::Pads;
            launch.pad_count = n;
            dispatch(Action::ApplyLive);
        });
        action->setCheckable(true);
        port_group->addAction(action);
        port_actions.push_back({action, {ControlPortMode::Pads, n}});
    }
    const QStringList modes{"Mouse", "Flightstick", "Lightgun"};
    for (int n = 0; n < modes.size(); ++n) {
        const auto mode = static_cast<ControlPortMode>(n + 1);
        auto* action = AddAction(controls, modes[n], [this, mode] {
            launch.control_port_mode = mode;
            dispatch(Action::ApplyLive);
        });
        action->setCheckable(true);
        port_group->addAction(action);
        port_actions.push_back({action, {mode, 0}});
    }
    controls->addSeparator();
    auto* crosshair = AddAction(controls, "Lightgun Crosshair", [this] {
        launch.arcade_lightgun_crosshair = !launch.arcade_lightgun_crosshair;
        dispatch(Action::ApplyLive);
    });
    crosshair->setCheckable(true);
    connect(controls, &QMenu::aboutToShow, this, [this, crosshair, port_actions] {
        crosshair->setChecked(launch.arcade_lightgun_crosshair);
        for (const auto& [action, port] : port_actions)
            action->setChecked(launch.control_port_mode == port.first &&
                               (port.first != ControlPortMode::Pads || launch.pad_count == port.second));
    });

    auto* view = menuBar()->addMenu("&View");
    auto* scale = view->addMenu("Window Scale");
    for (int n = 1; n <= 4; ++n) {
        auto* entry = AddAction(scale, QString("%1×").arg(n), [this, n] { ResizeVideo(n); SaveGlobal(); });
        entry->setCheckable(true);
        connect(scale, &QMenu::aboutToShow, this, [this, n, entry] { entry->setChecked(global.scale == n); });
    }
    auto* integer = AddAction(view, "Integer Scaling", [this] { global.integer_scale = !global.integer_scale; SaveGlobal(); });
    integer->setCheckable(true);
    auto* aspect = AddAction(view, "Preserve Aspect Ratio", [this] { global.keep_aspect = !global.keep_aspect; SaveGlobal(); });
    aspect->setCheckable(true);
    connect(view, &QMenu::aboutToShow, this, [this, integer, aspect] {
        integer->setChecked(global.integer_scale);
        aspect->setChecked(global.keep_aspect);
    });
    view->addSeparator();
    AddAction(view, "Fullscreen\tF11", [this] { ToggleFullscreen(); });
    AddAction(view, "Show Menu && Toolbar\tF9", [this] { ToggleMenu(); });
    view->addSeparator();
    running_actions_.push_back(AddAction(view, "Save Screenshot\tF12", [this] {
        if (!stopped && video->shortcut) {
            QKeyEvent event(QEvent::KeyPress, Qt::Key_F12, Qt::NoModifier);
            video->shortcut(event);
        }
    }));

    auto* debug = menuBar()->addMenu("&Debug");
    AddAction(debug, "DevKit Console\tF10", [this] { ToggleConsole(); });
    step_action_ = AddAction(debug, "Step One Frame\tF2", [this] { dispatch(Action::Step); });
    debug->addSeparator();
    AddAction(debug, "Load Profile File…", [this] { LoadProfileFile(); });
    AddAction(debug, "Save Profile File As…", [this] { SaveProfileFile(); });

    auto* help = menuBar()->addMenu("&Help");
    AddAction(help, "Keyboard Shortcuts", [this] { ShowShortcuts(); });
    auto* about = AddAction(help, "About m2emu", [this] { ShowAbout(); });
    about->setMenuRole(QAction::AboutRole);

    // These also work when the library has focus or the menu bar is hidden.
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
}

void Shell::BuildToolBar() {
    toolbar_ = addToolBar("Toolbar");
    toolbar_->setObjectName("MainToolBar");
    toolbar_->setMovable(false);
    toolbar_->setFloatable(false);
    toolbar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar_->setContextMenuPolicy(Qt::PreventContextMenu);
    // Freedesktop names resolve to native symbols (SF Symbols on macOS, Fluent on
    // Windows, the icon theme on Linux) with Qt 6.7+, else the QStyle fallback.
    const auto icon = [this](const char* name, QStyle::StandardPixmap fallback) {
        return QIcon::fromTheme(name, style()->standardIcon(fallback));
    };
    const auto tool = [this](const QIcon& icon, const QString& label, const QString& tip, std::function<void()> invoke) {
        auto* action = toolbar_->addAction(icon, label);
        action->setToolTip(tip);
        connect(action, &QAction::triggered, this, std::move(invoke));
        return action;
    };
    tool(icon("folder-open", QStyle::SP_DialogOpenButton), "Open", "Open a disc image, MAME ROM set or folder", [this] { ChooseMedia(); });
    toolbar_->addSeparator();
    // Mirror the menu actions so enablement and labels stay in sync.
    play_action_->setIcon(icon("media-playback-start", QStyle::SP_MediaPlay));
    play_action_->setToolTip("Play the selected title, or resume");
    toolbar_->addAction(play_action_);
    pause_action_->setIcon(icon("media-playback-pause", QStyle::SP_MediaPause));
    toolbar_->addAction(pause_action_);
    running_actions_.push_back(tool(icon("media-playback-stop", QStyle::SP_MediaStop), "Stop", "Stop emulation and return to the game list",
        [this] { dispatch(Action::Stop); }));
    running_actions_.push_back(tool(icon("view-refresh", QStyle::SP_BrowserReload), "Reset", "Hard reset (F5)",
        [this] { dispatch(Action::HardReset); }));
    toolbar_->addSeparator();
    tool(icon("view-fullscreen", QStyle::SP_TitleBarMaxButton), "Fullscreen", "Toggle fullscreen (F11)", [this] { ToggleFullscreen(); });
    toolbar_->addSeparator();
    game_config_action_->setIcon(icon("document-properties", QStyle::SP_FileDialogDetailedView));
    game_config_action_->setIconText("Game Config");
    game_config_action_->setToolTip("Hardware, media and save configuration for this title");
    toolbar_->addAction(game_config_action_);
    tool(icon("input-gaming", QStyle::SP_ComputerIcon), "Controllers", "Bindings, controller assignment and Control Port devices",
        [this] { OpenControls(); });
    tool(icon("preferences-system", QStyle::SP_FileDialogInfoView), "Settings", "Firmware, game folders, saves and display",
        [this] { GlobalSetup(); });
}

void Shell::SyncActions() {
    for (auto* action : running_actions_) action->setEnabled(!stopped);
    pause_action_->setText(paused && !stopped ? "Resume\tF1" : "Pause\tF1");
    pause_action_->setIconText(paused && !stopped ? "Resume" : "Pause");
    step_action_->setEnabled(paused && !stopped);
    uncapped_action_->setChecked(uncapped);
    if (play_action_) {
        const bool selected = table_ && !table_->selectedItems().empty();
        play_action_->setEnabled(stopped ? selected : paused);
        game_config_action_->setEnabled(!stopped || selected);
    }
}

void Shell::ResizeVideo(int scale) {
    global.scale = scale;
    const int toolbar = toolbar_ && toolbar_->isVisible() ? toolbar_->sizeHint().height() : 0;
    resize(640 * scale, 480 * scale + menuBar()->sizeHint().height() + toolbar + statusBar()->sizeHint().height());
}

void Shell::ToggleMenu() {
    const bool show = menuBar()->isHidden();
    menuBar()->setVisible(show);
    toolbar_->setVisible(show);
}

void Shell::ToggleFullscreen() {
    if (isFullScreen()) {
        showNormal();
        if (global.auto_hide_menu_in_fullscreen) { menuBar()->show(); toolbar_->show(); }
    } else {
        if (global.auto_hide_menu_in_fullscreen) { menuBar()->hide(); toolbar_->hide(); }
        showFullScreen();
    }
}

const Shell::LibraryRow* Shell::SelectedRow() const {
    const auto* selected = table_->currentItem();
    if (!selected || table_->selectedItems().empty()) return nullptr;
    return &rows_.at(selected->data(Qt::UserRole).toULongLong());
}

void Shell::Play() {
    if (!stopped) {
        if (paused) { paused = false; SyncActions(); }
        return;
    }
    OpenLibraryRow(false);
}

void Shell::GameConfig() {
    if (stopped) OpenLibraryRow(true);
    else ConfigureMachine();
}

void Shell::SwapDisc() {
    const auto path = QFileDialog::getOpenFileName(this, "Swap Disc", {}, disc_filter);
    if (!path.isEmpty()) OpenMedia(path.toStdString());
}

void Shell::ShowShortcuts() {
    QMessageBox box(this);
    box.setWindowTitle("Keyboard Shortcuts");
    box.setTextFormat(Qt::RichText);
    box.setText(
        "<table cellspacing='4'>"
        "<tr><td><b>F1</b></td><td>Pause / resume</td></tr>"
        "<tr><td><b>F2</b></td><td>Step one frame while paused</td></tr>"
        "<tr><td><b>F5</b> / <b>F6</b></td><td>Hard / soft reset</td></tr>"
        "<tr><td><b>F7</b> / <b>F8</b></td><td>Eject / reinsert disc</td></tr>"
        "<tr><td><b>Tab</b></td><td>Unlimited speed</td></tr>"
        "<tr><td><b>F9</b></td><td>Show or hide menu and toolbar</td></tr>"
        "<tr><td><b>F10</b></td><td>DevKit console</td></tr>"
        "<tr><td><b>F11</b>, <b>Alt+Enter</b></td><td>Fullscreen</td></tr>"
        "<tr><td><b>Esc</b></td><td>Leave fullscreen</td></tr>"
        "<tr><td><b>F12</b></td><td>Save screenshot</td></tr>"
        "<tr><td><b>Ctrl+I</b></td><td>Configure controllers</td></tr>"
        "</table>"
        "<p>Emulation shortcuts apply while the game view has focus.</p>");
    box.exec();
}

void Shell::ShowAbout() {
    QMessageBox::about(this, "About m2emu",
        QString("<b>m2emu</b> %1<p>Experimental emulator for 3DO M2 / M2X hardware: "
                "FZ-35S, FZ-21S, DevKit and Konami M2.</p><p>GPL-2.0-or-later</p>")
            .arg(QCoreApplication::applicationVersion()));
}

void Shell::closeEvent(QCloseEvent* event) {
    // Programmatic quits (QCoreApplication::quit, --max-frames) close without asking.
    const bool user = event->spontaneous() || confirm_close_;
    if (user && !stopped && QMessageBox::question(this, "Quit m2emu", "A title is running. Stop it and quit?") != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    event->accept();
}

void Shell::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && isFullScreen()) { ToggleFullscreen(); return; }
    QMainWindow::keyPressEvent(event);
}

void Shell::OpenControls() {
    if (!controls_) {
        controls_ = new ControlsDialog(this, input, launch, {
            [this](bool title_scope, bool title_bindings) { return SaveInput(title_scope, title_bindings); },
            [this] { return InheritedInputBindings(); },
            [this] { PreviewInput(); }});
        connect(controls_, &QDialog::finished, this, [this] { input.CancelCapture(); input.open = false; });
    }
    if (!input.open) {
        input.shared_bindings = global.input_bindings;
        input.profile_bindings = launch.profile_bindings;
        input.assignments = global.controller_assignments;
        input.open = true;
        const bool has_profile = !active_profile_path.empty() || custom_ || !title_id_.empty();
        if (has_profile) {
            const auto name = !active_profile_path.empty() ? active_profile_path.filename().string()
                : custom_ && !profile_name_.empty() ? profile_name_ : advisory_ ? advisory_->title : "Current title";
            controls_->Reload(QString::fromStdString(name));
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
    statusBar()->showMessage(QString::fromStdString(text), 5000);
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
    search_->setPlaceholderText("Search games");
    search_->setClearButtonEnabled(true);
    bar->addWidget(search_, 1);
    const auto button = [this](QHBoxLayout* row, const QString& label, std::function<void()> invoke) {
        auto* push = new QPushButton(label);
        row->addWidget(push);
        connect(push, &QPushButton::clicked, this, std::move(invoke));
        return push;
    };
    button(bar, "Add Game Folder…", [this] { ChooseFolder(); });
    button(bar, "Refresh", [this] { Rescan(); });
    table_ = new QTableWidget(0, 5);
    table_->setHorizontalHeaderLabels({"Title", "System", "Region", "Type", "Location"});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setShowGrid(false);
    table_->setAlternatingRowColors(true);
    table_->sortByColumn(0, Qt::AscendingOrder);
    table_->setColumnWidth(0, 320);
    table_->setColumnWidth(1, 110);
    table_->setColumnWidth(2, 70);
    table_->setColumnWidth(3, 90);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(table_);
    auto* hint = new QLabel("Double-click a title to play it. Right-click for its game configuration.");
    hint->setEnabled(false);
    layout->addWidget(hint);
    connect(search_, &QLineEdit::textChanged, this, &Shell::PopulateLibrary);
    connect(table_, &QTableWidget::cellActivated, this, [this] { OpenLibraryRow(false); });
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] { SyncActions(); });
    connect(table_, &QTableWidget::customContextMenuRequested, this, [this](QPoint point) {
        const int row = table_->rowAt(point.y());
        if (row < 0) return;
        table_->selectRow(row);
        const auto* selected = SelectedRow();
        if (!selected) return;
        QMenu menu(this);
        AddAction(&menu, "Play", [this] { OpenLibraryRow(false); });
        AddAction(&menu, "Game Configuration…", [this] { OpenLibraryRow(true); });
        if (!selected->profile) {
            const auto folder = QString::fromStdString(selected->media.path.parent_path().string());
            AddAction(&menu, "Open Containing Folder", [folder] { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); });
        }
        menu.addSeparator();
        AddAction(&menu, selected->profile ? "Delete Custom System…" : "Reset Game Configuration…", [this] { ResetLibraryRow(); });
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

    auto* heading = new QLabel("No titles yet");
    auto font = heading->font();
    font.setPointSizeF(font.pointSizeF() * 1.6);
    font.setBold(true);
    heading->setFont(font);
    column->addWidget(heading, 0, Qt::AlignHCenter);
    auto* body = new QLabel("Add a folder that contains disc images (ISO, BIN/CUE, CHD, TOC) or MAME ROM sets,\n"
                            "or open a single file. Set up firmware before your first boot.");
    body->setAlignment(Qt::AlignHCenter);
    column->addWidget(body);
    column->addSpacing(12);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    const auto add = [&](const QString& label, std::function<void()> invoke, bool primary = false) {
        auto* push = new QPushButton(label);
        push->setDefault(primary);
        push->setMinimumWidth(150);
        buttons->addWidget(push);
        connect(push, &QPushButton::clicked, this, std::move(invoke));
    };
    add("Add Game Folder…", [this] { ChooseFolder(); }, true);
    add("Open File…", [this] { ChooseMedia(); });
    add("Set Up Firmware…", [this] { GlobalSetup(); });
    buttons->addStretch();
    column->addLayout(buttons);
    column->addSpacing(16);

    firmware_status_ = new QLabel;
    firmware_status_->setTextFormat(Qt::RichText);
    column->addWidget(firmware_status_, 0, Qt::AlignHCenter);
    return page;
}

void Shell::UpdateEmptyLibrary() {
    const auto status = [](const std::string& path, bool folder) {
        std::error_code ec;
        if (path.empty()) return QString("<span style='color:gray'>not set</span>");
        const bool ok = folder ? std::filesystem::is_directory(path, ec) : std::filesystem::is_regular_file(path, ec);
        return ok ? QString("✓ set") : QString("<span style='color:#c0392b'>⚠ missing</span>");
    };
    firmware_status_->setText(QString(
        "<table cellspacing='3'><tr><td colspan='2'><b>Firmware</b></td></tr>"
        "<tr><td>FZ-35S boot ROM</td><td>%1</td></tr>"
        "<tr><td>FZ-21S boot ROM</td><td>%2</td></tr>"
        "<tr><td>DevKit ROM</td><td>%3</td></tr>"
        "<tr><td>Konami ROMs folder</td><td>%4</td></tr></table>")
        .arg(status(global.fz35s_rom, false), status(global.fz21s_rom, false),
             status(global.devkit_rom, false), status(global.konami_roms_dir, true)));
    library_pages_->setCurrentWidget(rows_.empty() ? library_empty_ : library_list_);
}

void Shell::Rescan() {
    rows_.clear();
    const auto dir = settings_.parent_path();
    const auto db = LoadSoftwareDatabase(dir, QCoreApplication::applicationDirPath().toStdString());
    for (auto& media : ScanLibraryDirectories(global.library_dirs)) {
        LibraryRow row;
        const auto* entry = db.Match(media);
        LaunchConfigOverrides overrides;
        std::string error;
        const bool configured = LoadTitleOverride(dir, media.fingerprint, overrides, error);
        if (entry) {
            media.display_name = entry->title;
            row.region = entry->region;
        }
        if (entry || configured) {
            const auto resolved = ResolveMediaLaunchConfig(global, media, entry, overrides);
            row.preset = resolved.preset;
            row.firmware_issue = FirmwareIssue(resolved);
        }
        row.media = std::move(media);
        rows_.push_back(std::move(row));
    }
    for (auto& profile : ListCustomProfiles(dir)) {
        LibraryRow row;
        const auto resolved = ResolveLaunchConfig(global, HardwarePreset::FZ35S, {}, profile.overrides);
        row.preset = resolved.preset;
        row.firmware_issue = FirmwareIssue(resolved);
        row.profile = std::move(profile);
        rows_.push_back(std::move(row));
    }
    PopulateLibrary();
    UpdateEmptyLibrary();
    SyncActions();
}

void Shell::PopulateLibrary() {
    table_->setSortingEnabled(false);
    table_->setRowCount(0);
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto& row = rows_[i];
        const auto title = QString::fromStdString(row.profile ? row.profile->name : row.media.display_name);
        if (!title.contains(search_->text(), Qt::CaseInsensitive)) continue;
        const int index = table_->rowCount();
        table_->insertRow(index);
        const QString kind = row.profile ? "Custom" : row.media.media_kind == MediaKind::ArcadeZip ? "MAME ROM"
                           : row.media.media_kind == MediaKind::Folder ? "Folder" : "Disc";
        const QStringList values{title, row.preset ? PresetName(*row.preset) : "Unknown",
            QString::fromStdString(row.region), kind,
            row.profile ? QString{} : QString::fromStdString(row.media.path.string())};
        for (int column = 0; column < values.size(); ++column) {
            auto* item = new QTableWidgetItem(values[column]);
            item->setToolTip(values[column]);
            item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(i));
            table_->setItem(index, column, item);
        }
        if (!row.preset)
            table_->item(index, 1)->setToolTip("Not recognised. Choose the hardware the first time you play it.");
        if (!row.firmware_issue.empty()) {
            auto* item = table_->item(index, 0);
            item->setIcon(QIcon::fromTheme("dialog-warning", style()->standardIcon(QStyle::SP_MessageBoxWarning)));
            item->setToolTip(QString::fromStdString(row.firmware_issue) + ". Set firmware in Settings.");
        }
    }
    table_->setSortingEnabled(true);
}

void Shell::ChooseFolder() {
    const auto path = QFileDialog::getExistingDirectory(this, "Add Library Folder").toStdString();
    if (path.empty()) return;
    if (std::find(global.library_dirs.begin(), global.library_dirs.end(), path) == global.library_dirs.end()) {
        global.library_dirs.push_back(path);
        SaveGlobal();
    }
    Rescan();
}

void Shell::ChooseMedia() {
    const auto path = QFileDialog::getOpenFileName(this, "Open", {}, media_filter);
    if (path.isEmpty()) return;
    if (!stopped) {
        if (QMessageBox::question(this, "Open", "Stop the running title and open this file?") != QMessageBox::Yes) return;
        if (!dispatch(Action::Stop)) return;
    }
    OpenMedia(path.toStdString());
}

void Shell::OpenLibraryRow(bool properties) {
    const auto* selected = SelectedRow();
    if (!selected) return;
    const auto row = *selected;
    if (!row.profile) { OpenMedia(row.media.path, properties); return; }
    if (controls_) controls_->close();
    active_profile_path.clear();
    advisory_.reset();
    custom_ = true;
    profile_name_ = row.profile->name;
    profile_id_ = title_id_ = row.profile->id;
    auto defaults = global;
    if (global.isolate_saves_per_title) defaults.saves_dir.clear();
    launch = ResolveLaunchConfig(defaults, *row.preset, {}, row.profile->overrides);
    if (properties || !dispatch(Action::Boot)) ConfigureMachine();
}

void Shell::ResetLibraryRow() {
    const auto* selected = SelectedRow();
    if (!selected) return;
    const auto row = *selected;
    const auto prompt = row.profile ? "Delete this custom system?" : "Reset this title’s game configuration to the defaults?";
    if (QMessageBox::question(this, "Game List", prompt) != QMessageBox::Yes) return;
    std::string error;
    const auto dir = settings_.parent_path();
    const bool ok = row.profile ? DeleteCustomProfile(dir, row.profile->id, error)
                                : DeleteTitleOverride(dir, row.media.fingerprint, error);
    Rescan();
    if (!ok) Toast(error);
}

void Shell::OpenMedia(const std::filesystem::path& path, bool properties) {
    auto extension = QString::fromStdString(path.extension().string()).toLower();
    const bool disc = extension == ".iso" || extension == ".cue" || extension == ".toc" || extension == ".chd";
    if (!stopped) {
        if (!disc) { Toast("Choose a disc image to swap media."); return; }
        const auto previous = launch.disc_path;
        launch.disc_path = path.string();
        if (!dispatch(Action::Insert)) launch.disc_path = previous;
        return;
    }
    std::error_code ec;
    const bool folder = std::filesystem::is_directory(path, ec);
    if (!disc && !folder && extension != ".zip") { Toast("Choose a disc image, MAME ROM, or folder."); return; }
    const auto media = FingerprintMedia(path);
    if (!media.error.empty()) { Toast(media.error); return; }
    if (controls_) controls_->close();
    active_profile_path.clear();
    custom_ = false;
    profile_name_.clear();
    profile_id_.clear();
    title_id_ = media.fingerprint;
    LaunchConfigOverrides overrides;
    std::string error;
    const bool configured = !folder && LoadTitleOverride(settings_.parent_path(), title_id_, overrides, error);
    SetAdvisory(media);
    auto defaults = global;
    if (global.isolate_saves_per_title) defaults.saves_dir.clear();
    launch = ResolveMediaLaunchConfig(defaults, media, advisory_ ? &*advisory_ : nullptr, overrides);
    const bool missing_boot_rom = launch.boot_rom.empty();
    const bool missing_required_media = advisory_ &&
        ((advisory_->required_media == "hard_disk" && launch.hard_disk_path.empty()) ||
         (advisory_->required_media == "superdisk" && launch.superdisk_path.empty()) ||
         (advisory_->required_media == "storage_card" && launch.storage_card_path.empty()));
    if (properties || folder || missing_boot_rom || missing_required_media || (!configured && !advisory_)) ConfigureMachine();
    else dispatch(Action::Boot);
}

void Shell::NewProfile() {
    if (controls_) controls_->close();
    active_profile_path.clear();
    advisory_.reset();
    custom_ = true;
    profile_name_ = "New Custom System";
    profile_id_.clear();
    title_id_.clear();
    auto defaults = global;
    if (global.isolate_saves_per_title) defaults.saves_dir.clear();
    launch = ResolveLaunchConfig(defaults, HardwarePreset::DevKit16MB);
    ConfigureMachine();
}

void Shell::LoadProfileFile() {
    const auto file = QFileDialog::getOpenFileName(this, "Load Profile", {}, profile_filter);
    if (file.isEmpty()) return;
    LaunchConfigOverrides overrides;
    std::string error;
    if (!LoadProfile(file.toStdString(), overrides, error)) { Toast(error); return; }
    if (controls_) controls_->close();
    active_profile_path = file.toStdString();
    custom_ = false;
    title_id_.clear();
    advisory_.reset();
    launch = ResolveLaunchConfig(global, HardwarePreset::FZ35S, {}, overrides);
    ConfigureMachine();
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
        Toast("Saved profile");
    } else Toast(error);
}

void Shell::GlobalSetup() {
    if (!EditGlobalSettings(this, global)) return;
    Rescan();
    SaveGlobal();
}

void Shell::ConfigureMachine() {
    const auto edit = EditMachine(this, launch, custom_ ? &profile_name_ : nullptr, global,
        advisory_ ? &*advisory_ : nullptr, recommended_, stopped);
    if (edit == MachineEdit::Boot) dispatch(Action::Boot);
    if (edit == MachineEdit::Save && SaveTitle()) { Rescan(); Toast("Saved game configuration"); }
}

void Shell::CreateMedia(bool superdisk) {
    auto& path = superdisk ? launch.superdisk_path : launch.hard_disk_path;
    if (CreateBlankMedia(this, superdisk, path)) Toast("Created blank media");
}

void Shell::SaveGlobal() {
    std::string error;
    if (SaveSettings(settings_, global, error)) Toast("Saved settings");
    else Toast(error);
}

InputBindings Shell::InheritedInputBindings() const {
    // While Controllers is open its unsaved defaults are previewed live.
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
    // Bindings and controller assignments for all titles always live in settings.json.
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
        if (!SaveSettings(settings_, updated, error)) { Toast(error); return false; }
        global = std::move(updated);
    }
    PreviewInput();
    if (!title_scope && !title_bindings) { Toast("Saved controls"); return true; }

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
        if (!ok) Toast(error);
    }
    if (ok) Toast(title_scope ? "Saved controls for this title" : "Saved controls");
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
    stopped = paused = true;
    video->SetRelativeMouse(false);
    pages_->setCurrentWidget(library_);
    setWindowTitle("m2emu");
    Rescan();
    SyncActions();
}

void Shell::SetAdvisory(const MediaFingerprint& media, bool restore_bindings) {
    if (title_id_.empty()) title_id_ = media.fingerprint;
    const auto db = LoadSoftwareDatabase(settings_.parent_path(), QCoreApplication::applicationDirPath().toStdString());
    const auto* entry = db.Match(media);
    advisory_ = entry ? std::optional<SoftwareEntry>(*entry) : std::nullopt;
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
                        &copy.eeprom_path, &copy.timekeeper_path}) {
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
    else if (!title_id_.empty()) saved = SaveTitleOverride(dir, title_id_, StoredOverrides(), error);
    if (saved && custom_) {
        const auto id = CustomProfileId(profile_name_);
        if (!profile_id_.empty() && profile_id_ != id)
            saved = DeleteCustomProfile(dir, profile_id_, error);
        if (saved) profile_id_ = id;
    }
    if (!saved) Toast(error);
    return saved;
}

bool Shell::PrepareBoot() {
    if (custom_ && profile_name_.empty()) { Toast("Custom system name is required"); return false; }
    if (advisory_) {
        if (advisory_->required_media == "hard_disk" && launch.hard_disk_path.empty()) {
            Toast("This title requires an IDE hard disk image"); return false;
        }
        if (advisory_->required_media == "superdisk" && launch.superdisk_path.empty()) {
            Toast("This title requires a SuperDisk image"); return false;
        }
        if (advisory_->required_media == "storage_card" && launch.storage_card_path.empty()) {
            Toast("This title requires a storage card image"); return false;
        }
    }
    if (custom_) title_id_ = CustomProfileId(profile_name_);
    pending_overrides_ = StoredOverrides();
    const auto root = global.saves_dir.empty() ? settings_.parent_path() / "saves" : std::filesystem::path(global.saves_dir);
    constexpr std::array fields{&LaunchConfig::nvram_path, &LaunchConfig::storage_card_path,
                               &LaunchConfig::sram_path, &LaunchConfig::eeprom_path, &LaunchConfig::timekeeper_path};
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
        if (ec) { Toast(ec.message()); return false; }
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
        // Auto-detected defaults must stay live. A boot that does not differ
        // from the advisory recommendation must not pin a full snapshot, and an
        // older full snapshot is removed so later database fixes can apply.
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
    Toast(error.empty() ? "Started" : error);
}

}
