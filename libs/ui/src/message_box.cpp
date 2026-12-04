// SPDX-License-Identifier: Apache-2.0

#include "message_box.hpp"

#include <cs/ui/main_window.hpp>

#include <QMessageBox>

namespace cs::ui {

namespace {

QMessageBox::StandardButton show_box(MainWindow& window, QMessageBox::Icon icon,
                                     const QString& title, const QString& text,
                                     QMessageBox::StandardButtons buttons,
                                     QMessageBox::StandardButton default_button) {
    QMessageBox box(icon, title, text, buttons, &window);
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(default_button);
    return static_cast<QMessageBox::StandardButton>(box.exec());
}

} // namespace

void warn(MainWindow& window, const QString& title, const QString& text) {
    show_box(window, QMessageBox::Warning, title, text, QMessageBox::Ok, QMessageBox::Ok);
}

bool ask_yes_or_cancel(MainWindow& window, const QString& title, const QString& text) {
    return show_box(window, QMessageBox::Question, title, text,
                    QMessageBox::Yes | QMessageBox::Cancel,
                    QMessageBox::Cancel) == QMessageBox::Yes;
}

} // namespace cs::ui
