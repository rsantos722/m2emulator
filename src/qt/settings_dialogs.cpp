#include "shell.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <sstream>

namespace m2::qt {
namespace {
class Form {
public:
    explicit Form(QFormLayout* layout) : layout_(layout) {}

    void Text(QString label, std::string& value) {
        auto* edit = new QLineEdit;
        layout_->addRow(label, edit);
        QObject::connect(edit, &QLineEdit::textChanged, edit, [&value](const QString& text) {
            value = text.toStdString();
        });
        refresh_.push_back([edit, &value] {
            const QSignalBlocker blocker(edit);
            edit->setText(QString::fromStdString(value));
        });
    }

    void Path(const QString& label, std::string& value, bool folder = false, bool inspect = false,
              bool save = false, std::function<void()> create = {}) {
        auto* row = new QWidget;
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* edit = new QLineEdit;
        auto* browse = new QPushButton("Browse…");
        layout->addWidget(edit, 1);
        layout->addWidget(browse);
        if (create) {
            auto* blank = new QPushButton("Create…");
            layout->addWidget(blank);
            QObject::connect(blank, &QPushButton::clicked, blank, [this, create] { create(); Refresh(); });
        }
        layout_->addRow(label, row);
        QLabel* info = nullptr;
        if (inspect) {
            info = new QLabel;
            info->setWordWrap(true);
            info->hide();
            layout_->addRow(QString{}, info);
        }
        const auto inspect_rom = [info, &value] {
            if (!info) return;
            info->setVisible(!value.empty());
            if (!value.empty())
                info->setText(QString::fromStdString(frontend::InspectBootRom(value).classification));
        };
        QObject::connect(edit, &QLineEdit::textChanged, row, [&value](const QString& text) {
            value = text.toStdString();
        });
        QObject::connect(edit, &QLineEdit::editingFinished, row, inspect_rom);
        QObject::connect(browse, &QPushButton::clicked, row, [=] {
            const auto start = edit->text();
            QString path;
            if (folder) path = QFileDialog::getExistingDirectory(row, label, start);
            else if (save) path = QFileDialog::getSaveFileName(row, label, start);
            else path = QFileDialog::getOpenFileName(row, label, start);
            if (!path.isEmpty()) { edit->setText(path); inspect_rom(); }
        });
        refresh_.push_back([edit, &value, inspect_rom] {
            const QSignalBlocker blocker(edit);
            edit->setText(QString::fromStdString(value));
            inspect_rom();
        });
    }

    void Check(const QString& label, bool& value) {
        auto* box = new QCheckBox(label);
        layout_->addRow(box);
        QObject::connect(box, &QCheckBox::toggled, box, [&value](bool checked) { value = checked; });
        refresh_.push_back([box, &value] {
            const QSignalBlocker blocker(box);
            box->setChecked(value);
        });
    }

    void Number(const QString& label, int& value, int min, int max, bool hex = false) {
        auto* spin = new QSpinBox;
        spin->setRange(min, max);
        if (hex) { spin->setDisplayIntegerBase(16); spin->setPrefix("0x"); }
        layout_->addRow(label, spin);
        QObject::connect(spin, &QSpinBox::valueChanged, spin, [&value](int n) { value = n; });
        refresh_.push_back([spin, &value] {
            const QSignalBlocker blocker(spin);
            spin->setValue(value);
        });
    }

    void Choice(const QString& label, const QStringList& items,
                std::function<int()> selection, std::function<void(int)> change) {
        auto* box = new QComboBox;
        box->addItems(items);
        layout_->addRow(label, box);
        QObject::connect(box, &QComboBox::currentIndexChanged, box, std::move(change));
        refresh_.push_back([box, selection] {
            const QSignalBlocker blocker(box);
            box->setCurrentIndex(selection());
        });
    }

