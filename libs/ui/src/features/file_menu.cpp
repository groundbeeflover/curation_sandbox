// SPDX-License-Identifier: Apache-2.0
//
// The File menu: New, Open folder, Save and Quit. A project is a folder for now (ADR 0007): the
// .curation container arrives later. A command that fails says so in a warning, never by an
// exception, which through a Qt slot would end the app and lose the curator's work; the warnings
// quote project files and folder names, which are hostile, so they show them as written
// (message_box.hpp).

#include "features/feature.hpp"
#include "message_box.hpp"

#include <QAction>
#include <QFileDialog>
#include <QKeySequence>
#include <QMenu>

#include <exception>
#include <filesystem>
#include <functional>
#include <optional>
#include <system_error>

namespace cs::ui {

namespace {

// The items' orders within the menu.
constexpr int new_order = 0;
constexpr int open_order = 10;
constexpr int save_order = 20;
constexpr int quit_separator_order = 90;
constexpr int quit_order = 100;

// Asks for a folder, with this caption; an empty string when the curator cancels.
using FolderChooser = std::function<QString(MainWindow& window, const QString& caption)>;

QString folder_dialog(MainWindow& window, const QString& caption) {
    return QFileDialog::getExistingDirectory(&window, caption);
}

std::filesystem::path to_path(const QString& folder) {
    return std::filesystem::path(folder.toStdU16String());
}

// Runs a command; anything it throws becomes a warning with this title.
template <class Command>
void guarded(MainWindow& window, const QString& title, const Command& command) {
    try {
        command();
    } catch (const std::exception& error) {
        warn(window, title, QString::fromStdString(error.what()));
    } catch (...) {
        warn(window, title, MainWindow::tr("An unexpected error stopped this command."));
    }
}

QString cannot_save() {
    return MainWindow::tr("Cannot save the project");
}

void open_folder(MainWindow& window, const FolderChooser& choose_folder) {
    const QString chosen = choose_folder(window, MainWindow::tr("Open project folder"));
    if (chosen.isEmpty()) {
        return;
    }
    guarded(window, MainWindow::tr("Cannot open the project"),
            [&] { window.open_project(to_path(chosen)); });
}

// The folder a new project is saved to: one the curator chooses, and when it holds a project
// already, only if they agree to replace it. Nothing when they cancel, or when the folder cannot
// be looked into (said in a warning).
std::optional<std::filesystem::path> folder_to_save_to(MainWindow& window,
                                                       const FolderChooser& choose_folder) {
    const QString chosen = choose_folder(window, MainWindow::tr("Save project to a folder"));
    if (chosen.isEmpty()) {
        return std::nullopt;
    }
    std::filesystem::path folder = to_path(chosen);
    std::error_code error;
    const bool holds_project = std::filesystem::exists(folder / "project.json", error);
    if (error) {
        warn(window, cannot_save(),
             MainWindow::tr("Cannot look in “%1” for a project (%2). Choose another folder.")
                 .arg(chosen, QString::fromLocal8Bit(error.message())));
        return std::nullopt;
    }
    if (holds_project &&
        !ask_yes_or_cancel(window, MainWindow::tr("Replace the project?"),
                           MainWindow::tr("“%1” already holds a project. Replace it with this one?")
                               .arg(chosen))) {
        return std::nullopt;
    }
    return folder;
}

void save(MainWindow& window, const FolderChooser& choose_folder) {
    guarded(window, cannot_save(), [&] {
        std::optional<std::filesystem::path> folder = window.project_folder();
        if (!folder) {
            folder = folder_to_save_to(window, choose_folder);
        }
        if (folder) {
            window.save_project(*folder);
        }
    });
}

} // namespace

// The File menu, with `choose_folder` asking for the folders to open and to save to. The ui tests
// call it with a function that gives their folder, in place of the dialog.
void register_file_menu_choosing(MainWindow& window, FolderChooser choose_folder) {
    QMenu* menu = window.add_menu(MainWindow::tr("&File"), menu_order::file);

    QAction* new_project = window.add_menu_item(menu, new_order, MainWindow::tr("&New"));
    new_project->setShortcut(QKeySequence::New);
    QObject::connect(new_project, &QAction::triggered, &window, [&window] {
        guarded(window, MainWindow::tr("Cannot start a new project"),
                [&window] { window.new_project(); });
    });

    QAction* open = window.add_menu_item(menu, open_order, MainWindow::tr("&Open folder…"));
    open->setShortcut(QKeySequence::Open);
    QObject::connect(open, &QAction::triggered, &window,
                     [&window, choose_folder] { open_folder(window, choose_folder); });

    QAction* save_item = window.add_menu_item(menu, save_order, MainWindow::tr("&Save"));
    save_item->setShortcut(QKeySequence::Save);
    QObject::connect(save_item, &QAction::triggered, &window,
                     [&window, choose_folder] { save(window, choose_folder); });

    window.add_menu_separator(menu, quit_separator_order);
    QAction* quit = window.add_menu_item(menu, quit_order, MainWindow::tr("&Quit"));
    quit->setShortcut(QKeySequence::Quit);
    quit->setMenuRole(QAction::QuitRole);
    QObject::connect(quit, &QAction::triggered, &window, [&window] { window.close(); });
}

void register_file_menu(MainWindow& window) {
    register_file_menu_choosing(window, folder_dialog);
}

} // namespace cs::ui
