// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <QTimer>
#include <QToolButton>

class QLabel;

namespace Mayo {
class WidgetGuiDocument;

class IssueScreenshotButton : public QToolButton {
    Q_OBJECT
public:
    IssueScreenshotButton(WidgetGuiDocument* owner, QWidget* parent);

private:
    QString folder() const;
    QString fileStem() const;
    void saveScreenshot();
    void showConfirmation(const QString& imagePath);
    void reportError(const QString& message);

    WidgetGuiDocument* m_owner;
    QString m_customFolder;
    QLabel* m_confirmation;
    QTimer m_confirmationTimer;
};

} // namespace Mayo
