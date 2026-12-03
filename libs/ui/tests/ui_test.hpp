// SPDX-License-Identifier: Apache-2.0
#pragma once

// What the ui tests of the shell (issue #82) share: the platform check, the folders, reading menus
// as text, finding inspector pages in the dock, answering modal dialogs and message boxes, and
// making the application's window or GPU context, which skip without a Vulkan device and fail
// without one under CS_REQUIRE_GPU.
//
// Only one cs::gpu::Device (so one GpuContext, one window from make_main_window) may be alive at a
// time: every test scopes its window or context so that they never overlap.

#include "viewport/gpu_context.hpp"
#include "viewport/viewport.hpp"

#include <cs/gpu/device.hpp>
#include <cs/ui/main_window.hpp>

#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDockWidget>
#include <QGuiApplication>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSize>
#include <QStatusBar>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cs::ui::test {

// ---- Platform and environment ------------------------------------------------------------------

// CS_REQUIRE_GPU set, not empty and not "0": gpu's one reading of it (cs/gpu/device.hpp), rather
// than ui's code under test.
inline bool require_gpu_env() {
    return gpu::gpu_required();
}

// The headless tests need QT_QPA_PLATFORM=offscreen. On another platform they skip, saying why;
// under CS_REQUIRE_GPU (CI, /ship) they fail instead, since a green job must mean the tests ran
// (ADR 0010).
inline void require_offscreen() {
    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("offscreen")) {
        return;
    }
    if (require_gpu_env()) {
        FAIL("drives the shell headless, which needs QT_QPA_PLATFORM=offscreen, and CS_REQUIRE_GPU "
             "requires every test to run; the platform is "
             << platform.toStdString());
    }
    SKIP("drives the shell headless, which needs QT_QPA_PLATFORM=offscreen; the platform is "
         << platform.toStdString());
}

// The value of an environment variable, or nothing when it is unset. MSVC deprecates getenv, so
// Windows reads through _dupenv_s.
inline std::optional<std::string> read_env(const char* name) {
#ifdef _WIN32
    char* value = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&value, &size, name) != 0 || value == nullptr) {
        return std::nullopt;
    }
    std::string result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    if (value == nullptr) {
        return std::nullopt;
    }
    return std::string(value);
#endif
}

// Sets (or, with nothing, unsets) an environment variable for one scope, and restores it.
class ScopedEnv {
  public:
    ScopedEnv(std::string name, const std::optional<std::string>& value)
        : name_(std::move(name)), previous_(read_env(name_.c_str())) {
        write(value);
    }
    ~ScopedEnv() { write(previous_); }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

  private:
    void write(const std::optional<std::string>& value) const {
#ifdef _WIN32
        _putenv_s(name_.c_str(), value ? value->c_str() : "");
#else
        if (value) {
            setenv(name_.c_str(), value->c_str(), 1);
        } else {
            unsetenv(name_.c_str());
        }
#endif
    }

    std::string name_;
    std::optional<std::string> previous_;
};

// ---- Folders -----------------------------------------------------------------------------------

inline std::filesystem::path skeleton_folder() {
    return std::filesystem::path(CS_SOURCE_DIR) / "tests" / "scenes" / "skeleton";
}

// build/<preset>/ui-out/, created.
inline std::filesystem::path ui_out_dir() {
    const std::filesystem::path dir(CS_UI_OUT_DIR);
    std::filesystem::create_directories(dir);
    return dir;
}

// An empty folder of ui-out/ for one test.
inline std::filesystem::path fresh_out_folder(const std::string& name) {
    const std::filesystem::path dir = ui_out_dir() / name;
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

// ---- Menus as text -----------------------------------------------------------------------------

// An action's text as a reader sees it: without the '&' of a mnemonic ("&&" is a literal '&'),
// without a shortcut after a tab, and with "..." written as the ellipsis character.
inline QString plain_text(const QString& text) {
    QString out;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == QLatin1Char('\t')) {
            break;
        }
        if (c == QLatin1Char('&')) {
            if (i + 1 < text.size() && text[i + 1] == QLatin1Char('&')) {
                out += QLatin1Char('&');
                ++i;
            }
            continue;
        }
        out += c;
    }
    out.replace(QStringLiteral("..."), QString(QChar(0x2026)));
    return out;
}

// A menu's items in order, separators as "---".
inline QStringList menu_items(const QMenu& menu) {
    QStringList items;
    for (const QAction* action : menu.actions()) {
        items << (action->isSeparator() ? QStringLiteral("---") : plain_text(action->text()));
    }
    return items;
}

