// SPDX-License-Identifier: BSD-2-Clause
#include "issue_arrows.h"

#include "widget_gui_document.h"
#include "widget_occ_view.h"
#include "../gui/gui_document.h"

#include <QApplication>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>

namespace Mayo {
namespace {

// Only a completed mark consumes a number, shared by all documents on the GUI thread.
quint64 nextIssueNumber = 1;
const QColor ink(214, 46, 65);
using Tool = IssueArrows::Tool;

QIcon toolIcon(Tool tool, QColor foreground)
{
    QIcon icon;
    for (auto state : { QIcon::Off, QIcon::On }) {
        QPixmap image(48, 48);
        image.setDevicePixelRatio(2);
        image.fill(Qt::transparent);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(state == QIcon::On ? QColor(Qt::white) : foreground, 2,
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        switch (tool) {
        case Tool::Arrow:
            p.drawLine(4, 20, 20, 4);
            p.drawLine(11, 4, 20, 4);
            p.drawLine(20, 4, 20, 13);
            break;
        case Tool::Circle:
            p.drawEllipse(QRectF(3, 3, 18, 18));
            break;
        case Tool::Rectangle:
            p.drawRect(QRectF(2, 5, 20, 14));
            break;
        case Tool::Draw: {
            QPainterPath path(QPointF(2, 18));
            path.cubicTo(7, 4, 15, -1, 10, 12);
            path.cubicTo(4, 26, 16, 9, 16, 13);
            path.cubicTo(16, 21, 20, 16, 22, 14);
            p.drawPath(path);
            break;
        }
        }
        p.end();
        icon.addPixmap(image, QIcon::Normal, state);
    }
    return icon;
}

void drawOutline(QPainter& p, const QPainterPath& path)
{
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Qt::white, 7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
    p.setPen(QPen(ink, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
}

} // namespace

IssueArrows::IssueArrows(WidgetGuiDocument* owner, QWidget* viewControls)
    : QWidget(owner->view()->widget()), m_owner(owner), m_viewControls(viewControls)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    auto labelFont = font();
    labelFont.setBold(true);
    labelFont.setPixelSize(16);
    setFont(labelFont);
    hide();
    createTools();

    // A sibling of the mouse-transparent overlay, never part of the rendered image.
    m_editor = new QFrame(parentWidget());
    m_editor->hide();
    m_editor->setObjectName("issueEditor");
    m_editor->setAttribute(Qt::WA_NoMousePropagation);
    m_editor->setCursor(Qt::ArrowCursor);
    m_editor->setStyleSheet(
        "#issueEditor{background:palette(window);border:1px solid #89939c;border-radius:6px;}"
        "#issueEditor QLabel{font:600 14px 'Segoe UI';}"
        "#issueEditor QPushButton{font:13px 'Segoe UI';padding:3px 12px;}"
        "#issueEditor QPlainTextEdit{font:14px 'Segoe UI';padding:3px;}");
    auto layout = new QVBoxLayout(m_editor);
    layout->setContentsMargins(10, 8, 10, 10);
    layout->setSpacing(6);
    auto header = new QHBoxLayout;
    m_heading = new QLabel;
    header->addWidget(m_heading, 1);
    auto done = new QPushButton(tr("Done"));
    done->setFocusPolicy(Qt::NoFocus);
    done->setToolTip(tr("Finish editing (Enter). Only Screenshot saves comments to disk."));
    connect(done, &QPushButton::clicked, this, &IssueArrows::finishComment);
    header->addWidget(done);
    layout->addLayout(header);
    m_comment = new QPlainTextEdit;
    m_comment->setObjectName("issueComment");
    m_comment->setPlaceholderText(tr("Add a comment…"));
    m_comment->setToolTip(tr("Enter to finish, Shift+Enter for a new line. Click the number to edit."));
    layout->addWidget(m_comment);
    connect(m_comment, &QPlainTextEdit::textChanged, this, [this] {
        if (m_editIndex >= 0)
            m_marks[m_editIndex].comment = m_comment->toPlainText();
    });

    m_viewControls->installEventFilter(this);
    m_editor->installEventFilter(this);
    m_comment->installEventFilter(this);
}

void IssueArrows::createTools()
{
    m_tools = new QFrame(parentWidget());
    m_tools->hide();
    m_tools->setObjectName("issueTools");
    m_tools->setAttribute(Qt::WA_NoMousePropagation);
    m_tools->setCursor(Qt::ArrowCursor);
    m_tools->setStyleSheet(
        "#issueTools { background:palette(window); border:1px solid palette(mid); border-radius:6px; }"
        "#issueTools QToolButton { font: 13px 'Segoe UI'; padding:5px 8px; border:0; border-radius:4px; }"
        "#issueTools QToolButton:hover { background:palette(midlight); }"
        "#issueTools QToolButton:checked { background:#1569b7; color:white; }"
        "#issueTools QToolButton#finishDrawing:enabled { background:#16754c; color:white; }"
        "#issueTools QToolButton#finishDrawing:hover:enabled { background:#128354; }");
    auto layout = new QHBoxLayout(m_tools);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(3);
    m_group = new QButtonGroup(this);
    auto add = [&](Tool tool, const char* name, const QString& title, const QString& hint) {
        auto btn = new QToolButton(m_tools);
        btn->setObjectName(name);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setCheckable(true);
        btn->setText(title);
        btn->setAccessibleName(title);
        btn->setToolTip(title + "\n" + hint);
        btn->setIconSize({20, 20});
        btn->setIcon(toolIcon(tool, m_tools->palette().color(QPalette::WindowText)));
        m_group->addButton(btn, int(tool));
        layout->addWidget(btn);
        connect(btn, &QToolButton::clicked, this, [this, tool] { selectTool(tool); });
    };
    add(Tool::Arrow, "markArrow", tr("Arrow"), tr("Drag from the number to the issue."));
    add(Tool::Circle, "markCircle", tr("Circle"), tr("Drag from the center to the rim."));
    add(Tool::Rectangle, "markRectangle", tr("Rectangle"), tr("Drag between opposite corners."));
    add(Tool::Draw, "markDraw", tr("Draw"),
        tr("Draw one or more strokes. Enter finishes the drawing.\nBackspace undoes a stroke. Esc cancels the drawing."));
    m_finish = new QToolButton(m_tools);
    m_finish->setObjectName("finishDrawing");
    m_finish->setText(tr("Finish drawing (Enter)"));
    m_finish->setToolTip(tr("Give all strokes one number and add a comment.\nBackspace undoes a stroke. Esc cancels the drawing."));
    m_finish->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(m_finish);
    connect(m_finish, &QToolButton::clicked, this, &IssueArrows::finishDrawing);
}

void IssueArrows::selectTool(Tool tool)
{
    finishComment();
    m_tool = tool;
    m_group->button(int(tool))->setChecked(true);
    parentWidget()->setFocus();
    updateTools();
}

void IssueArrows::updateTools()
{
    const bool pending = !m_strokes.empty();
    emit captureReadyChanged(!m_marks.empty() && !pending);
    if (!m_active)
        return;
    const auto pos = m_viewControls->geometry().bottomLeft() + QPoint(0, 5);
    m_tools->move(pos);
    m_finish->setVisible(m_tool == Tool::Draw);
    m_finish->setEnabled(pending);
    for (auto btn : m_group->buttons()) {
        btn->setEnabled(!pending || btn->isChecked());
        static_cast<QToolButton*>(btn)->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    }
    // Leave the main toolbar and the screenshot control accessible on narrow views.
    if (m_tools->sizeHint().width() + 2 * pos.x() > width()) {
        for (auto btn : m_group->buttons())
            static_cast<QToolButton*>(btn)->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }
    m_tools->adjustSize();
    m_tools->raise();
    positionEditor();
}

QString IssueArrows::markName(const Mark& mark) const
{
    switch (mark.tool) {
    case Tool::Arrow: return tr("Arrow %1").arg(mark.number);
    case Tool::Circle: return tr("Circle %1").arg(mark.number);
    case Tool::Rectangle: return tr("Rectangle %1").arg(mark.number);
    case Tool::Draw: return tr("Drawing %1").arg(mark.number);
    }
    return {};
}

QRectF IssueArrows::badge(const Mark& mark) const
{
    const qreal w = qMax(30., QFontMetricsF(font()).horizontalAdvance(QString::number(mark.number)) + 14.);
    QRectF result(0, 0, w, 30);
    result.moveCenter({qMax(w / 2 + 2, qMin(mark.anchor.x(), width() - w / 2 - 2)),
                       qMax(17., qMin(mark.anchor.y(), height() - 17.))});
    return result;
}

int IssueArrows::badgeAt(const QPoint& pos) const
{
    for (int i = count() - 1; i >= 0; --i) {
        if (badge(m_marks[i]).contains(pos))
            return i;
    }
    return -1;
}

void IssueArrows::editComment(int index)
{
    if (index < 0 || index >= count())
        return;
    finishComment();
    const auto& mark = m_marks[index];
    m_heading->setText(markName(mark));
    m_comment->setAccessibleName(tr("Comment for issue %1").arg(mark.number));
    m_comment->setPlainText(mark.comment);
    m_comment->moveCursor(QTextCursor::End);
    m_editIndex = index;
    positionEditor();
    m_editor->show();
    m_editor->raise();
    m_comment->setFocus(Qt::MouseFocusReason);
}

void IssueArrows::positionEditor()
{
    if (m_editIndex < 0)
        return;
    const auto box = badge(m_marks[m_editIndex]).toAlignedRect();
    // Try both sides of the number and both vertical positions, away from the tip.
    const int w = qMin(286, width());
    const int h = qMin(126, height());
    const QPoint center = box.center();
    const QPoint choices[] = {
        {box.right() + 10, center.y() - 22}, {box.left() - w - 10, center.y() - 22},
        {center.x() - w / 2, box.bottom() + 10}, {center.x() - w / 2, box.top() - h - 10}
    };
    QRect best;
    int bestScore = -1;
    for (auto pos : choices) {
        pos.setX(qBound(0, pos.x(), width() - w));
        pos.setY(qBound(qMin(m_tools->geometry().bottom() + 8, height() - h), pos.y(), height() - h));
        const QRect candidate(pos, QSize(w, h));
        int score = candidate.intersects(box) ? 100 : 0;
        for (const auto& other : m_marks) {
            score += 4 * candidate.intersects(badge(other).toAlignedRect());
            score += candidate.intersects(other.path.controlPointRect().toAlignedRect());
        }
        if (bestScore < 0 || score < bestScore) {
            best = candidate;
            bestScore = score;
        }
    }
    m_editor->setGeometry(best);
}

void IssueArrows::finishComment()
{
    if (m_editIndex < 0)
        return;
    m_editIndex = -1;
    if (m_comment->hasFocus())
        parentWidget()->setFocus();
    m_editor->hide();
    m_comment->clear();
}

QString IssueArrows::feedbackText() const
{
    QString result;
    for (const auto& mark : m_marks) {
        QString comment = mark.comment;
        comment.replace("\n", "\n   ");
        result += QString::number(mark.number) + ". " + comment + "\n";
    }
    return result;
}

void IssueArrows::setActive(bool on)
{
    if (m_active == on)
        return;
    m_active = on;
    auto view = parentWidget();
    m_tools->setVisible(on);
    if (on) {
        setGeometry(view->rect());
        view->installEventFilter(this);
        selectTool(Tool::Arrow);
        view->setCursor(Qt::CrossCursor);
        auto doc = m_owner->guiDocument();
        doc->stopViewCameraAnimation();
        doc->graphicsScene()->highlightAt(-1, -1, doc->v3dView());
        m_owner->view()->redraw();
    }
    else {
        view->removeEventFilter(this);
        view->unsetCursor();
        clear();
    }
}

bool IssueArrows::validDrag() const
{
    if (!m_dragging || !rect().contains(m_drag.p2().toPoint()))
        return false;
    if (m_tool == Tool::Draw) {
        // A closed loop may end exactly where it began.
        const auto bounds = m_stroke.controlPointRect();
        const auto extent = qMax(bounds.width(), bounds.height());
        // Tolerate a little pointer movement when clicking a number to edit.
        if (extent < QApplication::startDragDistance() && m_strokes.empty()
                && badgeAt(m_drag.p1().toPoint()) >= 0)
            return false;
        return extent >= 2;
    }
    if (m_tool == Tool::Rectangle && (qAbs(m_drag.dx()) < 4 || qAbs(m_drag.dy()) < 4))
        return false;
    return m_drag.length() >= qMax(1, QApplication::startDragDistance());
}

IssueArrows::Mark IssueArrows::shapeForDrag() const
{
    Mark mark{m_tool, {}, {}, nextIssueNumber, {}};
    if (m_tool == Tool::Rectangle) {
        const auto box = QRectF(m_drag.p1(), m_drag.p2()).normalized();
        mark.path.addRect(box);
        mark.anchor = box.topLeft();
    }
    else if (m_tool == Tool::Circle) {
        const qreal r = m_drag.length();
        mark.path.addEllipse(m_drag.p1(), r, r);
        mark.anchor = mark.path.pointAtPercent(.625); // Upper left on the rim
    }
    else {
        const auto& line = m_drag;
        const qreal minLength = badge(mark).width() / 2 + 25;
        const QPointF tip = line.p2();
        // Extend short arrows behind the starting point to keep the tip visible.
        QLineF back(tip, line.p1());
        back.setLength(qMax(back.length(), minLength));
        mark.anchor = back.p2();
        QPointF tail = badge(mark).center();
        if (QLineF(tail, tip).length() < minLength - 1) {
            if (qAbs(line.dx()) > qAbs(line.dy()))
                tail.setY(tip.y() + (tip.y() + 40 <= height() - 17 ? 40 : -40));
            else
                tail.setX(tip.x() + (tip.x() + minLength <= width() - badge(mark).width() / 2 - 2
                                     ? minLength : -minLength));
        }
        mark.anchor = tail;
        const QPointF dir = (tip - tail) / QLineF(tail, tip).length();
        const QPointF normal(-dir.y(), dir.x());
        const QPointF base = tip - dir * 20;
        mark.path.moveTo(tail + normal * 2.5);
        mark.path.lineTo(base + normal * 2.5);
        mark.path.lineTo(base + normal * 9);
        mark.path.lineTo(tip);
        mark.path.lineTo(base - normal * 9);
        mark.path.lineTo(base - normal * 2.5);
        mark.path.lineTo(tail - normal * 2.5);
        mark.path.closeSubpath();
    }
    return mark;
}

void IssueArrows::addMark(Mark mark)
{
    mark.number = nextIssueNumber++;
    m_marks.push_back(std::move(mark));
    refresh();
    updateTools();
    editComment(count() - 1);
}

void IssueArrows::extendStroke(const QPoint& point)
{
    if (m_stroke.currentPosition() != point)
        m_stroke.lineTo(point);
}

void IssueArrows::finishDrawing()
{
    if (m_dragging || m_strokes.empty())
        return;
    Mark drawing{Tool::Draw, {}, m_strokes.front().pointAtPercent(0), 0, {}};
    for (const auto& stroke : m_strokes)
        drawing.path.addPath(stroke); // Keep pen lifts disconnected.
    m_strokes.clear();
    addMark(std::move(drawing));
}

void IssueArrows::cancelDrag()
{
    m_dragging = false;
    m_stroke = {};
    refresh();
}

void IssueArrows::undo()
{
    if (!m_dragging) {
        if (!m_strokes.empty())
            m_strokes.pop_back();
        else if (!m_marks.empty()) {
            finishComment();
            m_marks.pop_back();
        }
    }
    cancelDrag();
    updateTools();
}

void IssueArrows::clear()
{
    finishComment();
    m_strokes.clear();
    m_marks.clear();
    cancelDrag();
    updateTools();
}

void IssueArrows::showMenu(const QPoint& pos)
{
    auto menu = new QMenu(parentWidget());
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (!m_strokes.empty()) {
        menu->addAction(tr("Finish drawing\tEnter"), this, &IssueArrows::finishDrawing);
        menu->addAction(tr("Undo stroke\tBackspace"), this, &IssueArrows::undo);
        menu->addAction(tr("Cancel drawing\tEsc"), this, [this] {
            m_strokes.clear();
            refresh();
            updateTools();
        });
    }
    else if (!m_marks.empty()) {
        auto edit = menu->addMenu(tr("Edit comment"));
        for (int i = 0; i < count(); ++i)
            edit->addAction(markName(m_marks[i]), this, [this, i] { editComment(i); });
        menu->addAction(tr("Remove issue %1\tBackspace").arg(lastNumber()), this, &IssueArrows::undo);
        menu->addAction(tr("Clear annotations\tEsc"), this, &IssueArrows::clear);
    }
    if (!menu->isEmpty())
        menu->addSeparator();
    menu->addAction(tr("Exit annotation mode\tA"), this, &IssueArrows::closeRequested);
    menu->popup(parentWidget()->mapToGlobal(pos));
}

bool IssueArrows::eventFilter(QObject* target, QEvent* event)
{
    // Stop unhandled editor keys from bubbling up to the viewport controls.
    if (target == m_editor && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        event->accept();
        return true;
    }
    if (target == m_comment && event->type() == QEvent::FocusOut)
        window()->removeEventFilter(this);
    if (target == m_comment && m_editIndex >= 0 && event->type() == QEvent::FocusIn) {
        // Keyboard grabs take precedence over focus while the mouse is over the 3D view.
        if (QWidget::keyboardGrabber() == parentWidget())
            parentWidget()->releaseKeyboard();
        window()->installEventFilter(this);
    }
    // Some window systems send shortcut probes and keys to the top-level widget.
    // Give those events to the focused editor before a window shortcut can fire.
    if (target == window() && m_editIndex >= 0 && m_comment->hasFocus()) {
        if (event->type() == QEvent::ShortcutOverride) {
            event->accept();
            return true;
        }
        if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
            QCoreApplication::sendEvent(m_comment, event);
            return true;
        }
    }
    if (target == m_comment && m_editIndex >= 0) {
        if (event->type() == QEvent::ShortcutOverride) {
            // QPlainTextEdit handles editing shortcuts itself, including Ctrl+Z.
            event->accept();
            return true;
        }
        if (event->type() == QEvent::KeyPress) {
            const auto key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Escape || ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
                                                && !(key->modifiers() & Qt::ShiftModifier))) {
                if (!key->isAutoRepeat())
                    finishComment();
                return true;
            }
        }
        return false;
    }
    if (target == m_viewControls && m_active
            && (event->type() == QEvent::Move || event->type() == QEvent::Resize)) {
        updateTools();
    }
    if (target != parentWidget())
        return false;
    switch (event->type()) {
    case QEvent::Resize:
        setGeometry(parentWidget()->rect());
        updateTools();
        cancelDrag();
        break;
    case QEvent::Hide:
    case QEvent::WindowDeactivate:
        cancelDrag();
        break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease: {
        auto mouse = static_cast<QMouseEvent*>(event);
        const bool release = event->type() == QEvent::MouseButtonRelease;
        if (!release)
            finishComment();
        if (mouse->button() == Qt::RightButton) {
            if (release && !m_dragging)
                showMenu(mouse->pos());
            return true;
        }
        if (mouse->button() != Qt::LeftButton)
            return m_dragging;
        if (release) {
            if (!m_dragging)
                return true;
            m_drag.setP2(mouse->pos());
            if (m_tool == Tool::Draw)
                extendStroke(mouse->pos());
            if (validDrag()) {
                m_dragging = false;
                if (m_tool == Tool::Draw) {
                    m_strokes.push_back(std::move(m_stroke));
                    refresh();
                    updateTools();
                }
                else {
                    addMark(shapeForDrag());
                }
            }
            else {
                const int edit = m_strokes.empty() && m_drag.length() < QApplication::startDragDistance()
                    ? badgeAt(mouse->pos()) : -1;
                cancelDrag();
                if (edit >= 0)
                    editComment(edit);
            }
        }
        else if (mouse->buttons() == Qt::LeftButton) {
            parentWidget()->setFocus(Qt::MouseFocusReason);
            m_drag = QLineF(mouse->pos(), mouse->pos());
            m_dragging = true;
            if (m_tool == Tool::Draw)
                m_stroke = QPainterPath(mouse->pos());
        }
        return true;
    }
    case QEvent::MouseMove: {
        auto mouse = static_cast<QMouseEvent*>(event);
        if (m_dragging) {
            m_drag.setP2(mouse->pos());
            if (m_tool == Tool::Draw)
                extendStroke(mouse->pos());
            refresh();
        }
        else if (mouse->buttons() & Qt::MiddleButton) {
            return false;
        }
        else {
            const bool edit = m_strokes.empty() && badgeAt(mouse->pos()) >= 0;
            const auto cursor = edit ? Qt::PointingHandCursor : Qt::CrossCursor;
            if (parentWidget()->cursor().shape() != cursor)
                parentWidget()->setCursor(cursor);
        }
        return true;
    }
    case QEvent::Wheel:
        return m_dragging;
    case QEvent::KeyPress: {
        auto key = static_cast<QKeyEvent*>(event);
        if (m_tool == Tool::Draw && (key->key() == Qt::Key_Enter || key->key() == Qt::Key_Return)) {
            if (!key->isAutoRepeat())
                finishDrawing();
            return true;
        }
        if (key->key() == Qt::Key_Escape) {
            if (key->isAutoRepeat())
                return true;
            if (m_dragging || !m_strokes.empty()) {
                m_strokes.clear();
                cancelDrag();
                updateTools();
            }
            else if (!m_marks.empty())
                clear();
            else
                emit closeRequested();
            return true;
        }
        if (key->key() == Qt::Key_Backspace || key->matches(QKeySequence::Undo)) {
            if (!key->isAutoRepeat())
                undo();
            return true;
        }
        break;
    }
    default:
        break;
    }
    return false;
}

