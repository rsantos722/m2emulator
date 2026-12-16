#include "shell.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QCursor>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTabWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <filesystem>
#include <sstream>

namespace m2::qt {
namespace {
const QString rom_filter = "ROM images (*.bin *.rom *.flash *.zip);;All files (*)";
const QString disc_filter = "Disc images (*.iso *.cue *.toc *.chd *.image);;All files (*)";
const QString disk_filter = "Disk images (*.img *.hdd *.fdd *.raw);;All files (*)";

struct PathOptions {
    bool folder = false;
    bool save = false;
    bool validate_exists = false;
    QString filter;
    QString placeholder;
    // Adds a "New…" button; the callback gets the button to anchor a menu on.
    std::function<void(QWidget*)> create;
};

class Form {
public:
    explicit Form(QFormLayout* layout) : layout_(layout) {}

    QWidget* Text(const QString& label, std::string& value) {
        auto* edit = new QLineEdit;
        layout_->addRow(label, edit);
        QObject::connect(edit, &QLineEdit::textChanged, edit, [&value](const QString& text) {
            value = text.toStdString();
        });
        refresh_.push_back([edit, &value] {
            const QSignalBlocker blocker(edit);
            edit->setText(QString::fromStdString(value));
        });
        return edit;
    }

    QWidget* Path(const QString& label, std::string& value, PathOptions opts = {}) {
        auto* row = new QWidget;
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* edit = new QLineEdit;
        edit->setClearButtonEnabled(true);
        if (!opts.placeholder.isEmpty()) edit->setPlaceholderText(opts.placeholder);
        auto* browse = new QPushButton("Browse…");
        layout->addWidget(edit, 1);
        layout->addWidget(browse);

        QAction* warn = nullptr;
        if (opts.validate_exists) {
            warn = edit->addAction(edit->style()->standardIcon(QStyle::SP_MessageBoxWarning), QLineEdit::TrailingPosition);
            warn->setToolTip("Not found");
            warn->setVisible(false);
        }
        const auto sync_warn = [warn, folder = opts.folder](const std::string& path) {
            if (!warn) return;
            if (path.empty()) { warn->setVisible(false); return; }
            std::error_code ec;
            const bool ok = folder ? std::filesystem::is_directory(path, ec) : std::filesystem::is_regular_file(path, ec);
            warn->setVisible(!ok);
        };

        if (opts.create) {
            auto* blank = new QPushButton("New…");
            blank->setToolTip("Create a blank image and use it here");
            layout->addWidget(blank);
            QObject::connect(blank, &QPushButton::clicked, blank, [this, blank, create = std::move(opts.create)] {
                create(blank);
                Refresh();
            });
        }
        layout_->addRow(label, row);
        QObject::connect(edit, &QLineEdit::textChanged, row, [&value, sync_warn](const QString& text) {
            value = text.toStdString();
            sync_warn(value);
        });
        QObject::connect(browse, &QPushButton::clicked, row, [row, edit, label, folder = opts.folder, save = opts.save, filter = opts.filter] {
            const auto start = edit->text();
            QString path;
            if (folder) path = QFileDialog::getExistingDirectory(row, label, start);
            else if (save) path = QFileDialog::getSaveFileName(row, label, start, filter);
            else path = QFileDialog::getOpenFileName(row, label, start, filter);
            if (!path.isEmpty()) edit->setText(path);
        });
        refresh_.push_back([edit, &value, sync_warn] {
            const QSignalBlocker blocker(edit);
            edit->setText(QString::fromStdString(value));
            sync_warn(value);
        });
        return row;
    }

    QWidget* Check(const QString& label, bool& value) {
        auto* box = new QCheckBox(label);
        layout_->addRow(box);
        QObject::connect(box, &QCheckBox::toggled, box, [&value](bool checked) { value = checked; });
        refresh_.push_back([box, &value] {
            const QSignalBlocker blocker(box);
            box->setChecked(value);
        });
        return box;
    }

    QWidget* Number(const QString& label, int& value, int min, int max, bool hex = false) {
        auto* spin = new QSpinBox;
        spin->setRange(min, max);
        if (hex) { spin->setDisplayIntegerBase(16); spin->setPrefix("0x"); }
        layout_->addRow(label, spin);
        QObject::connect(spin, &QSpinBox::valueChanged, spin, [&value](int n) { value = n; });
        refresh_.push_back([spin, &value] {
            const QSignalBlocker blocker(spin);
            spin->setValue(value);
        });
        return spin;
    }

