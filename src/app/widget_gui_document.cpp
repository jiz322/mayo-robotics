/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "widget_gui_document.h"

#include "../graphics/graphics_utils.h"
#include "../gui/gui_application.h"
#include "../gui/gui_document.h"
#include "../gui/v3d_view_camera_animation.h"
#include "../qtbackend/qt_animation_backend.h"
#include "button_flat.h"
#include "issue_arrows.h"
#include "issue_screenshot.h"
#include "theme.h"
#include "widget_clip_planes.h"
#include "widget_explode_assembly.h"
#include "widget_grid.h"
#include "widget_measure.h"
#include "quick_measure.h"
#include "widget_occ_view.h"
#include "widget_occ_view_controller.h"
#include "qtwidgets_utils.h"

#include <QtGui/QPainter>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>
#include <QtGui/QGuiApplication>
#include <QtWidgets/QBoxLayout>
#include <QtWidgets/QMenu>
#include <QShortcut>
#include <QtWidgets/QProxyStyle>
#include <QtWidgets/QWidgetAction>
#include <Prs3d_PresentationShadow.hxx>
#include <Standard_Version.hxx>

namespace Mayo {

void installRobotControls(WidgetGuiDocument*, QHBoxLayout*, ButtonFlat*, ButtonFlat*);

namespace {

// Provides an overlay widget to be used within 3D view
class PanelView3d : public QWidget {
public:
    using QWidget::QWidget; // Inherit QWidget constructors

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const QRect frame = this->frameGeometry();
        const QRect surface(0, 0, frame.width(), frame.height());
        auto widgetGuiDocument = static_cast<const WidgetGuiDocument*>(this->parentWidget());
        painter.fillRect(surface, widgetGuiDocument->panelBackgroundColor());
    }    
};

// Provides style to redefine icon size of menu items
class MenuIconSizeStyle : public QProxyStyle {
public:
    void setMenuIconSize(int size) {
        m_menuIconSize = size;
    }

