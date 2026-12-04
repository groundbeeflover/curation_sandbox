// SPDX-License-Identifier: Apache-2.0
//
// The File menu (file_menu.cpp, issues #82 and #212) and the project API it drives: New, Open
// folder, Save and Quit, on a bare MainWindow, which has no viewport and needs no GPU. Most tests
// call the window's project API that the actions call. The tests of the menu's own errors trigger
// its actions, with register_file_menu_choosing giving the folder in place of the folder dialog,
// and answer the message boxes they open with a ModalAnswerer, on the offscreen platform.

#include "ui_test.hpp"

#include <cs/doc/document.hpp>
#include <cs/doc/project_io.hpp>
#include <cs/ui/main_window.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <QAction>
#include <QChar>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QSignalSpy>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace cs::ui {
void register_file_menu(MainWindow& window);
// The File menu with `choose_folder` in place of the folder dialog (file_menu.cpp).
void register_file_menu_choosing(
    MainWindow& window,
    std::function<QString(MainWindow& window, const QString& caption)> choose_folder);
} // namespace cs::ui

namespace {

using Catch::Matchers::ContainsSubstring;
using cs::ui::MainWindow;
using cs::ui::test::ModalAnswerer;
using cs::ui::test::SeenModal;
namespace fs = std::filesystem;

bool same_folder(const std::optional<fs::path>& folder, const fs::path& expected) {
    return folder.has_value() && fs::equivalent(*folder, expected);
}

QString qstring(const fs::path& path) {
    return QString::fromStdU16String(path.u16string());
}

std::string read_bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    REQUIRE(file.good());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void write_bytes(const fs::path& path, const std::string& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    REQUIRE(file.good());
    file << bytes;
}

// A copy of the skeleton scene in a fresh folder of ui-out/.
fs::path copy_of_skeleton(const std::string& name) {
    const fs::path folder = cs::ui::test::fresh_out_folder(name);
    fs::copy(cs::ui::test::skeleton_folder(), folder, fs::copy_options::recursive);
    return folder;
}

// A bare window with the File menu, whose folder dialog gives `*chosen` (read when the dialog would
// open).
struct FileMenuWindow {
    MainWindow window;
    QString chosen;

    FileMenuWindow() {
        cs::ui::register_file_menu_choosing(window,
                                            [this](MainWindow&, const QString&) { return chosen; });
    }

    // Triggers a File menu item by its text as a reader sees it.
    void trigger(const QString& item) {
        QMenu* file = cs::ui::test::find_menu(window, QStringLiteral("File"));
        REQUIRE(file != nullptr);
        for (QAction* action : file->actions()) {
            if (cs::ui::test::plain_text(action->text()) == item) {
                action->trigger();
                return;
            }
        }
        FAIL("the File menu has no item " << item.toStdString());
    }
};

const QString open_item = QStringLiteral("Open folder") + QChar(0x2026);

// The single message box a command showed.
SeenModal only_message_box(const ModalAnswerer& answers) {
    INFO(answers.log());
    REQUIRE(answers.seen().size() == 1);
    REQUIRE(answers.seen().front().message_box);
    CHECK(answers.unexpected() == 0);
    return answers.seen().front();
}

// Takes a folder's search (execute) permission away for one scope, so that nothing below it can be
// looked up, and gives it back.
class NoSearchPermission {
  public:
    explicit NoSearchPermission(fs::path folder) : folder_(std::move(folder)) {
        fs::permissions(folder_, fs::perms::owner_read | fs::perms::owner_write);
    }
    ~NoSearchPermission() {
        std::error_code ignored;
        fs::permissions(folder_, fs::perms::owner_all, ignored);
    }
    NoSearchPermission(const NoSearchPermission&) = delete;
    NoSearchPermission& operator=(const NoSearchPermission&) = delete;
    NoSearchPermission(NoSearchPermission&&) = delete;
    NoSearchPermission& operator=(NoSearchPermission&&) = delete;

  private:
    fs::path folder_;
};

} // namespace