struct MenuLayout {
    QString title;
    QStringList items;
    bool operator==(const MenuLayout&) const = default;
};

// The menu bar as text, left to right.
inline std::vector<MenuLayout> menu_bar_layout(QMainWindow& window) {
    std::vector<MenuLayout> layout;
    for (const QAction* action : window.menuBar()->actions()) {
        MenuLayout menu{plain_text(action->text()), {}};
        if (const QMenu* m = action->menu()) {
            menu.items = menu_items(*m);
        }
        layout.push_back(std::move(menu));
    }
    return layout;
}

inline std::string to_string(const std::vector<MenuLayout>& layout) {
    std::string text;
    for (const MenuLayout& menu : layout) {
        text += menu.title.toStdString() + ": " +
                menu.items.join(QStringLiteral(", ")).toStdString() + "\n";
    }
    return text;
}

// The menu bar's menu with this title (mnemonics ignored), or null.
inline QMenu* find_menu(QMainWindow& window, const QString& title) {
    for (QAction* action : window.menuBar()->actions()) {
        if (plain_text(action->text()) == title && action->menu() != nullptr) {
            return action->menu();
        }
    }
    return nullptr;
}

// ---- The inspector dock ------------------------------------------------------------------------

inline QDockWidget* inspector_dock(QMainWindow& window) {
    return window.findChild<QDockWidget*>(QStringLiteral("inspector"));
}

// The order in which the dock shows these pages, read from the widget tree without assuming how
// the dock lays them out (a tool box, tabs, a column of group boxes): the pages' lowest common
// ancestor holds each page, or a wrapper of it, at some index of its layout (or of its children
// when it has no layout); the indices, in that order, must increase. Returns the index of each page
// below that ancestor, or fails when a page is not in the dock.
inline std::vector<int> positions_in_dock(QDockWidget& dock, const std::vector<QWidget*>& pages) {
    for (QWidget* page : pages) {
        REQUIRE(page != nullptr);
        INFO("every inspector page is a descendant of the dock");
        REQUIRE(dock.isAncestorOf(page));
    }
    if (pages.size() < 2) {
        return std::vector<int>(pages.size(), 0);
    }
    // The lowest ancestor of the first page (the page's parent upwards) that holds all the others.
    QWidget* common = pages.front()->parentWidget();
    const auto holds_all = [&](QWidget* candidate) {
        for (QWidget* page : pages) {
            if (!candidate->isAncestorOf(page)) {
                return false;
            }
        }
        return true;
    };
    while (common != nullptr && !holds_all(common)) {
        common = common->parentWidget();
    }
    REQUIRE(common != nullptr);
    std::vector<int> positions;
    for (QWidget* page : pages) {
        QWidget* child = page;
        while (child->parentWidget() != common) {
            child = child->parentWidget();
        }
        int index = common->layout() != nullptr ? common->layout()->indexOf(child) : -1;
        if (index < 0) {
            index = static_cast<int>(common->children().indexOf(child));
        }
        positions.push_back(index);
    }
    return positions;
}

// ---- The status bar ----------------------------------------------------------------------------

// A label of the status bar shows exactly this text.
inline bool status_bar_shows(QMainWindow& window, const QString& text) {
    for (const QLabel* label : window.statusBar()->findChildren<QLabel*>()) {
        if (label->text() == text) {
            return true;
        }
    }
    return false;
}

// ---- Modal dialogs and message boxes -----------------------------------------------------------

// How long a test waits for the modals it expects to be answered and closed.
inline constexpr int modal_timeout_ms = 20000;

// A modal widget as it was when it was answered.
struct SeenModal {
    std::string class_name;
    std::string object_name;
    std::string title; // the window title
    bool message_box = false;
    std::string text; // a message box's text and informative text
    Qt::TextFormat text_format = Qt::AutoText;
    QMessageBox::StandardButton default_button = QMessageBox::NoButton;
    bool unexpected = false; // beyond the answers given: rejected unread
};

inline std::string describe(const SeenModal& seen) {
    return seen.class_name + " \"" + seen.object_name + "\" titled \"" + seen.title + "\"" +
           (seen.message_box ? " saying \"" + seen.text + "\"" : std::string()) +
           (seen.unexpected ? " (unexpected)" : "");
}