    int pixelMetric(QStyle::PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override
    {
        if (metric == QStyle::PM_SmallIconSize && m_menuIconSize > 0)
            return m_menuIconSize;

        return QProxyStyle::pixelMetric(metric, option, widget);
    }

private:
    int m_menuIconSize = -1;
};

// Default margin to be used in widgets
const int Internal_widgetMargin = 4;

} // namespace

WidgetGuiDocument::WidgetGuiDocument(GuiDocument* guiDoc, QWidget* parent)
    : QWidget(parent),
      m_guiDoc(guiDoc),
      m_qtOccView(IWidgetOccView::create(guiDoc->v3dView(), this)),
      m_controller(new WidgetOccViewController(m_qtOccView))
{
    {
        auto layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        layout->addWidget(m_qtOccView->widget(),1);
    }

    auto widgetBtnsContents = new QWidget;
    auto layoutBtns = new QHBoxLayout(widgetBtnsContents);
    layoutBtns->setSpacing(0);
    layoutBtns->setContentsMargins(QMargins{0, 0, 0, 0});

    m_btnFitAll = this->createViewBtn(widgetBtnsContents, Theme::Icon::Expand, tr("Fit All"));

    m_btnGrid = this->createViewBtn(widgetBtnsContents, Theme::Icon::Grid, tr("Edit Grid"));
    m_btnGrid->setCheckable(true);

    m_btnEditClipping = this->createViewBtn(widgetBtnsContents, Theme::Icon::ClipPlane, tr("Edit clip planes"));
    m_btnEditClipping->setCheckable(true);

    m_btnExplode = this->createViewBtn(widgetBtnsContents, Theme::Icon::Multiple, tr("Explode assemblies"));
    m_btnExplode->setCheckable(true);

    m_btnMeasure = this->createViewBtn(widgetBtnsContents, Theme::Icon::Measure, tr("Measure (M)"));
    m_btnMeasure->setObjectName("measureShapes");
    m_btnMeasure->setCheckable(true);
    auto measureKey = new QShortcut(QKeySequence(Qt::Key_M), this);
    measureKey->setAutoRepeat(false);
    QObject::connect(measureKey, &QShortcut::activated, this, [this] {
        m_btnMeasure->setChecked(!m_btnMeasure->isChecked());
    });

    m_btnIssueArrows = this->createViewBtn(widgetBtnsContents, Theme::Icon::IssueArrow,
        tr("Annotate (A)\nChoose Arrow, Circle, Rectangle or Draw. Click a number to edit its comment.\n"
           "Press Enter to finish a drawing. Screenshot saves the image and comments.\n"
           "Leaving annotation mode clears the marks. Numbers continue until restart."));
    m_btnIssueArrows->setObjectName("issueArrows");
    m_btnIssueArrows->setAccessibleName(tr("Annotate"));
    m_btnIssueArrows->setCheckable(true);
    auto arrowKey = new QShortcut(QKeySequence(Qt::Key_A), this);
    arrowKey->setAutoRepeat(false);
    QObject::connect(arrowKey, &QShortcut::activated, this, [this] {
        if (!QApplication::mouseButtons())
            m_btnIssueArrows->setChecked(!m_btnIssueArrows->isChecked());
    });

    layoutBtns->addWidget(m_btnFitAll);
    this->createMenuViewProjections(widgetBtnsContents);
    this->createMenuItemVisibility(widgetBtnsContents);
    layoutBtns->addWidget(m_btnGrid);
    layoutBtns->addWidget(m_btnEditClipping);
    layoutBtns->addWidget(m_btnExplode);
    layoutBtns->addWidget(m_btnMeasure);
    layoutBtns->addWidget(m_btnIssueArrows);
    m_btnScreenshot = new IssueScreenshotButton(this, widgetBtnsContents);
    layoutBtns->addWidget(m_btnScreenshot);
    m_widgetBtns = this->createWidgetPanelContainer(widgetBtnsContents);

    auto gfxScene = m_guiDoc->graphicsScene();
    m_visibilityTimer.setSingleShot(true);
    m_visibilityTimer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&m_visibilityTimer, &QTimer::timeout, this, [this] {
        this->clearVisibilityFlash();
        m_qtOccView->redraw();
    });
    m_guiDoc->signalNodesVisibilityChanged.connectSlot([this](const auto&) {
        this->clearVisibilityFlash();
        m_isolatedNodes.clear();
    });
    m_guiDoc->signalGraphicsBoundingBoxChanged.connectSlot([this](const Bnd_Box&) {
        m_isolatedNodes.clear();
    });
    m_qtOccView->widget()->installEventFilter(this);
    gfxScene->signalRedrawRequested.connectSlot([=](const OccHandle<V3d_View>& view) {
        if (view == m_qtOccView->v3dView())
            m_qtOccView->redraw();
    });
    QObject::connect(m_btnFitAll, &ButtonFlat::clicked, this, [=]{
        m_guiDoc->runViewCameraAnimation([=](OccHandle<V3d_View> view) {
            auto bndBoxFlags = GuiDocument::OnlySelectedGraphics | GuiDocument::OnlyVisibleGraphics;
            GraphicsUtils::V3dView_fitAll(view, this->guiDocument()->graphicsBoundingBox(bndBoxFlags));
        });
    });
    QObject::connect(m_btnGrid, &ButtonFlat::checked, this, &WidgetGuiDocument::toggleWidgetGrid);
    QObject::connect(m_btnEditClipping, &ButtonFlat::checked, this, &WidgetGuiDocument::toggleWidgetClipPlanes);
    QObject::connect(m_btnExplode, &ButtonFlat::checked, this, &WidgetGuiDocument::toggleWidgetExplode);
    QObject::connect(m_btnMeasure, &ButtonFlat::checked, this, &WidgetGuiDocument::toggleWidgetMeasure);
    QObject::connect(m_btnIssueArrows, &ButtonFlat::checked, this, &WidgetGuiDocument::toggleIssueArrows);
    m_controller->signalDynamicActionStarted.connectSlot([=]{ m_guiDoc->stopViewCameraAnimation(); });
    m_controller->signalViewScaled.connectSlot([=]{ m_guiDoc->stopViewCameraAnimation(); });
    m_controller->signalMouseButtonClicked.connectSlot([=](Aspect_VKeyMouse btn) {
        if (btn != Aspect_VKeyMouse_LeftButton)
            return;
        // A visibility flash clears hover. A click without moving still needs a fresh pick.
        if (!gfxScene->currentHighlightedOwner()) {
            const QWidget* view = m_qtOccView->widget();
            const QPoint pos = view->mapFromGlobal(QCursor::pos()) * view->devicePixelRatioF();
            gfxScene->highlightAt(pos.x(), pos.y(), m_guiDoc->v3dView());
        }
        if (!m_guiDoc->processAction(gfxScene->currentHighlightedOwner())) {
            gfxScene->select();
            m_qtOccView->redraw();
        }
    });
    m_controller->signalMultiSelectionToggled.connectSlot([=](bool on) {
        auto mode = on ? GraphicsScene::SelectionMode::Multi : GraphicsScene::SelectionMode::Single;
        gfxScene->setSelectionMode(mode);
    });