// Acceptance criterion: the main window has a File menu with New, Open folder, Save and Quit.
TEST_CASE("File menu: New, Open folder, Save and Quit, in that order", "[ui]") {
    MainWindow window;
    cs::ui::register_file_menu(window);

    QMenu* file = cs::ui::test::find_menu(window, QStringLiteral("File"));
    REQUIRE(file != nullptr);
    // The items, without separators (where they sit is the feature's choice).
    QStringList items = cs::ui::test::menu_items(*file);
    items.removeAll(QStringLiteral("---"));
    const QString open_folder = QStringLiteral("Open folder") + QChar(0x2026);
    CHECK(items == QStringList{QStringLiteral("New"), open_folder, QStringLiteral("Save"),
                               QStringLiteral("Quit")});
    // The File menu is the first.
    const auto layout = cs::ui::test::menu_bar_layout(window);
    REQUIRE_FALSE(layout.empty());
    CHECK(layout.front().title == QStringLiteral("File"));
}

// Acceptance criterion: File > Open folder opens a project folder; the title shows it.
TEST_CASE("MainWindow: open_project on the skeleton sets the folder and the title; new_project "
          "clears them",
          "[ui]") {
    MainWindow window;
    QSignalSpy changed(&window, &MainWindow::project_changed);
    // A new window holds an empty project.
    CHECK_FALSE(window.project_folder().has_value());
    CHECK(window.document() == cs::doc::Document());

    const fs::path skeleton = cs::ui::test::skeleton_folder();
    window.open_project(skeleton);

    CHECK(changed.count() == 1);
    CHECK(same_folder(window.project_folder(), skeleton));
    CHECK(window.windowTitle().contains(QStringLiteral("skeleton")));
    CHECK(window.document() == cs::doc::load_project_folder(skeleton));

    window.new_project();
    CHECK(changed.count() == 2);
    CHECK_FALSE(window.project_folder().has_value());
    CHECK(window.document() == cs::doc::Document());
    CHECK_FALSE(window.windowTitle().contains(QStringLiteral("skeleton")));
}

// Acceptance criterion (Open folder, untrusted input fails cleanly): a folder that holds no
// project throws, as doc::load_project_folder does, and leaves the open project as it was.
TEST_CASE("MainWindow: open_project on a folder without a project throws and changes nothing",
          "[ui]") {
    MainWindow window;
    const fs::path skeleton = cs::ui::test::skeleton_folder();
    window.open_project(skeleton);
    const cs::doc::Document before = window.document();
    const QString title = window.windowTitle();
    QSignalSpy changed(&window, &MainWindow::project_changed);

    SECTION("an empty folder") {
        const fs::path empty = cs::ui::test::fresh_out_folder("test-open-empty");
        REQUIRE_FALSE(fs::exists(empty / "project.json"));
        CHECK_THROWS(window.open_project(empty));
    }
    SECTION("a folder that does not exist") {
        const fs::path missing = cs::ui::test::ui_out_dir() / "test-open-missing";
        fs::remove_all(missing);
        CHECK_THROWS(window.open_project(missing));
    }
    SECTION("a project.json that is not a project") {
        const fs::path broken = cs::ui::test::fresh_out_folder("test-open-broken");
        {
            std::ofstream file(broken / "project.json");
            file << "{ \"schemaVersion\": 99 }\n";
        }
        CHECK_THROWS(window.open_project(broken));
    }

    CHECK(window.document() == before);
    CHECK(same_folder(window.project_folder(), skeleton));
    CHECK(window.windowTitle() == title);
    CHECK(changed.isEmpty());
}

