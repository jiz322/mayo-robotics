// SPDX-License-Identifier: BSD-2-Clause
#include "issue_arrows.h"

#include "widget_gui_document.h"
#include "widget_occ_view.h"
#include "../gui/gui_document.h"

#include <QApplication>
#include <QBoxLayout>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>

namespace Mayo {
namespace {

// Shared by all documents on the GUI thread. Only a completed drag consumes a number.
quint64 nextIssueNumber = 1;

struct ArrowShape {
    QPainterPath body;
    QRectF badge;
    QString label;
};

ArrowShape shapeFor(const QLineF& line, quint64 number, const QSize& size, const QFont& font)
{
    ArrowShape shape;
    shape.label = QString::number(number);
    const qreal width = qMax(30., QFontMetricsF(font).horizontalAdvance(shape.label) + 14.);
    const QPointF tip = line.p2();
    // Extend short arrows behind the mouse-down point so the badge never
    // covers the tip. At an edge, move the badge along the available margin.
    const qreal minLength = width / 2 + 25;
    QLineF back(tip, line.p1());
    back.setLength(qMax(back.length(), minLength));
    QPointF tail = back.p2();
    const qreal inset = width / 2 + 2;
    tail.setX(qMax(inset, qMin(tail.x(), size.width() - inset)));
    tail.setY(qMax(17., qMin(tail.y(), size.height() - 17.)));
    if (QLineF(tail, tip).length() < minLength - 1) {
        if (qAbs(line.dx()) > qAbs(line.dy()))
            tail.setY(tip.y() + (tip.y() + 40 <= size.height() - 17 ? 40 : -40));
        else
            tail.setX(tip.x() + (tip.x() + minLength <= size.width() - inset ? minLength : -minLength));
    }
    shape.badge = QRectF(0, 0, width, 30);
    shape.badge.moveCenter(tail);

    const QPointF dir = (tip - tail) / QLineF(tail, tip).length();
    const QPointF normal(-dir.y(), dir.x());
    const QPointF base = tip - dir * 20;
    shape.body.moveTo(tail + normal * 2.5);
    shape.body.lineTo(base + normal * 2.5);
    shape.body.lineTo(base + normal * 9);
    shape.body.lineTo(tip);
    shape.body.lineTo(base - normal * 9);
    shape.body.lineTo(base - normal * 2.5);
    shape.body.lineTo(tail - normal * 2.5);
    shape.body.closeSubpath();

    return shape;
}

void drawArrow(QPainter& painter, const ArrowShape& shape)
{
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(QColor(214, 46, 65));
    painter.drawPath(shape.body);
    painter.drawRoundedRect(shape.badge, 15, 15);
    painter.setPen(Qt::white);
    painter.drawText(shape.badge, Qt::AlignCenter, shape.label);
}

} // namespace

IssueArrows::IssueArrows(WidgetGuiDocument* owner)
    : QWidget(owner->view()->widget()), m_owner(owner)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    auto labelFont = font();
    labelFont.setBold(true);
    labelFont.setPixelSize(16);
    setFont(labelFont);
    hide();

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
    m_comment->setToolTip(tr("Enter to finish, Shift+Enter for a new line. Click the arrow number to edit."));
    m_comment->installEventFilter(this);
    layout->addWidget(m_comment);
    connect(m_comment, &QPlainTextEdit::textChanged, this, [this] {
        if (m_editIndex >= 0)
            m_arrows[m_editIndex].comment = m_comment->toPlainText();
    });
}

int IssueArrows::badgeAt(const QPoint& pos) const
{
    for (int i = count() - 1; i >= 0; --i) {
        const auto& arrow = m_arrows[i];
        if (shapeFor(arrow.line, arrow.number, size(), font()).badge.contains(pos))
            return i;
    }
    return -1;
}