    m_guiDoc->viewCameraAnimation()->setBackend(std::make_unique<QtAnimationBackend>(QEasingCurve::OutExpo));
    m_guiDoc->viewCameraAnimation()->setRenderFunction([=](const OccHandle<V3d_View>& view){
        if (view == m_qtOccView->v3dView())
            m_qtOccView->redraw();
    });
    m_guiDoc->signalViewTrihedronCornerChanged.connectSlot([=](Aspect_TypeOfTriedronPosition) {
        this->layoutViewControls();
        this->layoutWidgetPanels();
        m_guiDoc->graphicsView().redraw();
    });
    installRobotControls(this, layoutBtns, m_btnExplode, m_btnMeasure);
    m_widgetBtns->adjustSize();
}

WidgetGuiDocument::~WidgetGuiDocument() = default;

Document::Identifier WidgetGuiDocument::documentIdentifier() const
{
    return m_guiDoc->document()->identifier();
}

QColor WidgetGuiDocument::panelBackgroundColor() const
{
    QColor color = mayoTheme()->color(Theme::Color::Palette_Window);
    if (m_qtOccView->supportsWidgetOpacity())
        color.setAlpha(175);

    return color;
}

void WidgetGuiDocument::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    this->layoutViewControls();
    this->layoutWidgetPanels();
}

QWidget* WidgetGuiDocument::createWidgetPanelContainer(QWidget* widgetContents)
{
    auto panel = new PanelView3d(this);
    QtWidgetsUtils::addContentsWidget(panel, widgetContents);
    panel->show();
    panel->adjustSize();
    return panel;
}

void WidgetGuiDocument::updageWidgetPanelControls(QWidget* panelWidget, ButtonFlat* btnPanel)
{
    this->exclusiveButtonCheck(btnPanel);
    if (panelWidget) {
        panelWidget->parentWidget()->setVisible(btnPanel->isChecked());
        this->layoutWidgetPanel(panelWidget);
    }
}

void adjustWidgetSize(QWidget* widget)
{
    widget->updateGeometry();
    if (static_cast<const PanelView3d*>(widget->parentWidget()))
        widget->parentWidget()->adjustSize();
}

void WidgetGuiDocument::toggleWidgetGrid(bool on)
{
    if (!m_widgetGrid && on) {
        m_widgetGrid = new WidgetGrid(m_guiDoc->graphicsView());
        auto container = this->createWidgetPanelContainer(m_widgetGrid);
        QObject::connect(
            m_widgetGrid, &WidgetGrid::sizeAdjustmentRequested,
            container, [=]{ adjustWidgetSize(m_widgetGrid); },
            Qt::QueuedConnection
        );
    }

    this->updageWidgetPanelControls(m_widgetGrid, m_btnGrid);
}

void WidgetGuiDocument::toggleWidgetClipPlanes(bool on)
{
    if (!m_widgetClipPlanes && on) {
        m_widgetClipPlanes = new WidgetClipPlanes(m_guiDoc->graphicsView());
        this->createWidgetPanelContainer(m_widgetClipPlanes);
        m_guiDoc->signalGraphicsBoundingBoxChanged.connectSlot(&WidgetClipPlanes::setRanges, m_widgetClipPlanes);
        m_widgetClipPlanes->setRanges(m_guiDoc->graphicsBoundingBox());
    }

    this->updageWidgetPanelControls(m_widgetClipPlanes, m_btnEditClipping);
}

void WidgetGuiDocument::toggleWidgetExplode(bool on)
{
    if (!m_widgetExplodeAsm && on) {
        m_widgetExplodeAsm = new WidgetExplodeAssembly(m_guiDoc);
        this->createWidgetPanelContainer(m_widgetExplodeAsm);
    }

    this->updageWidgetPanelControls(m_widgetExplodeAsm, m_btnExplode);
}