// Acceptance criterion: File > Save writes the project folder, which loads back the same document.
TEST_CASE("MainWindow: save_project writes a project.json that loads back equal", "[ui]") {
    MainWindow window;
    window.open_project(cs::ui::test::skeleton_folder());
    QSignalSpy changed(&window, &MainWindow::project_changed);

    const fs::path folder = cs::ui::test::fresh_out_folder("test-save-project");
    window.save_project(folder);

    REQUIRE(fs::exists(folder / "project.json"));
    CHECK(cs::doc::load_project_folder(folder) == window.document());
    CHECK(window.document() == cs::doc::load_project_folder(cs::ui::test::skeleton_folder()));
    // The folder saved to becomes the project's.
    CHECK(same_folder(window.project_folder(), folder));
    CHECK(changed.count() == 1);
}

// Acceptance criterion: Save of a new project writes an empty project that loads back equal.
TEST_CASE("MainWindow: save_project of a new project loads back as an empty project", "[ui]") {
    MainWindow window;
    const fs::path folder = cs::ui::test::fresh_out_folder("test-save-new-project");
    window.save_project(folder);

    REQUIRE(fs::exists(folder / "project.json"));
    CHECK(cs::doc::load_project_folder(folder) == cs::doc::Document());
    CHECK(same_folder(window.project_folder(), folder));
}

// Review of #82: a folder given with a trailing separator, as shell completion writes it, still
// names the project in the title.
TEST_CASE("MainWindow: the title names a folder given with a trailing separator", "[ui]") {
    MainWindow window;
    window.open_project(cs::ui::test::skeleton_folder() / "");
    CHECK(window.windowTitle().contains(QStringLiteral("skeleton")));
}

// ---- The menu's own errors (issue #212) ---------------------------------------------------------

// Acceptance criterion: a key of project.json reaches Open's error, which is shown as written
// (Qt::PlainText): read as rich text, the <img> would be loaded, on Windows from the share. The
// warning's screenshot is build/<preset>/ui-out/file-open-warning.png, for the ux-reviewer.
TEST_CASE("File menu: Open folder shows an error quoting project.json as written, in plain text",
          "[ui]") {
    cs::ui::test::require_offscreen();
    const std::string key = R"(<img src="//host/share/a.png">)";
    const fs::path folder = copy_of_skeleton("test-open-markup-key");
    std::string json = read_bytes(folder / "project.json");
    const std::size_t brace = json.find('{');
    REQUIRE(brace != std::string::npos);
    json.insert(brace + 1, R"(
  "<img src=\"//host/share/a.png\">": 1,)");
    write_bytes(folder / "project.json", json);

    FileMenuWindow file;
    file.chosen = qstring(folder);
    const QString screenshot = qstring(cs::ui::test::ui_out_dir() / "file-open-warning.png");
    ModalAnswerer answers({[screenshot](QWidget& modal) {
        modal.grab().save(screenshot);
        return true;
    }});
    file.trigger(open_item);
    REQUIRE(answers.finish());

    const SeenModal box = only_message_box(answers);
    CHECK(box.title == "Cannot open the project");
    CHECK(box.text_format == Qt::PlainText);
    CHECK_THAT(box.text, ContainsSubstring(key));
    CHECK_FALSE(file.window.project_folder().has_value());
}

// Acceptance criterion: a project that cannot be read shows "Cannot open the project", in plain
// text, and the open project stays as it was.
TEST_CASE("File menu: Open folder on a project that cannot be read shows a warning", "[ui]") {
    cs::ui::test::require_offscreen();
    FileMenuWindow file;
    const fs::path skeleton = cs::ui::test::skeleton_folder();
    file.window.open_project(skeleton);
    const cs::doc::Document before = file.window.document();

    SECTION("a project.json that is not JSON") {
        const fs::path folder = cs::ui::test::fresh_out_folder("test-open-not-json");
        write_bytes(folder / "project.json", "not a project\n");
        file.chosen = qstring(folder);
    }
    SECTION("a folder without a project") {
        file.chosen = qstring(cs::ui::test::fresh_out_folder("test-open-no-project"));
    }
#ifndef _WIN32
    SECTION("a project.json without read permission") {
        const fs::path folder = copy_of_skeleton("test-open-unreadable");
        fs::permissions(folder / "project.json", fs::perms::none);
        if (std::ifstream(folder / "project.json").good()) {
            SKIP("this user reads a file without read permission (root?)");
        }
        file.chosen = qstring(folder);
    }
#endif

    ModalAnswerer answers({cs::ui::test::accept_as_is()});
    file.trigger(open_item);
    REQUIRE(answers.finish());

    const SeenModal box = only_message_box(answers);
    CHECK(box.title == "Cannot open the project");
    CHECK(box.text_format == Qt::PlainText);
    CHECK(file.window.document() == before);
    CHECK(same_folder(file.window.project_folder(), skeleton));
}