    QWidget* Choice(const QString& label, const QStringList& items,
                    std::function<int()> selection, std::function<void(int)> change) {
        auto* box = new QComboBox;
        box->addItems(items);
        layout_->addRow(label, box);
        QObject::connect(box, &QComboBox::currentIndexChanged, box, std::move(change));
        refresh_.push_back([box, selection = std::move(selection)] {
            const QSignalBlocker blocker(box);
            box->setCurrentIndex(selection());
        });
        return box;
    }

    QWidget* Commands(std::vector<std::string>& commands) {
        auto* edit = new QPlainTextEdit;
        edit->setMaximumHeight(92);
        layout_->addRow("Startup commands", edit);
        QObject::connect(edit, &QPlainTextEdit::textChanged, edit, [edit, &commands] {
            commands.clear();
            std::istringstream input(edit->toPlainText().toStdString());
            for (std::string line; std::getline(input, line);) commands.push_back(std::move(line));
        });
        refresh_.push_back([edit, &commands] {
            QStringList lines;
            for (const auto& command : commands) lines.push_back(QString::fromStdString(command));
            const QSignalBlocker blocker(edit);
            edit->setPlainText(lines.join('\n'));
        });
        return edit;
    }

    void SetRowVisible(QWidget* field, bool visible) {
        layout_->setRowVisible(field, visible);
    }

    void Refresh() const {
        for (const auto& refresh : refresh_) refresh();
    }

private:
    QFormLayout* layout_;
    std::vector<std::function<void()>> refresh_;
};

QFormLayout* Tab(QTabWidget* tabs, const QString& label) {
    auto* page = new QWidget;
    tabs->addTab(page, label);
    auto* form = new QFormLayout(page);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return form;
}

QString MeaningfulNote(const frontend::SoftwareEntry* advisory) {
    if (!advisory) return {};
    const auto trimmed = QString::fromStdString(advisory->notes).trimmed();
    if (trimmed.isEmpty() || trimmed == ".") return {};
    return trimmed;
}
}

bool EditGlobalSettings(QWidget* parent, frontend::GlobalSettings& global, int initial_tab) {
    auto draft = global;
    QDialog dialog(parent);
    dialog.setWindowTitle("Settings");
    dialog.resize(620, 380);
    auto* layout = new QVBoxLayout(&dialog);
    auto* tabs = new QTabWidget;
    layout->addWidget(tabs);

    Form firmware(Tab(tabs, "Firmware"));
    firmware.Path("FZ-35S Boot ROM", draft.fz35s_rom, {.validate_exists = true, .filter = rom_filter});
    firmware.Path("FZ-21S Boot ROM", draft.fz21s_rom, {.validate_exists = true, .filter = rom_filter});
    firmware.Path("DevKit Boot ROM", draft.devkit_rom, {.validate_exists = true, .filter = rom_filter});
    firmware.Path("DevKit DebuggerInfo", draft.devkit_dbinfo, {.validate_exists = true});

    auto* folders_page = new QWidget;
    tabs->addTab(folders_page, "Folders");
    auto* folders_layout = new QVBoxLayout(folders_page);
    auto* folders = new QListWidget;
    for (const auto& dir : draft.library_dirs) folders->addItem(QString::fromStdString(dir));
    folders_layout->addWidget(folders, 1);
    auto* folder_buttons = new QHBoxLayout;
    auto* add = new QPushButton("Add…");
    auto* remove = new QPushButton("Remove");
    remove->setEnabled(false);
    folder_buttons->addWidget(add);
    folder_buttons->addWidget(remove);
    folder_buttons->addStretch();
    folders_layout->addLayout(folder_buttons);
    const auto remove_selected = [folders] {
        delete folders->takeItem(folders->currentRow());
    };
    QObject::connect(folders, &QListWidget::currentRowChanged, remove, [remove](int row) {
        remove->setEnabled(row >= 0);
    });
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getExistingDirectory(&dialog, "Add Game Folder");
        if (!path.isEmpty() && folders->findItems(path, Qt::MatchExactly).isEmpty()) folders->addItem(path);
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, remove_selected);
    auto* del_shortcut = new QShortcut(QKeySequence::Delete, folders);
    QObject::connect(del_shortcut, &QShortcut::activated, &dialog, remove_selected);
    auto* bs_shortcut = new QShortcut(QKeySequence(Qt::Key_Backspace), folders);
    QObject::connect(bs_shortcut, &QShortcut::activated, &dialog, remove_selected);