    void Commands(std::vector<std::string>& commands) {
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
}

bool EditGlobalSettings(QWidget* parent, frontend::GlobalSettings& global) {
    auto draft = global;
    QDialog dialog(parent);
    dialog.setWindowTitle("Settings");
    dialog.resize(640, 400);
    auto* layout = new QVBoxLayout(&dialog);
    auto* tabs = new QTabWidget;
    layout->addWidget(tabs);
    Form firmware(Tab(tabs, "Firmware"));
    firmware.Path("FZ-35S", draft.fz35s_rom, false, true);
    firmware.Path("FZ-21S", draft.fz21s_rom, false, true);
    firmware.Path("DevKit ROM", draft.devkit_rom, false, true);
    firmware.Path("DebuggerInfo", draft.devkit_dbinfo);
    firmware.Path("Konami ROMs folder", draft.konami_roms_dir, true);

    auto* library = Tab(tabs, "Game List");
    auto* folders = new QListWidget;
    for (const auto& dir : draft.library_dirs) folders->addItem(QString::fromStdString(dir));
    library->addRow("Game folders", folders);
    auto* add = new QPushButton("Add Folder…");
    auto* remove = new QPushButton("Remove Folder");
    library->addRow(add, remove);
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getExistingDirectory(&dialog, "Add Game Folder");
        if (!path.isEmpty() && folders->findItems(path, Qt::MatchExactly).isEmpty()) folders->addItem(path);
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [folders] { delete folders->takeItem(folders->currentRow()); });
    Form storage(Tab(tabs, "Saves"));
    storage.Path("Saves folder", draft.saves_dir, true);
    storage.Check("Separate saves for each title", draft.isolate_saves_per_title);
    Form display(Tab(tabs, "Interface"));
    display.Check("Hide menu and toolbar in fullscreen", draft.auto_hide_menu_in_fullscreen);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    firmware.Refresh();
    storage.Refresh();
    display.Refresh();
    if (dialog.exec() != QDialog::Accepted) return false;
    draft.library_dirs.clear();
    for (int i = 0; i < folders->count(); ++i) draft.library_dirs.push_back(folders->item(i)->text().toStdString());
    global = std::move(draft);
    return true;
}

MachineEdit EditMachine(QWidget* parent, frontend::LaunchConfig& launch, std::string* profileName,
                        const frontend::GlobalSettings& global, const frontend::SoftwareEntry* advisory,
                        const frontend::LaunchConfig& recommended, bool stopped) {
    using namespace frontend;
    auto draft = launch;
    auto name = profileName ? *profileName : std::string{};
    QDialog dialog(parent);
    dialog.setWindowTitle(profileName ? QString("Custom System")
        : advisory ? QString("Game Configuration · %1").arg(QString::fromStdString(advisory->title)) : QString("Game Configuration"));
    dialog.resize(680, 430);
    auto* layout = new QVBoxLayout(&dialog);
    if (advisory && !advisory->notes.empty()) {
        auto* notes = new QLabel(QString::fromStdString(advisory->notes));
        notes->setWordWrap(true);
        notes->setTextFormat(Qt::PlainText);
        layout->addWidget(notes);
    }
    auto* tabs = new QTabWidget;
    layout->addWidget(tabs);
    Form system(Tab(tabs, "System"));
    Form media(Tab(tabs, "Media"));
    Form files(Tab(tabs, "Saves"));
    Form arcade(Tab(tabs, "Konami"));
    const auto refresh = [&] { system.Refresh(); media.Refresh(); files.Refresh(); arcade.Refresh(); };

    if (profileName) system.Text("Name", name);
    system.Choice("Hardware preset", {"FZ-35S", "FZ-21S", "DevKit 16 MB", "Konami"},
        [&] { return static_cast<int>(draft.preset); }, [&](int i) {
            const auto defaults = ResolveLaunchConfig(global, static_cast<HardwarePreset>(i));
            draft.preset = defaults.preset;
            draft.profile = defaults.profile;
            draft.boot_rom = defaults.boot_rom;
            draft.dbinfo = defaults.dbinfo;
            draft.ram_mib = 0;
            system.Refresh();
        });
    system.Path("Boot ROM", draft.boot_rom, false, true);
    system.Path("DebuggerInfo", draft.dbinfo);
    system.Choice("RAM", {"Preset default", "8 MiB", "16 MiB"},
        [&] { return draft.ram_mib / 8; }, [&](int i) { draft.ram_mib = i * 8; });
    system.Check("Diagnostic terminal", draft.diag_port);
    system.Commands(draft.startup_commands);

    media.Path("Disc", draft.disc_path);
    media.Path("IDE HDD", draft.hard_disk_path, false, false, false, [&] {
        CreateBlankMedia(&dialog, false, draft.hard_disk_path);
    });
    media.Path("SuperDisk", draft.superdisk_path, false, false, false, [&] {
        CreateBlankMedia(&dialog, true, draft.superdisk_path);
    });
    media.Path("/remote folder", draft.remote_dir, true);
    arcade.Number("JAMMA DIP byte", draft.arcade_dips, 0, 255, true);
    arcade.Check("512 × 384 high resolution", draft.arcade_hires);
    arcade.Path("YMZ280B ROM", draft.ymz_rom_path);

    files.Path("BattMem", draft.nvram_path, false, false, true);
    files.Path("Storage card", draft.storage_card_path, false, false, true);
    files.Path("Storage card ROM", draft.storage_card_rom_path);
    files.Path("Board SRAM", draft.sram_path, false, false, true);
    files.Path("93C46 EEPROM", draft.eeprom_path, false, false, true);
    files.Path("Timekeeper", draft.timekeeper_path, false, false, true);
    auto* saves_hint = new QLabel("Leave a field empty to keep it in the saves folder automatically.");
    saves_hint->setWordWrap(true);
    saves_hint->setEnabled(false);
    static_cast<QFormLayout*>(tabs->widget(2)->layout())->insertRow(0, saves_hint);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto* reset = buttons->addButton(advisory ? "Reset to Recommended" : "Reset to Preset Defaults", QDialogButtonBox::ResetRole);
    auto* boot = buttons->addButton(stopped ? "Save && Play" : "Save && Restart", QDialogButtonBox::ActionRole);
    boot->setToolTip(stopped ? "Save these settings and start the title" : "Save these settings and hard reset the running title");
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(boot, &QPushButton::clicked, &dialog, [&] { dialog.done(2); });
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
    const int result = dialog.exec();
    if (result == QDialog::Rejected) return MachineEdit::Cancel;
    launch = std::move(draft);
    if (profileName) *profileName = std::move(name);
    return result == 2 ? MachineEdit::Boot : MachineEdit::Save;
}

bool CreateBlankMedia(QWidget* parent, bool superdisk, std::string& destination) {
    auto path = destination;
    int size = 64;
    QDialog dialog(parent);
    dialog.setWindowTitle(superdisk ? "Create Blank SuperDisk" : "Create Blank IDE HDD");
    auto* layout = new QVBoxLayout(&dialog);
    auto* fields = new QFormLayout;
    layout->addLayout(fields);
    Form form(fields);
    form.Path("Destination", path, false, false, true);
    if (!superdisk) form.Number("Size (MiB)", size, 1, 131072);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* create = buttons->addButton("Create", QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(create, &QPushButton::clicked, &dialog, [&] {
        std::string error;
        const bool ok = superdisk ? frontend::CreateBlankSuperDiskImage(path, error)
                                  : frontend::CreateBlankHardDiskImage(path, static_cast<std::uint64_t>(size), error);
        if (ok) dialog.accept();
        else QMessageBox::warning(&dialog, dialog.windowTitle(), QString::fromStdString(error));
    });
    form.Refresh();
    if (dialog.exec() != QDialog::Accepted) return false;
    destination = std::move(path);
    return true;
}

}