void WidgetGuiDocument::toggleWidgetMeasure(bool on)
{
    if (on) {
        this->exclusiveButtonCheck(m_btnMeasure);
        if (!m_quickMeasure) {
            m_quickMeasure = new QuickMeasure(this);
            static_cast<QHBoxLayout*>(this->layout())->addWidget(m_quickMeasure);
            QObject::connect(m_quickMeasure, &QuickMeasure::closeRequested, this, [this] {
                m_btnMeasure->setChecked(false);
            });
            QObject::connect(m_quickMeasure, &QuickMeasure::classicRequested, this, [this] {
                m_quickMeasure->setActive(false);
                this->toggleClassicMeasure(true);
            });
        }
    }
    if (m_quickMeasure)
        m_quickMeasure->setActive(on);
    if (!on && m_widgetMeasure && !m_widgetMeasure->parentWidget()->isHidden())
        this->toggleClassicMeasure(false);
}

void WidgetGuiDocument::toggleIssueArrows(bool on)
{
    if (on) {
        this->exclusiveButtonCheck(m_btnIssueArrows);
        if (!m_issueArrows) {
            m_issueArrows = new IssueArrows(this, m_widgetBtns);
            connect(m_issueArrows, &IssueArrows::captureReadyChanged, m_btnScreenshot, &QWidget::setEnabled);
            connect(m_issueArrows, &IssueArrows::closeRequested, this, [this] {
                m_btnIssueArrows->setChecked(false);
            });
        }
    }
    if (m_issueArrows) {
        m_issueArrows->setActive(on);
        m_btnScreenshot->setVisible(on);
        m_widgetBtns->adjustSize();
    }
}

void WidgetGuiDocument::toggleClassicMeasure(bool on)
{
    if (!m_widgetMeasure && on) {
        m_widgetMeasure = new WidgetMeasure(m_guiDoc);
        auto container = this->createWidgetPanelContainer(m_widgetMeasure);
        QObject::connect(
            m_widgetMeasure, &WidgetMeasure::sizeAdjustmentRequested,
            container, [=]{ adjustWidgetSize(m_widgetMeasure); },
            Qt::QueuedConnection
        );
    }

    if (m_widgetMeasure)
        m_widgetMeasure->setMeasureOn(on);

    this->updageWidgetPanelControls(m_widgetMeasure, m_btnMeasure);
}

void WidgetGuiDocument::exclusiveButtonCheck(const ButtonFlat* btnCheck)
{
    if (!btnCheck || !btnCheck->isChecked())
        return;

    ButtonFlat* arrayToggleBtn[] = { m_btnGrid, m_btnEditClipping, m_btnExplode, m_btnMeasure, m_btnIssueArrows };
    for (ButtonFlat* btn : arrayToggleBtn) {
        assert(btn->isCheckable());
        if (btn != btnCheck)
            btn->setChecked(false);
    }
}

void WidgetGuiDocument::layoutWidgetPanel(QWidget* panel)
{
    QWidget* widget = panel ? panel->parentWidget() : nullptr;
    if (widget) {
        const QRect ctrlRect = this->viewControlsRect();
        const int margin = Internal_widgetMargin;
        widget->move(ctrlRect.left(), ctrlRect.bottom() + margin);
    }
}

void WidgetGuiDocument::layoutWidgetPanels()
{
    QWidget* widgetPanels[] = {
        m_widgetGrid, m_widgetClipPlanes, m_widgetExplodeAsm, m_widgetMeasure
    };
    for (QWidget* panel : widgetPanels)
        this->layoutWidgetPanel(panel);
}

ButtonFlat* WidgetGuiDocument::createViewBtn(QWidget* parent, Theme::Icon icon, const QString& tooltip) const
{
    const QColor bkgndColor =
        m_qtOccView->supportsWidgetOpacity() ?
            Qt::transparent :
            mayoTheme()->color(Theme::Color::ButtonView3d_Background)
    ;

    auto btn = new ButtonFlat(parent);
    btn->setBackgroundBrush(bkgndColor);
    btn->setCheckedBrush(mayoTheme()->color(Theme::Color::ButtonView3d_Checked));
    btn->setHoverBrush(mayoTheme()->color(Theme::Color::ButtonView3d_Hover));
    btn->setIcon(mayoTheme()->icon(icon));
    btn->setIconSize(QSize{24, 24});
    btn->setFixedSize(QSize{40, 40});
    btn->setToolTip(tooltip);
    return btn;
}