    Form general(Tab(tabs, "General"));
    general.Path("Saves Folder", draft.saves_dir, {.folder = true, .placeholder = "Default"});
    general.Check("Separate saves per game", draft.isolate_saves_per_title);
    general.Choice("Window Scale", {"1×", "2×", "3×", "4×"},
        [&] { return std::clamp(draft.scale, 1, 4) - 1; },
        [&](int index) { draft.scale = index + 1; });
    general.Check("Keep aspect ratio", draft.keep_aspect);
    general.Check("Integer scaling", draft.integer_scale);
    general.Check("Hide interface in fullscreen", draft.auto_hide_menu_in_fullscreen);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    firmware.Refresh();
    general.Refresh();
    tabs->setCurrentIndex(std::clamp(initial_tab, 0, tabs->count() - 1));
    if (dialog.exec() != QDialog::Accepted) return false;
    draft.library_dirs.clear();
    for (int i = 0; i < folders->count(); ++i) draft.library_dirs.push_back(folders->item(i)->text().toStdString());
    global = std::move(draft);
    return true;
}

MachineEdit EditMachine(QWidget* parent, frontend::LaunchConfig& launch, std::string* profileName,
                        const frontend::GlobalSettings& global, const frontend::SoftwareEntry* advisory,
                        const frontend::LaunchConfig& recommended, bool stopped, const std::filesystem::path& saves_root,
                        int initial_tab) {
    using namespace frontend;
    auto draft = launch;
    auto name = profileName ? *profileName : std::string{};
    QDialog dialog(parent);
    dialog.setWindowTitle(profileName ? QString("Custom System")
        : advisory ? QString::fromUtf8("Properties — %1").arg(QString::fromStdString(advisory->title))
                   : QString("Properties"));
    dialog.resize(640, 420);
    auto* layout = new QVBoxLayout(&dialog);

    if (const auto note = MeaningfulNote(advisory); !note.isEmpty()) {
        auto* label = new QLabel(note);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        layout->addWidget(label);
    }

    auto* tabs = new QTabWidget;
    layout->addWidget(tabs);
    Form system(Tab(tabs, "System"));
    Form media(Tab(tabs, "Media"));
    Form saves(Tab(tabs, "Saves"));

    QWidget* dbinfo_row = nullptr;
    QWidget* diag_row = nullptr;
    QWidget* cmds_row = nullptr;
    QWidget* ymz_row = nullptr;
    QWidget* dips_row = nullptr;
    QWidget* hires_row = nullptr;
    QWidget* hdd_row = nullptr;
    QWidget* superdisk_row = nullptr;
    QWidget* remote_row = nullptr;
    QWidget* nvram_row = nullptr;
    QWidget* sram_row = nullptr;
    QWidget* card_row = nullptr;
    QWidget* card_rom_row = nullptr;
    QWidget* eeprom_row = nullptr;
    QWidget* timekeeper_row = nullptr;

    const auto sync_visibility = [&] {
        const bool konami = draft.preset == HardwarePreset::KonamiArcade;
        const bool fz35s = draft.preset == HardwarePreset::FZ35S;
        system.SetRowVisible(dbinfo_row, !konami);
        system.SetRowVisible(diag_row, !konami);
        system.SetRowVisible(cmds_row, !konami);
        system.SetRowVisible(ymz_row, konami);
        system.SetRowVisible(dips_row, konami);
        system.SetRowVisible(hires_row, konami);
        media.SetRowVisible(hdd_row, !konami);
        media.SetRowVisible(superdisk_row, !konami);
        media.SetRowVisible(remote_row, !konami);
        saves.SetRowVisible(nvram_row, !konami);
        saves.SetRowVisible(sram_row, fz35s);
        saves.SetRowVisible(card_row, !konami);
        saves.SetRowVisible(card_rom_row, !konami);
        saves.SetRowVisible(eeprom_row, konami);
        saves.SetRowVisible(timekeeper_row, konami);
    };
    const auto refresh = [&] {
        system.Refresh();
        media.Refresh();
        saves.Refresh();
        sync_visibility();
    };

    const auto resolve_default_rom = [&](const LaunchConfig& cfg) -> std::string {
        auto def = ResolveLaunchConfig(global, cfg.preset).boot_rom;
        if (cfg.preset == HardwarePreset::KonamiArcade && def.empty() && !cfg.disc_path.empty()) {
            MediaFingerprint mf;
            mf.path = cfg.disc_path;
            const auto set = advisory && !advisory->arcade_rom_set.empty()
                ? advisory->arcade_rom_set : mf.path.stem().string();
            def = FindKonamiBootRom(global, mf, set, advisory ? advisory->boot_rom_set : std::string{}).string();
        }
        return def;
    };

    if (profileName) system.Text("Name", name);
    system.Choice("System", {"FZ-35S", "FZ-21S", "DevKit 16 MB", "Konami"},
        [&] { return static_cast<int>(draft.preset); }, [&](int i) {
            const auto preset = static_cast<HardwarePreset>(i);
            const auto defaults = ResolveLaunchConfig(global, preset);
            draft.preset = defaults.preset;
            draft.profile = defaults.profile;
            draft.boot_rom = resolve_default_rom(draft);
            draft.dbinfo = defaults.dbinfo;
            draft.ram_mib = 0;
            refresh();
        });
    system.Path("Boot ROM", draft.boot_rom, {.validate_exists = true, .filter = rom_filter, .placeholder = "Default"});
    system.Choice("RAM", {"Default", "8 MiB", "16 MiB"},
        [&] { return draft.ram_mib / 8; }, [&](int i) { draft.ram_mib = i * 8; });
    dbinfo_row = system.Path("DebuggerInfo", draft.dbinfo, {.validate_exists = true});
    diag_row = system.Check("Diagnostic terminal", draft.diag_port);
    cmds_row = system.Commands(draft.startup_commands);
    ymz_row = system.Path("YMZ280B ROM", draft.ymz_rom_path, {.validate_exists = true, .filter = rom_filter});
    dips_row = system.Number("JAMMA DIPs", draft.arcade_dips, 0, 255, true);
    hires_row = system.Check("512×384 hi-res", draft.arcade_hires);

    media.Path("Disc", draft.disc_path, {.validate_exists = true, .filter = disc_filter});
    // New images default to "<saves>/<kind>/<title> <kind>.img", beside the automatic hard disks.
    const auto media_name = [&] {
        if (profileName && !name.empty()) return name;
        if (advisory) return advisory->title;
        if (!draft.disc_path.empty()) return std::filesystem::path(draft.disc_path).stem().string();
        return std::string("Untitled");
    };
    const auto uses = [&](const char* kind) {
        return advisory && (advisory->required_media == kind ||
            std::find(advisory->uses_media.begin(), advisory->uses_media.end(), kind) != advisory->uses_media.end());
    };
    hdd_row = media.Path("IDE HDD", draft.hard_disk_path, {.validate_exists = true, .filter = disk_filter,
        .placeholder = advisory && advisory->required_media == "hard_disk" ? "Automatic: a blank 64 MiB disk is created on first boot"
                     : uses("hard_disk") ? "None: this title uses a hard disk" : "None",
        .create = [&](QWidget* anchor) {
            CreateBlankMedia(&dialog, anchor, false, saves_root / "hard_disks" / (media_name() + " HDD.img"), draft.hard_disk_path);
        }});
    superdisk_row = media.Path("SuperDisk", draft.superdisk_path, {.validate_exists = true, .filter = disk_filter,
        .placeholder = uses("superdisk") ? "None: this title uses a SuperDisk" : "None",
        .create = [&](QWidget* anchor) {
            CreateBlankMedia(&dialog, anchor, true, saves_root / "superdisks" / (media_name() + " SuperDisk.img"), draft.superdisk_path);
        }});
    remote_row = media.Path("/remote", draft.remote_dir, {.folder = true, .validate_exists = true});

    nvram_row = saves.Path("BattMem", draft.nvram_path, {.save = true, .placeholder = "Automatic"});
    sram_row = saves.Path("Board SRAM", draft.sram_path, {.save = true, .placeholder = "Automatic"});
    card_row = saves.Path("Storage Card", draft.storage_card_path, {.save = true, .placeholder = "Automatic"});
    card_rom_row = saves.Path("Storage Card ROM", draft.storage_card_rom_path, {.validate_exists = true, .filter = rom_filter});
    eeprom_row = saves.Path("93C46 EEPROM", draft.eeprom_path, {.save = true, .placeholder = "Automatic"});
    timekeeper_row = saves.Path("Timekeeper", draft.timekeeper_path, {.save = true, .placeholder = "Automatic"});

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto* reset = buttons->addButton("Reset", QDialogButtonBox::ResetRole);
    auto* boot = buttons->addButton(stopped ? "Save && Play" : "Save && Restart", QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);

    const auto validate = [&]() -> bool {
        if (profileName && QString::fromStdString(name).trimmed().isEmpty()) {
            tabs->setCurrentIndex(0);
            QMessageBox::warning(&dialog, dialog.windowTitle(), "Enter a system name.");
            return false;
        }
        if (draft.preset != HardwarePreset::KonamiArcade && !draft.hard_disk_path.empty() && !draft.superdisk_path.empty()) {
            tabs->setCurrentIndex(1);
            QMessageBox::warning(&dialog, dialog.windowTitle(), "IDE HDD and SuperDisk share one slot. Clear one to continue.");
            return false;
        }
        return true;
    };

    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (validate()) dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(boot, &QPushButton::clicked, &dialog, [&] {
        if (validate()) dialog.done(2);
    });
    QObject::connect(reset, &QPushButton::clicked, &dialog, [&] {
        if (advisory) draft = recommended;
        else {
            const auto disc = draft.disc_path;
            const auto remote = draft.remote_dir;
            draft = ResolveLaunchConfig(global, draft.preset);
            draft.disc_path = disc;
            draft.remote_dir = remote;
        }
        refresh();
    });

    refresh();
    tabs->setCurrentIndex(std::clamp(initial_tab, 0, tabs->count() - 1));
    const int result = dialog.exec();
    if (result == QDialog::Rejected) return MachineEdit::Cancel;
    if (draft.boot_rom.empty()) draft.boot_rom = resolve_default_rom(draft);
    launch = std::move(draft);
    if (profileName) *profileName = QString::fromStdString(name).trimmed().toStdString();
    return result == 2 ? MachineEdit::Boot : MachineEdit::Save;
}