// Acceptance criterion: Save of a new project to a folder that already holds one asks "Replace the
// project?", Cancel the default; Cancel leaves the folder as it was.
TEST_CASE("File menu: Save to a folder that holds a project asks before replacing it", "[ui]") {
    cs::ui::test::require_offscreen();
    const fs::path folder = copy_of_skeleton("test-save-replace");
    const std::string before = read_bytes(folder / "project.json");
    FileMenuWindow file; // a new project, saved nowhere yet
    file.chosen = qstring(folder);

    SECTION("Cancel leaves the folder as it was") {
        ModalAnswerer answers({cs::ui::test::press(QMessageBox::Cancel)});
        file.trigger(QStringLiteral("Save"));
        REQUIRE(answers.finish());

        const SeenModal box = only_message_box(answers);
        CHECK(box.title == "Replace the project?");
        CHECK(box.default_button == QMessageBox::Cancel);
        CHECK(box.text_format == Qt::PlainText);
        CHECK_THAT(box.text, ContainsSubstring(file.chosen.toStdString()));
        CHECK(read_bytes(folder / "project.json") == before);
        CHECK_FALSE(file.window.project_folder().has_value());
    }
    SECTION("Yes replaces it") {
        ModalAnswerer answers({cs::ui::test::press(QMessageBox::Yes)});
        file.trigger(QStringLiteral("Save"));
        REQUIRE(answers.finish());

        CHECK(only_message_box(answers).title == "Replace the project?");
        CHECK(cs::doc::load_project_folder(folder) == cs::doc::Document());
        CHECK(same_folder(file.window.project_folder(), folder));
    }
}

#ifndef _WIN32
// Acceptance criterion: Save's look for a project already in the folder fails when the folder's
// parent has no search permission; the curator gets a warning, where an exception through the
// menu's slot would end the app.
TEST_CASE("File menu: Save to a folder that cannot be looked into shows a warning", "[ui]") {
    cs::ui::test::require_offscreen();
    const fs::path parent = cs::ui::test::fresh_out_folder("test-save-no-search");
    const fs::path folder = parent / "project";
    fs::create_directories(folder);
    const NoSearchPermission locked(parent);
    std::error_code error;
    [[maybe_unused]] const bool found = fs::exists(folder / "project.json", error);
    if (!error) {
        SKIP("this user looks into a folder without search permission (root?)");
    }

    FileMenuWindow file;
    file.chosen = qstring(folder);
    ModalAnswerer answers({cs::ui::test::accept_as_is()});
    CHECK_NOTHROW(file.trigger(QStringLiteral("Save")));
    REQUIRE(answers.finish());

    const SeenModal box = only_message_box(answers);
    CHECK(box.title == "Cannot save the project");
    CHECK(box.text_format == Qt::PlainText);
    CHECK_FALSE(file.window.project_folder().has_value());
}
#endif

// File > New through the menu: guarded like Open and Save, it empties the project and, when nothing
// fails, shows no message.
TEST_CASE("File menu: New empties the project and shows no message", "[ui]") {
    cs::ui::test::require_offscreen();
    FileMenuWindow file;
    file.window.open_project(cs::ui::test::skeleton_folder());
    ModalAnswerer answers;
    file.trigger(QStringLiteral("New"));
    REQUIRE(answers.finish());

    INFO(answers.log());
    CHECK(answers.seen().empty());
    CHECK(file.window.document() == cs::doc::Document());
    CHECK_FALSE(file.window.project_folder().has_value());
}
