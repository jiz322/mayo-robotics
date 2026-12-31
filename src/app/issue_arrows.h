// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <QLineF>
#include <QPainterPath>
#include <QWidget>
#include <vector>

class QButtonGroup;
class QLabel;
class QPlainTextEdit;
class QToolButton;

namespace Mayo {

class WidgetGuiDocument;

// Each completed screen annotation belongs to one view and has one issue number.
class IssueArrows : public QWidget {
    Q_OBJECT
public:
    enum class Tool { Arrow, Circle, Rectangle, Draw };

    IssueArrows(WidgetGuiDocument* owner, QWidget* viewControls);
    void setActive(bool on);
    int count() const { return int(m_marks.size()); }
    quint64 firstNumber() const { return m_marks.empty() ? 0 : m_marks.front().number; }
    quint64 lastNumber() const { return m_marks.empty() ? 0 : m_marks.back().number; }
    void drawOnImage(QImage& image, bool keepRatio) const;
    QString feedbackText() const;
    void finishComment();

signals:
    void closeRequested();
    void captureReadyChanged(bool ready);

private:
    struct Mark {
        Tool tool;
        QPainterPath path;
        QPointF anchor;
        quint64 number;
        QString comment;
    };
    bool eventFilter(QObject* target, QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void createTools();
    void updateTools();
    void selectTool(Tool tool);
    void refresh();
    bool validDrag() const;
    void cancelDrag();
    void undo();
    void clear();
    void showMenu(const QPoint& pos);
    Mark shapeForDrag() const;
    void addMark(Mark mark);
    void extendStroke(const QPoint& point);
    void finishDrawing();
    QString markName(const Mark& mark) const;
    QRectF badge(const Mark& mark) const;
    void paintMarks(QPainter& painter, const Mark* preview = nullptr) const;
    int badgeAt(const QPoint& pos) const;
    void editComment(int index);
    void positionEditor();

    WidgetGuiDocument* m_owner;
    QWidget* m_viewControls;
    QWidget* m_tools;
    QButtonGroup* m_group;
    QToolButton* m_finish;
    QWidget* m_editor;
    QLabel* m_heading;
    QPlainTextEdit* m_comment;
    int m_editIndex = -1;
    bool m_active = false;
    bool m_dragging = false;
    Tool m_tool = Tool::Arrow;
    QLineF m_drag;
    QPainterPath m_stroke;
    std::vector<QPainterPath> m_strokes;
    std::vector<Mark> m_marks;
};

} // namespace Mayo