inline SeenModal describe_modal(QWidget& modal) {
    SeenModal seen;
    seen.class_name = modal.metaObject()->className();
    seen.object_name = modal.objectName().toStdString();
    seen.title = modal.windowTitle().toStdString();
    if (const auto* box = qobject_cast<QMessageBox*>(&modal)) {
        seen.message_box = true;
        seen.text = (box->text() + box->informativeText()).toStdString();
        seen.text_format = box->textFormat();
        if (box->defaultButton() != nullptr) {
            seen.default_button = box->standardButton(box->defaultButton());
        }
    }
    return seen;
}

// Accepts or rejects a modal still open; one an answer already closed (by pressing a button) is
// left alone.
inline void close_modal(QWidget& modal, bool accept) {
    if (!modal.isVisible()) {
        return;
    }
    if (auto* dialog = qobject_cast<QDialog*>(&modal)) {
        if (accept) {
            dialog->accept();
        } else {
            dialog->reject();
        }
    } else {
        modal.close();
    }
}

// Reads what a test needs from a modal widget and fills it in; returns true to accept it, false to
// reject it. Never asserts: it runs inside the modal's event loop.
using Answer = std::function<bool(QWidget& modal)>;

// Answers the modal widgets that open while it lives, in order: the first with answers[0], the
// next with answers[1], and any beyond them by rejecting it, marked unexpected, so that a test
// never hangs on a modal it did not expect. A timer polls QApplication::activeModalWidget(), so
// it answers a dialog run by exec() (inside trigger()) and one opened by open() (in finish()).
// The modal is accepted or rejected from a queued call, after the answer has returned, so that a
// message box the dialog's accept() opens is answered in turn.
class ModalAnswerer {
  public:
    explicit ModalAnswerer(std::vector<Answer> answers = {}) : state_(std::make_shared<State>()) {
        state_->answers = std::move(answers);
        timer_.setInterval(5);
        QObject::connect(&timer_, &QTimer::timeout, [state = state_] { poll(state); });
        timer_.start();
    }
    ~ModalAnswerer() {
        timer_.stop();
        close_open_modals();
    }
    ModalAnswerer(const ModalAnswerer&) = delete;
    ModalAnswerer& operator=(const ModalAnswerer&) = delete;
    ModalAnswerer(ModalAnswerer&&) = delete;
    ModalAnswerer& operator=(ModalAnswerer&&) = delete;

    // Waits until every answer has been given and no modal is open; then stops answering, and
    // rejects any modal still open. True when every answer was given and none had to be closed.
    bool finish(int timeout_ms = modal_timeout_ms) {
        const bool answered = QTest::qWaitFor(
            [this] {
                return state_->used >= state_->answers.size() &&
                       QApplication::activeModalWidget() == nullptr;
            },
            timeout_ms);
        timer_.stop();
        const bool left_open = close_open_modals();
        return answered && !left_open;
    }

    [[nodiscard]] const std::vector<SeenModal>& seen() const { return state_->seen; }

    [[nodiscard]] std::size_t unexpected() const {
        return static_cast<std::size_t>(
            std::count_if(state_->seen.begin(), state_->seen.end(),
                          [](const SeenModal& s) { return s.unexpected; }));
    }

    // The first message box answered, if any.
    [[nodiscard]] std::optional<SeenModal> message_box() const {
        const auto it = std::find_if(state_->seen.begin(), state_->seen.end(),
                                     [](const SeenModal& s) { return s.message_box; });
        return it == state_->seen.end() ? std::nullopt : std::optional<SeenModal>(*it);
    }

    [[nodiscard]] std::string log() const {
        std::string text;
        for (const SeenModal& seen : state_->seen) {
            text += describe(seen) + "\n";
        }
        return text.empty() ? "(no modal)" : text;
    }

  private:
    struct State {
        std::vector<Answer> answers;
        std::size_t used = 0;
        std::vector<SeenModal> seen;
        std::vector<QPointer<QWidget>> closing; // answered, their close queued
    };

    static void poll(const std::shared_ptr<State>& state) {
        QWidget* modal = QApplication::activeModalWidget();
        if (modal == nullptr || !modal->isVisible()) {
            return;
        }
        for (const QPointer<QWidget>& closing : state->closing) {
            if (closing == modal) {
                return;
            }
        }
        SeenModal seen = describe_modal(*modal);
        bool accept = false;
        if (state->used < state->answers.size()) {
            accept = state->answers[state->used](*modal);
        } else {
            seen.unexpected = true;
        }
        ++state->used;
        state->seen.push_back(std::move(seen));
        state->closing.emplace_back(modal);
        const QPointer<QWidget> target(modal);
        QTimer::singleShot(0, modal, [state, target, accept] {
            if (target.isNull()) {
                return;
            }
            std::erase_if(state->closing,
                          [&](const QPointer<QWidget>& widget) { return widget == target; });
            close_modal(*target, accept);
        });
    }