QMenu* WidgetGuiDocument::createViewMenu(QWidget* parent) const
{
    static MenuIconSizeStyle* menuStyle = nullptr;
    if (!menuStyle) {
        menuStyle = new MenuIconSizeStyle;
        menuStyle->setMenuIconSize(m_btnFitAll->iconSize().width());
    }

    auto menu = new QMenu(parent);
    menu->setStyle(menuStyle);
    const QString strPanelBkgndColor = this->panelBackgroundColor().name(QColor::HexArgb);
    menu->setStyleSheet(QString("QMenu { background:%1; border: 0px }").arg(strPanelBkgndColor));
    menu->setWindowFlags(menu->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    if (m_qtOccView->supportsWidgetOpacity())
        menu->setAttribute(Qt::WA_TranslucentBackground);

    return menu;
}

void WidgetGuiDocument::popupViewMenu(QMenu* menu, const ButtonFlat* menuBtn, const QWidget* container)
{
    menu->popup(menuBtn->mapToGlobal(QPoint{0, container->height()}));
}

void WidgetGuiDocument::createMenuViewProjections(QWidget* container)
{
    struct ButtonCreationData {
        V3d_TypeOfOrientation proj;
        Theme::Icon icon;
        QString text;
    };
    const ButtonCreationData btnCreationData[] = {
        { V3d_XposYnegZpos, Theme::Icon::View3dIso, tr("Isometric") },
        { V3d_Ypos, Theme::Icon::View3dBack,   tr("Back")},
        { V3d_Yneg, Theme::Icon::View3dFront,  tr("Front") },
        { V3d_Xneg, Theme::Icon::View3dLeft,   tr("Left") },
        { V3d_Xpos, Theme::Icon::View3dRight,  tr("Right") },
        { V3d_Zpos, Theme::Icon::View3dTop,    tr("Top") },
        { V3d_Zneg, Theme::Icon::View3dBottom, tr("Bottom") }
    };

    const QString strTemplateTooltip =
        tr("<b>Left-click</b>: popup menu of pre-defined views\n"
           "<b>CTRL+Left-click</b>: apply '%1' view");
    auto menuBtn = this->createViewBtn(container, Theme::Icon::View3dIso, QString{});
    container->layout()->addWidget(menuBtn);
    menuBtn->setToolTip(strTemplateTooltip.arg(btnCreationData[0].text));
    menuBtn->setData(static_cast<int>(btnCreationData[0].proj));
    auto menu = this->createViewMenu(menuBtn);

    for (const ButtonCreationData& btnData : btnCreationData) {
        auto action = menu->addAction(mayoTheme()->icon(btnData.icon), btnData.text);
        QObject::connect(action, &QAction::triggered, this, [=]{
            m_guiDoc->setViewCameraOrientation(btnData.proj, GuiDocument::ViewOrientationFlag_FitAll);
            menuBtn->setIcon(action->icon());
            menuBtn->setToolTip(strTemplateTooltip.arg(btnData.text));
            menuBtn->setData(int(btnData.proj));
            menuBtn->update();
        });
    }

    //QStyle::PE_IndicatorArrowDown
    QObject::connect(menuBtn, &ButtonFlat::clicked, this, [=]{
        if (!QGuiApplication::queryKeyboardModifiers().testFlag(Qt::ControlModifier)) {
            WidgetGuiDocument::popupViewMenu(menu, menuBtn, container);
        }
        else {
            auto orientation = V3d_TypeOfOrientation(menuBtn->data().toInt());
            m_guiDoc->setViewCameraOrientation(orientation, GuiDocument::ViewOrientationFlag_FitAll);
        }
    });
}

std::vector<TreeNodeId> WidgetGuiDocument::selectedNodes() const
{
    std::vector<TreeNodeId> ids;
    for (const auto& item : m_guiDoc->guiApplication()->selectionModel()->selectedItems()) {
        if (item.isDocumentTreeNode() && item.document() == m_guiDoc->document())
            ids.push_back(item.documentTreeNode().id());
    }
    return ids;
}

void WidgetGuiDocument::clearVisibilityFlash()
{
    m_visibilityTimer.stop();
    for (const auto& shadow : m_visibilityFlash)
        shadow->Erase();
    m_visibilityFlash.clear();
}

void WidgetGuiDocument::flashVisibilityChange(TreeNodeId id, bool show)
{
    // Share the rendered geometry, without adding another pickable object or
    // changing the selection. A rapid second Tab can pick the next layer now.
    auto scene = m_guiDoc->graphicsScene();
    const auto& style = scene->drawerHighlight(Prs3d_TypeOfHighlight_Selected);
    if (show)
        m_guiDoc->setNodeVisible(id, true);

    std::vector<OccHandle<Graphic3d_Structure>> flashes;
    m_guiDoc->foreachGraphicsObject(id, [&](const GraphicsObjectPtr& object) {
        if (auto context = GraphicsUtils::AisObject_contextPtr(object))
            context->ClearDetected(false);
        const auto prs = object->Presentation();
        if (!prs)
            return;
        auto shadow = makeOccHandle<Prs3d_PresentationShadow>(scene->v3dViewer()->StructureManager(), prs);
        shadow->SetTransformation(prs->Transformation());
        shadow->SetClipPlanes(prs->ClipPlanes());
        shadow->SetZLayer(Graphic3d_ZLayerId_Top);
        shadow->SetInfiniteState(true);
        shadow->Highlight(style, false);
        flashes.push_back(shadow);
    });
    if (!show)
        m_guiDoc->setNodeVisible(id, false);

    m_visibilityFlash = std::move(flashes);
    for (const auto& shadow : m_visibilityFlash)
        shadow->Display();
    if (!m_visibilityFlash.empty())
        m_visibilityTimer.start(200);
}

void WidgetGuiDocument::showAllItems()
{
    m_isolatedNodes.clear();
    for (TreeNodeId id : m_guiDoc->document()->allEntityNodeIds())
        m_guiDoc->setNodeVisible(id, true);
    m_guiDoc->graphicsScene()->redraw();
}

void WidgetGuiDocument::isolateSelection()
{
    const auto ids = this->selectedNodes();
    if (ids.empty())
        return;
    for (TreeNodeId id : m_guiDoc->document()->allEntityNodeIds())
        m_guiDoc->setNodeVisible(id, false);
    for (TreeNodeId id : ids)
        m_guiDoc->setNodeVisible(id, true);
    // Visibility changes above clear any previous isolation. Keep this set
    // even when the user deselects the parts before taking a screenshot.
    m_isolatedNodes = ids;
    m_guiDoc->graphicsScene()->redraw();
}

bool WidgetGuiDocument::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_qtOccView->widget()
        && (event->type() == QEvent::ScreenChangeInternal || event->type() == QEvent::Show
            || event->type() == QEvent::Resize)) {
        m_guiDoc->setDevicePixelRatio(m_qtOccView->widget()->devicePixelRatioF());
    }
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease
            && event->type() != QEvent::ShortcutOverride)
        return false;

    QWidget* view = m_qtOccView->widget();
    if (watched != view || !view->isVisible() || QApplication::activeModalWidget()
            || QApplication::activePopupWidget())
        return false;

    const auto key = static_cast<QKeyEvent*>(event);
    auto mods = key->modifiers();
    if (key->key() == Qt::Key_Backtab)
        mods |= Qt::ShiftModifier;
    const bool tab = key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab;
    const bool hide = tab && mods == Qt::NoModifier;
    const bool unhide = tab && mods == Qt::ShiftModifier;
    const bool showAll = tab && mods == (Qt::ControlModifier | Qt::ShiftModifier);
    const bool isolate = key->key() == Qt::Key_I && mods == Qt::NoModifier;
    if (!hide && !unhide && !showAll && !isolate)
        return false;

    const QPoint pos = view->mapFromGlobal(QCursor::pos());
    if (!view->rect().contains(pos) || this->childAt(view->mapTo(this, pos)) != view)
        return false;

    event->accept();
    if (event->type() != QEvent::KeyPress || key->isAutoRepeat()
            || m_controller->hasCurrentDynamicAction() || QApplication::mouseButtons())
        return true;

    const int x = int(pos.x() * view->devicePixelRatioF());
    const int y = int(pos.y() * view->devicePixelRatioF());
    this->clearVisibilityFlash();
    if (showAll)
        this->showAllItems();
    else if (isolate)
        this->isolateSelection();
    else {
        const TreeNodeId id = m_guiDoc->visibilityNodeAt(x, y, unhide);
        if (id != 0) {
            this->flashVisibilityChange(id, unhide);
            m_qtOccView->redraw();
            return true;
        }
    }

    m_guiDoc->graphicsScene()->highlightAt(x, y, m_guiDoc->v3dView());
    m_qtOccView->redraw();
    return true;
}