void IssueArrows::editComment(int index)
{
    if (index < 0 || index >= count())
        return;
    finishComment();
    const auto& arrow = m_arrows[index];
    m_heading->setText(tr("Arrow %1").arg(arrow.number));
    m_comment->setAccessibleName(tr("Comment for arrow %1").arg(arrow.number));
    m_comment->setPlainText(arrow.comment);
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
    const auto& arrow = m_arrows[m_editIndex];
    const auto badge = shapeFor(arrow.line, arrow.number, size(), font()).badge.toAlignedRect();
    // Try both sides of the number and both vertical positions, away from the tip.
    const int w = qMin(286, width());
    const int h = qMin(126, height());
    const QPoint center = badge.center();
    const QPoint choices[] = {
        {badge.right() + 10, center.y() - 22}, {badge.left() - w - 10, center.y() - 22},
        {center.x() - w / 2, badge.bottom() + 10}, {center.x() - w / 2, badge.top() - h - 10}
    };
    QRect best;
    int bestScore = -1;
    for (auto pos : choices) {
        pos.setX(qBound(0, pos.x(), width() - w));
        pos.setY(qBound(qMin(58, height() - h), pos.y(), height() - h));
        const QRect candidate(pos, QSize(w, h));
        int score = candidate.intersects(badge) ? 100 : 0;
        for (const auto& other : m_arrows) {
            score += 4 * candidate.contains(other.line.p2().toPoint());
            score += 2 * candidate.contains(other.line.p1().toPoint());
            score += candidate.contains(other.line.pointAt(.5).toPoint());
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
    for (const auto& arrow : m_arrows) {
        QString comment = arrow.comment;
        comment.replace("\n", "\n   ");
        result += QString::number(arrow.number) + ". " + comment + "\n";
    }
    return result;
}

void IssueArrows::setActive(bool on)
{
    if (m_active == on)
        return;
    m_active = on;
    auto view = parentWidget();
    if (on) {
        setGeometry(view->rect());
        view->installEventFilter(this);
        view->setFocus();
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
    return m_dragging && rect().contains(m_drag.p2().toPoint())
        && m_drag.length() >= qMax(1, QApplication::startDragDistance());
}

void IssueArrows::cancelDrag()
{
    m_dragging = false;
    refresh();
}

void IssueArrows::undo()
{
    if (!m_dragging && !m_arrows.empty()) {
        finishComment();
        m_arrows.pop_back();
        if (m_arrows.empty())
            emit hasArrowsChanged(false);
    }
    cancelDrag();
}

void IssueArrows::clear()
{
    finishComment();
    if (!m_arrows.empty()) {
        m_arrows.clear();
        emit hasArrowsChanged(false);
    }
    cancelDrag();
}

void IssueArrows::showMenu(const QPoint& pos)
{
    auto menu = new QMenu(parentWidget());
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (!m_arrows.empty()) {
        // This also makes overlapping badges individually accessible.
        auto edit = menu->addMenu(tr("Edit comment"));
        for (int i = 0; i < count(); ++i)
            edit->addAction(tr("Arrow %1").arg(m_arrows[i].number), this, [this, i] { editComment(i); });
        menu->addAction(tr("Remove arrow %1\tBackspace").arg(lastNumber()), this, &IssueArrows::undo);
        menu->addAction(tr("Clear arrows\tEsc"), this, &IssueArrows::clear);
        menu->addSeparator();
    }
    menu->addAction(tr("Exit arrow mode\tA"), this, &IssueArrows::closeRequested);
    menu->popup(parentWidget()->mapToGlobal(pos));
}

bool IssueArrows::eventFilter(QObject* target, QEvent* event)
{
    if (target == m_comment && m_editIndex >= 0) {
        if (event->type() == QEvent::ShortcutOverride) {
            // Letters such as A, M and F are text while the editor has focus.
            const auto key = static_cast<QKeyEvent*>(event);
            if (!(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
                event->accept();
                return true;
            }
        }
        if (event->type() == QEvent::KeyPress) {
            const auto key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Escape || ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
                                                && !(key->modifiers() & Qt::ShiftModifier))) {
                finishComment();
                return true;
            }
        }
        return false;
    }
    if (target != parentWidget())
        return false;
    switch (event->type()) {
    case QEvent::Resize:
        setGeometry(parentWidget()->rect());
        positionEditor();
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
            m_drag.setP2(mouse->pos());
            int edit = -1;
            if (validDrag()) {
                m_arrows.push_back({m_drag, nextIssueNumber++, {}});
                edit = count() - 1;
                if (m_arrows.size() == 1)
                    emit hasArrowsChanged(true);
            }
            else if (m_dragging && m_drag.length() < QApplication::startDragDistance()) {
                edit = badgeAt(mouse->pos());
            }
            cancelDrag();
            if (edit >= 0)
                editComment(edit);
        }
        else if (mouse->buttons() == Qt::LeftButton) {
            parentWidget()->setFocus(Qt::MouseFocusReason);
            m_drag = QLineF(mouse->pos(), mouse->pos());
            m_dragging = true;
        }
        return true;
    }
    case QEvent::MouseMove: {
        auto mouse = static_cast<QMouseEvent*>(event);
        if (m_dragging) {
            m_drag.setP2(mouse->pos());
            refresh();
        }
        else if (mouse->buttons() & Qt::MiddleButton) {
            return false;
        }
        else {
            const auto cursor = badgeAt(mouse->pos()) >= 0 ? Qt::PointingHandCursor : Qt::CrossCursor;
            if (parentWidget()->cursor().shape() != cursor)
                parentWidget()->setCursor(cursor);
        }
        return true;
    }
    case QEvent::Wheel:
        return m_dragging;
    case QEvent::KeyPress: {
        auto key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            if (key->isAutoRepeat())
                return true;
            if (m_dragging)
                cancelDrag();
            else if (!m_arrows.empty())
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
    if (m_arrows.empty() && !validDrag()) {
        hide();
        return;
    }
    // The native OCCT fallback paints directly to the screen. Only cover the
    // arrow silhouettes there. QOpenGLWidget blends this overlay normally.
    if (!m_owner->view()->supportsWidgetOpacity()) {
        QRegion region;
        auto add = [&](const QLineF& line, quint64 number) {
            const auto shape = shapeFor(line, number, size(), font());
            region += QRegion(shape.body.toFillPolygon().toPolygon());
            QPainterPath badge;
            badge.addRoundedRect(shape.badge, 15, 15);
            region += QRegion(badge.toFillPolygon().toPolygon());
        };
        for (const auto& arrow : m_arrows)
            add(arrow.line, arrow.number);
        if (validDrag())
            add(m_drag, nextIssueNumber);
        setMask(region);
    }
    show();
    update();
}

void IssueArrows::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    for (const auto& arrow : m_arrows)
        drawArrow(painter, shapeFor(arrow.line, arrow.number, size(), font()));
    if (validDrag())
        drawArrow(painter, shapeFor(m_drag, nextIssueNumber, size(), font()));
}

void IssueArrows::drawOnImage(QImage& image, bool keepRatio) const
{
    if (m_arrows.empty() || size().isEmpty())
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
    for (const auto& arrow : m_arrows)
        drawArrow(painter, shapeFor(arrow.line, arrow.number, size(), font()));
}

} // namespace Mayo
