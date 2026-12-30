/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#pragma once

#include "../base/document.h"
#include "theme.h"
#include "widget_occ_view_controller.h"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>
#include <V3d_TypeOfOrientation.hxx>
#include <vector>

class QMenu;
class Graphic3d_Structure;

namespace Mayo {

class ButtonFlat;
class GuiDocument;
class IWidgetOccView;
class IssueArrows;
class IssueScreenshotButton;
class WidgetClipPlanes;
class WidgetExplodeAssembly;
class WidgetGrid;
class WidgetMeasure;
class QuickMeasure;

// QWidget providing user-interaction with a GuiDocument object
class WidgetGuiDocument : public QWidget {
    Q_OBJECT
public:
    WidgetGuiDocument(GuiDocument* guiDoc, QWidget* parent = nullptr);
    ~WidgetGuiDocument();

    GuiDocument* guiDocument() const { return m_guiDoc; }
    WidgetOccViewController* controller() const { return m_controller; }
    IWidgetOccView* view() const { return m_qtOccView; }
    IssueArrows* issueArrows() const { return m_issueArrows; }
    const std::vector<TreeNodeId>& isolatedNodes() const { return m_isolatedNodes; }
    void showAllItems();
    void isolateSelection();

    Document::Identifier documentIdentifier() const;

    QColor panelBackgroundColor() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    QWidget* createWidgetPanelContainer(QWidget* widgetContents);
    void updageWidgetPanelControls(QWidget* panelWidget, ButtonFlat* btnPanel);

    void toggleWidgetGrid(bool on);
    void toggleWidgetClipPlanes(bool on);
    void toggleWidgetExplode(bool on);
    void toggleWidgetMeasure(bool on);
    void toggleIssueArrows(bool on);
    void toggleClassicMeasure(bool on);
    void exclusiveButtonCheck(const ButtonFlat* btn);

    void createMenuViewProjections(QWidget* container);
    void createMenuItemVisibility(QWidget* container);
    void flashVisibilityChange(TreeNodeId id, bool show);
    void clearVisibilityFlash();
    std::vector<TreeNodeId> selectedNodes() const;
    QRect viewControlsRect() const;
    void layoutViewControls();
    void layoutWidgetPanel(QWidget* panel);
    void layoutWidgetPanels();

    ButtonFlat* createViewBtn(QWidget* parent, Theme::Icon icon, const QString& tooltip) const;
    QMenu* createViewMenu(QWidget* parent) const;
    static void popupViewMenu(QMenu* menu, const ButtonFlat* btnMenu, const QWidget* container);

    GuiDocument* m_guiDoc = nullptr;
    IWidgetOccView* m_qtOccView = nullptr;
    QWidget* m_widgetBtns = nullptr;
    WidgetOccViewController* m_controller = nullptr;
    WidgetClipPlanes* m_widgetClipPlanes = nullptr;
    WidgetExplodeAssembly* m_widgetExplodeAsm = nullptr;
    WidgetGrid* m_widgetGrid = nullptr;
    WidgetMeasure* m_widgetMeasure = nullptr;
    QuickMeasure* m_quickMeasure = nullptr;
    IssueArrows* m_issueArrows = nullptr;
    IssueScreenshotButton* m_btnScreenshot = nullptr;
    std::vector<TreeNodeId> m_isolatedNodes;
    QTimer m_visibilityTimer;
    std::vector<OccHandle<Graphic3d_Structure>> m_visibilityFlash;
    QRect m_rectControls;

    ButtonFlat* m_btnFitAll = nullptr;
    ButtonFlat* m_btnGrid = nullptr;
    ButtonFlat* m_btnEditClipping = nullptr;
    ButtonFlat* m_btnExplode = nullptr;
    ButtonFlat* m_btnMeasure = nullptr;
    ButtonFlat* m_btnIssueArrows = nullptr;
};

} // namespace Mayo