bool CreateBlankMedia(QWidget* parent, QWidget* anchor, bool superdisk, const std::filesystem::path& suggested,
                      std::string& destination) {
    std::uint64_t size_mib = 0;
    QString size_label;
    if (!superdisk) {
        // The automatic dealership disk is 64 MiB; larger sizes are written sparse.
        QMenu menu(parent);
        menu.addSection("New IDE Hard Disk");
        for (const auto& [label, size] : {std::pair{"64 MiB (default)", 64}, std::pair{"128 MiB", 128}, std::pair{"256 MiB", 256},
                                          std::pair{"512 MiB", 512}, std::pair{"1 GiB", 1024}, std::pair{"2 GiB", 2048}})
            menu.addAction(label)->setData(size);
        auto* chosen = menu.exec(anchor ? anchor->mapToGlobal(QPoint(0, anchor->height())) : QCursor::pos());
        if (!chosen) return false;
        size_mib = chosen->data().toULongLong();
        size_label = chosen->text().section(' ', 0, 1);
    }
    // Suggest a name that does not exist yet, so the save dialog only asks to
    // replace a file the user picked on purpose.
    std::filesystem::path start = suggested;
    std::string stem = suggested.stem().string();
    for (char& c : stem) if (std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos) c = '_';
    start.replace_filename(stem + suggested.extension().string());
    std::error_code ec;
    for (int n = 2; std::filesystem::exists(start, ec) && n < 1000; ++n)
        start.replace_filename(stem + " " + std::to_string(n) + suggested.extension().string());
    std::filesystem::create_directories(start.parent_path(), ec);
    const QString title = superdisk ? QString("New SuperDisk Image (1.44 MB)") : QString("New IDE Hard Disk (%1)").arg(size_label);
    const auto chosen = QFileDialog::getSaveFileName(parent, title, QString::fromStdString(start.string()), disk_filter);
    if (chosen.isEmpty()) return false;
    const std::filesystem::path path = chosen.toStdString();
    // The save dialog already confirmed replacing an existing file.
    if (std::filesystem::is_regular_file(path, ec)) std::filesystem::remove(path, ec);
    std::string error;
    const bool ok = superdisk ? frontend::CreateBlankSuperDiskImage(path, error)
                              : frontend::CreateBlankHardDiskImage(path, size_mib, error);
    if (!ok) { QMessageBox::warning(parent, title, QString::fromStdString(error)); return false; }
    destination = path.string();
    return true;
}

}
