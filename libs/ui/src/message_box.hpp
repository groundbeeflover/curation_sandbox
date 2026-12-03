// SPDX-License-Identifier: Apache-2.0
//
// Message boxes that show their text as written. Their texts quote project files, manifests and
// names from the file system, which are hostile (CLAUDE.md): QMessageBox's static helpers use
// Qt::AutoText, which reads markup in such a text as rich text, loading an <img> source (on
// Windows from a network share) and opening links. Every box here is Qt::PlainText, modal on the
// window.
#pragma once

#include <QString>

namespace cs::ui {

class MainWindow;

// A warning with one button, OK.
void warn(MainWindow& window, const QString& title, const QString& text);

// A question with Yes and Cancel, Cancel the default. True when the curator chose Yes.
[[nodiscard]] bool ask_yes_or_cancel(MainWindow& window, const QString& title, const QString& text);

} // namespace cs::ui