    // Rejects every modal still open, recording each as unexpected. True when there was one.
    bool close_open_modals() {
        bool any = false;
        for (int i = 0; i < 16; ++i) {
            QWidget* modal = QApplication::activeModalWidget();
            if (modal == nullptr) {
                break;
            }
            any = true;
            SeenModal seen = describe_modal(*modal);
            seen.unexpected = true;
            state_->seen.push_back(std::move(seen));
            close_modal(*modal, false);
            QApplication::processEvents();
        }
        return any;
    }

    std::shared_ptr<State> state_;
    QTimer timer_;
};

// Accepts a message box (or any modal) as it is.
inline Answer accept_as_is() {
    return [](QWidget&) { return true; };
}

// Presses one of a message box's buttons, as the curator would, from a queued call after the
// answer has returned (ModalAnswerer's close then finds the box closed). A modal that is not a
// message box, or has no such button, is rejected.
inline Answer press(QMessageBox::StandardButton button) {
    return [button](QWidget& modal) {
        const auto* box = qobject_cast<QMessageBox*>(&modal);
        if (QAbstractButton* pressed = box != nullptr ? box->button(button) : nullptr) {
            QTimer::singleShot(0, pressed, &QAbstractButton::click);
        }
        return false;
    };
}

// ---- The application's window and GPU ----------------------------------------------------------

// make_main_window(), with a viewport: the test skips without one (no Vulkan device), or fails
// when CS_REQUIRE_GPU asks for a device.
inline std::unique_ptr<MainWindow> make_shell() {
    std::unique_ptr<MainWindow> window;
    try {
        window = make_main_window();
    } catch (const std::exception& e) {
        FAIL("make_main_window() threw: " << e.what());
    }
    REQUIRE(window != nullptr);
    if (window->viewport() == nullptr) {
        if (require_gpu_env()) {
            FAIL("the window has no viewport, and CS_REQUIRE_GPU requires one: "
                 << window->viewport_problem().toStdString());
        } else {
            SKIP("no viewport (no Vulkan device): " << window->viewport_problem().toStdString());
        }
    }
    REQUIRE(window->gpu() != nullptr);
    return window;
}

// A headless GpuContext of the application, or skip (no device) or fail (CS_REQUIRE_GPU).
inline std::unique_ptr<GpuContext> make_headless_gpu() {
    std::unique_ptr<GpuContext> gpu;
    QString problem;
    try {
        gpu = make_app_gpu_context(true, problem);
    } catch (const std::exception& e) {
        FAIL("make_app_gpu_context(headless) threw: " << e.what());
    }
    if (gpu == nullptr) {
        if (require_gpu_env()) {
            FAIL("no Vulkan device, and CS_REQUIRE_GPU requires one: " << problem.toStdString());
        } else {
            SKIP("no Vulkan device: " << problem.toStdString());
        }
    }
    return gpu;
}

// Zero validation messages (ADR 0011, point 8). In a debug build the claim needs the layer: with
// it off, this fails rather than passing on a run that could not have seen a message. Release
// builds run without the layer, so there the status need only say what the context knows.
inline void require_no_validation_messages(const GpuContext& gpu, const QString& status) {
#ifndef NDEBUG
    INFO("a debug build claims zero validation messages only with the validation layer on");
    REQUIRE(gpu.validation_active());
    REQUIRE(gpu.validation_messages() == 0);
    REQUIRE(status == QStringLiteral("validation: 0"));
#else
    CHECK(status == validation_status_text(gpu.validation_active(), gpu.validation_messages()));
    if (gpu.validation_active()) {
        CHECK(gpu.validation_messages() == 0);
    }
#endif
}

inline void require_no_validation_messages(MainWindow& window) {
    REQUIRE(window.gpu() != nullptr);
    require_no_validation_messages(*window.gpu(), window.validation_status());
}

inline std::string to_string(const QSize& size) {
    return std::to_string(size.width()) + " x " + std::to_string(size.height());
}

// The viewport's size in device pixels: its logical size times its device pixel ratio.
inline QSize device_size(const Viewport& viewport) {
    return viewport.size() * viewport.devicePixelRatioF();
}

} // namespace cs::ui::test