void WidgetGuiDocument::createMenuItemVisibility(QWidget* container)
{
    auto menuBtn = this->createViewBtn(container, Theme::Icon::VisibilityMenu, QString{});
    container->layout()->addWidget(menuBtn);
    menuBtn->setToolTip(tr("Show/hide items") + tr("\nTab   Hide under pointer"
        "\nShift+Tab   Show innermost hidden part under pointer"
        "\nCtrl+Shift+Tab   Show all\nI   Isolate selection"));
    auto menu = this->createViewMenu(menuBtn);

    // Helper function to make addition of QMenu actions more straightforward
    auto fnAddAction = [=](Theme::Icon icon, const QString& text) {
        return menu->addAction(mayoTheme()->icon(icon), text);
    };
    // Create menu actions
    auto actionShowAll = fnAddAction(Theme::Icon::VisibilityShowAll, tr("Show all") + "\tCtrl+Shift+Tab");
    auto actionShowSel = fnAddAction(Theme::Icon::VisibilityShowSelection, tr("Show selection"));
    auto actionHideSel = fnAddAction(Theme::Icon::VisibilityHideSelection, tr("Hide selection"));
    auto actionShowSelOnly = fnAddAction(Theme::Icon::VisibilityShowSelectionOnly, tr("Show only selection") + "\tI");

    const DocumentPtr doc = m_guiDoc->document();
    QObject::connect(actionShowAll, &QAction::triggered, this, &WidgetGuiDocument::showAllItems);

    // "Show selection" action
    QObject::connect(actionShowSel, &QAction::triggered, this, [=]{
        for (TreeNodeId nodeId : this->selectedNodes())
            m_guiDoc->setNodeVisible(nodeId, true);
        m_guiDoc->graphicsScene()->redraw();
    });

    // "Hide selection" action
    QObject::connect(actionHideSel, &QAction::triggered, this, [=]{
        for (TreeNodeId nodeId : this->selectedNodes())
            m_guiDoc->setNodeVisible(nodeId, false);
        m_guiDoc->graphicsScene()->redraw();
    });

    QObject::connect(actionShowSelOnly, &QAction::triggered, this, &WidgetGuiDocument::isolateSelection);

    // Popup menu
    QObject::connect(menuBtn, &ButtonFlat::clicked, this, [=]{
        const bool allEntityVisible = std::all_of(
            doc->allEntityNodeIds().begin(), doc->allEntityNodeIds().end(),
            [=](TreeNodeId nodeId) { return m_guiDoc->nodeVisibleState(nodeId) == CheckState::On; }
        );
        const auto vecSelectedNodeId = this->selectedNodes();
        const bool allSelectedItemVisible = std::all_of(
            vecSelectedNodeId.cbegin(), vecSelectedNodeId.cend(),
            [=](TreeNodeId nodeId) { return m_guiDoc->nodeVisibleState(nodeId) == CheckState::On; }
        );
        const bool allSelectedItemHidden = std::all_of(
            vecSelectedNodeId.cbegin(), vecSelectedNodeId.cend(),
            [=](TreeNodeId nodeId) { return m_guiDoc->nodeVisibleState(nodeId) == CheckState::Off; }
        );

        actionShowAll->setEnabled(!allEntityVisible);
        actionShowSel->setEnabled(!allSelectedItemVisible);
        actionHideSel->setEnabled(!allSelectedItemHidden);
        actionShowSelOnly->setEnabled(!vecSelectedNodeId.empty());
        WidgetGuiDocument::popupViewMenu(menu, menuBtn, container);
    });
}

QRect WidgetGuiDocument::viewControlsRect() const
{
    return m_widgetBtns->frameGeometry();
}

void WidgetGuiDocument::layoutViewControls()
{
    const int margin = 2 * Internal_widgetMargin;
    auto fnGetViewControlsPos = [=]() -> QPoint {
        if (m_guiDoc->viewTrihedronMode() == GuiDocument::ViewTrihedronMode::AisViewCube) {
            const int viewCubeBndSize = m_guiDoc->aisViewCubeBoundingSize() / m_guiDoc->devicePixelRatio();
            if (m_guiDoc->viewTrihedronCorner() == Aspect_TOTP_LEFT_UPPER)
                return { margin, viewCubeBndSize + margin };
        }

        return { margin, margin };
    };

    m_widgetBtns->move(fnGetViewControlsPos());
}

} // namespace Mayo