void IssueArrows::refresh()
{
    if (m_marks.empty() && m_strokes.empty() && !validDrag()) {
        hide();
        return;
    }
    // A native OCCT surface needs an explicit mask. Hollow shapes must leave
    // the model visible, including inside a closed freehand loop.
    if (!m_owner->view()->supportsWidgetOpacity()) {
        QRegion region;
        QPainterPathStroker pen;
        pen.setWidth(7);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        auto addOutline = [&](const QPainterPath& path) {
            region += QRegion(pen.createStroke(path).toFillPolygon().toPolygon(), Qt::WindingFill);
        };
        auto add = [&](const Mark& mark) {
            if (mark.tool == Tool::Arrow)
                region += QRegion(mark.path.toFillPolygon().toPolygon());
            else
                addOutline(mark.path);
            QPainterPath label;
            label.addRoundedRect(badge(mark), 15, 15);
            region += QRegion(label.toFillPolygon().toPolygon());
        };
        for (const auto& mark : m_marks)
            add(mark);
        for (const auto& stroke : m_strokes)
            addOutline(stroke);
        if (validDrag()) {
            if (m_tool == Tool::Draw)
                addOutline(m_stroke);
            else
                add(shapeForDrag());
        }
        setMask(region);
    }
    show();
    update();
}

