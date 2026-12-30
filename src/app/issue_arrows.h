// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <QLineF>
#include <QWidget>
#include <vector>

class QLabel;
class QPlainTextEdit;

namespace Mayo {

class WidgetGuiDocument;

// Screen annotations belong to this view only. They never enter the CAD scene.
class IssueArrows : public QWidget {
    Q_OBJECT
public:
    explicit IssueArrows(WidgetGuiDocument* owner);
    void setActive(bool on);
    int count() const { return int(m_arrows.size()); }
    // Numbers increase on append and undo only removes from the end.
    quint64 firstNumber() const { return m_arrows.empty() ? 0 : m_arrows.front().number; }
    quint64 lastNumber() const { return m_arrows.empty() ? 0 : m_arrows.back().number; }
    void drawOnImage(QImage& image, bool keepRatio) const;
    QString feedbackText() const;
    void finishComment();

signals:
    void closeRequested();
    void hasArrowsChanged(bool hasArrows);

private:
    struct Arrow {
        QLineF line;
        quint64 number;
        QString comment;
    };
    bool eventFilter(QObject* target, QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void refresh();
    bool validDrag() const;
    void cancelDrag();
    void undo();
    void clear();
    void showMenu(const QPoint& pos);
    int badgeAt(const QPoint& pos) const;
    void editComment(int index);
    void positionEditor();

    WidgetGuiDocument* m_owner;
    QWidget* m_editor;
    QLabel* m_heading;
    QPlainTextEdit* m_comment;
    int m_editIndex = -1;
    bool m_active = false;
    bool m_dragging = false;
    QLineF m_drag;
    std::vector<Arrow> m_arrows;
};

} // namespace Mayo