void IssueArrows::paintMarks(QPainter& painter, const Mark* preview) const
{
    painter.setRenderHint(QPainter::Antialiasing);
    const QPen border(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    auto drawBody = [&](const Mark& mark) {
        if (mark.tool == Tool::Arrow) {
            painter.setPen(border);
            painter.setBrush(ink);
            painter.drawPath(mark.path);
        }
        else {
            drawOutline(painter, mark.path);
        }
    };
    auto drawBadge = [&](const Mark& mark) {
        const auto box = badge(mark);
        painter.setPen(border);
        painter.setBrush(ink);
        painter.drawRoundedRect(box, 15, 15);
        painter.setPen(Qt::white);
        painter.drawText(box, Qt::AlignCenter, QString::number(mark.number));
    };
    for (const auto& mark : m_marks)
        drawBody(mark);
    if (preview)
        drawBody(*preview);
    // Labels remain legible when a new outline crosses an older number.
    for (const auto& mark : m_marks)
        drawBadge(mark);
    if (preview)
        drawBadge(*preview);
}

void IssueArrows::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    if (validDrag() && m_tool != Tool::Draw) {
        const auto preview = shapeForDrag();
        paintMarks(painter, &preview);
    }
    else {
        paintMarks(painter);
        for (const auto& stroke : m_strokes)
            drawOutline(painter, stroke);
        if (validDrag())
            drawOutline(painter, m_stroke);
    }
}

void IssueArrows::drawOnImage(QImage& image, bool keepRatio) const
{
    if (m_marks.empty() || size().isEmpty())
        return;
    QPainter painter(&image);
    painter.setFont(font());
    if (keepRatio) {
        // OCCT centers the projection and scales it by the shorter side.
        const double s = double(qMin(image.width(), image.height())) / qMin(width(), height());
        painter.translate((image.width() - width() * s) / 2, (image.height() - height() * s) / 2);
        painter.scale(s, s);
    }
    else {
        painter.scale(double(image.width()) / width(), double(image.height()) / height());
    }
    paintMarks(painter);
}

} // namespace Mayo
