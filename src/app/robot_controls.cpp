// SPDX-License-Identifier: BSD-2-Clause
#include "urdf_robot.h"
#include "step_motion.h"
#include <QFileDialog>
#include <QMessageBox>
#include <QFileInfo>
#include "widget_gui_document.h"
#include "widget_occ_view.h"
#include "app_module.h"
#include "app_module_properties.h"
#include "button_flat.h"
#include "../base/application_item.h"
#include "../gui/gui_document.h"
#include "../gui/gui_application.h"
#include "../graphics/graphics_utils.h"
#include "../graphics/graphics_shape_object_driver.h"
#include <QApplication>
#include <QBoxLayout>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QRubberBand>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QToolButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QKeyEvent>
#include <QAction>
#include <QWidgetAction>
#include <V3d_View.hxx>
#include <cmath>
#include <set>
#include <StdSelect_ViewerSelector3d.hxx>
#include <Graphic3d_Camera.hxx>
#include <AIS_ConnectedInteractive.hxx>
#include <AIS_Shape.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepLProp_SLProps.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <gp_Lin.hxx>

namespace Mayo {
namespace {
constexpr double pi = 3.141592653589793;
using Style = View3dNavigationStyle;
using Scene = GraphicsScene;
QString styleName(Style s)
{
    switch (s) {
    case Style::SolidWorks:
        return "SOLIDWORKS";
    case Style::Mayo:
        return "Mayo";
    case Style::Catia:
        return "CATIA";
    case Style::Unigraphics:
        return "NX";
    case Style::ProEngineer:
        return "Pro/ENGINEER";
    }
    return {};
}

class JointField : public QDoubleSpinBox {
public:
    using QDoubleSpinBox::QDoubleSpinBox;
    void wheelEvent(QWheelEvent* e) override
    {
        if (hasFocus())
            QDoubleSpinBox::wheelEvent(e);
        else
            e->ignore();
    }
};
class JointSlider : public QSlider {
public:
    using QSlider::QSlider;
    void wheelEvent(QWheelEvent* e) override { e->ignore(); }
};

class DragSensitivity : public QWidget {
public:
    enum Kind { Joint, Orbit };
    explicit DragSensitivity(Kind kind)
        : settingKey(kind == Orbit ? "robot/orbitSensitivity" : "robot/dragSensitivity")
    {
        auto line = new QHBoxLayout(this);
        line->setContentsMargins(0, 0, 0, 0);
        auto label = new QLabel(kind == Orbit ? "Orbit sensitivity" : "Drag sensitivity");
        const QString id = kind == Orbit ? "orbitSensitivity" : "dragSensitivity";
        m_slider = new JointSlider(Qt::Horizontal);
        m_slider->setObjectName(id + "Slider");
        m_slider->setAccessibleName(label->text());
        m_slider->setRange(10, 300);
        m_slider->setPageStep(10);
        m_field = new JointField;
        m_field->setObjectName(id);
        m_field->setAccessibleName(label->text());
        m_field->setDecimals(0);
        m_field->setRange(m_slider->minimum(), m_slider->maximum());
        m_field->setSingleStep(10);
        m_field->setSuffix("%");
        m_field->setKeyboardTracking(false);
        m_field->setButtonSymbols(QAbstractSpinBox::NoButtons);
        m_field->setAlignment(Qt::AlignCenter);
        m_field->setFixedSize(64, 32);
        label->setBuddy(m_field);
        line->addWidget(label);
        line->addWidget(m_slider, 1);
        line->addWidget(m_field);
        setToolTip(kind == Orbit
                ? "Hold the middle button and drag to rotate the view. 100% is the original speed."
                : "Drag a link to move its joint. Hold Shift for one-tenth speed.");
        connect(m_slider, &QSlider::valueChanged, m_field, &QDoubleSpinBox::setValue);
        connect(m_field, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [this](double percent) { m_slider->setValue(qRound(percent)); });
        connect(m_slider, &QSlider::valueChanged, this,
            [this](int percent) { QSettings().setValue(settingKey, percent); });
        reload();
    }

    double factor() const { return m_slider->value() / 100.; }

    void reload()
    {
        const int value = QSettings().value(settingKey, 100).toInt();
        const QSignalBlocker block(m_slider);
        m_field->setValue(value >= m_slider->minimum() && value <= m_slider->maximum() ? value : 100);
    }

private:
    const char* settingKey;
    JointSlider* m_slider = nullptr;
    JointField* m_field = nullptr;
};

class Controls : public QObject {
public:
    WidgetGuiDocument* owner;
    GuiDocument* doc;
    QWidget* view;
    ButtonFlat *explode, *measure;
    QToolButton *mode, *panelToggle;
    QWidget* panel = nullptr;
    DragSensitivity* sensitivity = nullptr;
    DragSensitivity *orbit = nullptr, *menuOrbit = nullptr;
    QMenu* views = nullptr;
    QScrollArea* scroll = nullptr;
    QLabel* info = nullptr;
    struct Row {
        QFrame* box = nullptr;
        QSlider* slider = nullptr;
        QDoubleSpinBox* field = nullptr;
    };
    struct Binding {
        int link;
        GraphicsObjectPtr obj;
        gp_Trsf local;
        TreeNodeId id;
    };
    std::vector<Row> rows;
    std::vector<Binding> objects;
    std::shared_ptr<UrdfRobot> robot;
    int current = -1, dragId = -1;
    Qt::MouseButton button = Qt::NoButton;
    QPoint press, last;
    bool moved = false, pinned = false;
    gp_Pnt pivot, grab;
    gp_Vec localNormal;
    gp_Lin localRay;
    TreeNodeId normalNode = 0;
    double orbitSpeed = 1.;
    double initial = 0;
    TreeNodeId picked = 0;
    QRubberBand* band = nullptr;
    QLabel* gesture = nullptr;
    bool reverse = false;

    Controls(WidgetGuiDocument* w, QHBoxLayout* tools, ButtonFlat* e, ButtonFlat* m)
        : QObject(w)
        , owner(w)
        , doc(w->guiDocument())
        , view(w->view()->widget())
        , explode(e)
        , measure(m)
    {
        mode = new QToolButton;
        mode->setObjectName("navigationMode");
        mode->setAutoRaise(true);
        mode->setPopupMode(QToolButton::InstantPopup);
        mode->setMinimumWidth(131);
        mode->setStyleSheet("QToolButton{font: 12px 'Segoe UI';padding:4px 13px 4px 5px;}");
        mode->setToolTip("Middle drag to orbit • Middle-click a pivot • F to fit and clear the pivot\n"
                         "Ctrl + middle to pan • Wheel to zoom • Space for views\n"
                         "Adjust orbit sensitivity in this menu.");
        auto menu = new QMenu(mode);
        mode->setMenu(menu);
        auto props = AppModule::get()->properties();
        initViewKeys();
        enableViewKeys(props->navigationStyle.value() == Style::SolidWorks);
        mode->setText(styleName(props->navigationStyle));
        auto conn = AppModule::get()->settings()->signalChanged.connectSlot([=](const Property* p) {
            if (p == &props->navigationStyle) {
                mode->setText(styleName(props->navigationStyle));
                enableViewKeys(props->navigationStyle.value() == Style::SolidWorks);
                cancel();
            }
        });
        connect(this, &QObject::destroyed, [conn]() mutable { conn.disconnect(); });
        for (auto s :
            { Style::SolidWorks, Style::Mayo, Style::Catia, Style::Unigraphics, Style::ProEngineer }) {
            auto a = menu->addAction(styleName(s));
            a->setCheckable(true);
            connect(
                menu, &QMenu::aboutToShow, this, [=] { a->setChecked(props->navigationStyle.value() == s); });
            connect(a, &QAction::triggered, this, [=] { props->navigationStyle.setValue(s); });
        }
        menu->addSeparator();
        auto orbitAction = new QWidgetAction(menu);
        menuOrbit = new DragSensitivity(DragSensitivity::Orbit);
        menuOrbit->setMinimumWidth(300);
        menuOrbit->setContentsMargins(10, 4, 10, 4);
        menuOrbit->setStyleSheet("QLabel,QDoubleSpinBox{font:14px 'Segoe UI';}");
        orbitAction->setDefaultWidget(menuOrbit);
        menu->addAction(orbitAction);
        connect(menu, &QMenu::aboutToShow, menuOrbit, &DragSensitivity::reload);
        connect(menu, &QMenu::aboutToHide, this, [this] {
            if (orbit)
                orbit->reload();
        });
        auto rev = menu->addAction("Reverse SOLIDWORKS wheel");
        rev->setCheckable(true);
        auto readPref = [=] {
            reverse = QSettings().value("robot/reverseWheel", false).toBool();
            rev->setChecked(reverse);
        };
        readPref();
        connect(menu, &QMenu::aboutToShow, this, readPref);
        connect(rev, &QAction::triggered, this, [=](bool on) {
            reverse = on;
            QSettings().setValue("robot/reverseWheel", on);
        });
        tools->addSpacing(5);
        tools->addWidget(mode);
        initStepMenu(tools);
        panelToggle = new QToolButton;
        panelToggle->setText("Joints");
        panelToggle->setAutoRaise(true);
        panelToggle->setStyleSheet("QToolButton{font: 13px 'Segoe UI';padding:4px 7px;}");
        panelToggle->setObjectName("toggleJoints");
        panelToggle->setCheckable(true);
        panelToggle->setToolTip("Show joint controls");
        tools->addWidget(panelToggle);
        panelToggle->hide();
        connect(panelToggle, &QToolButton::toggled, this, [=](bool on) {
            if (panel)
                panel->setVisible(on);
        });
        view->setFocusPolicy(Qt::ClickFocus);
        view->installEventFilter(this);
        auto boundsConn = doc->signalGraphicsBoundingBoxChanged.connectSlot([this](const Bnd_Box&) {
            if (doc->document()->robot != robot)
                attach();
            scheduleScan();
        });
        connect(this, &QObject::destroyed, [boundsConn]() mutable { boundsConn.disconnect(); });
        if (doc->document()->robot)
            attach();
        scheduleScan();
    }
    QToolButton* motion = nullptr;
    QAction *sourceLabel = nullptr, *detachAction = nullptr;
    bool scanPending = false;
    void initStepMenu(QHBoxLayout* tools)
    {
        motion = new QToolButton;
        motion->setObjectName("stepMotion");
        motion->setPopupMode(QToolButton::InstantPopup);
        motion->setText("Motion");
        motion->setAutoRaise(true);
        motion->setMinimumWidth(86);
        motion->setStyleSheet("QToolButton{font: 13px 'Segoe UI';padding:4px 13px 4px 5px;}");
        motion->setToolTip("Load joint definitions or export the STEP assembly structure");
        tools->addWidget(motion);
        motion->hide();
        auto menu = new QMenu(motion);
        motion->setMenu(menu);
        sourceLabel = menu->addAction("Static assembly");
        sourceLabel->setEnabled(false);
        menu->addSeparator();
        auto load = menu->addAction("Load joint definitions…");
        connect(load, &QAction::triggered, this, [this] {
            auto path = QFileDialog::getOpenFileName(owner, "Load joint definitions",
                QFileInfo(StepMotion::stepPath(doc)).absolutePath(),
                "Joint definitions (*.urdf *.json);;All files (*)");
            if (!path.isEmpty())
                loadMotion(path, true);
        });
        auto reload = menu->addAction("Reload joint definitions");
        reload->setObjectName("reloadMotion");
        connect(reload, &QAction::triggered, this,
            [this] { loadMotion(robot ? robot->motionPath : QString(), true); });
        detachAction = menu->addAction("Return to static assembly");
        detachAction->setObjectName("detachMotion");
        detachAction->setEnabled(false);
        connect(detachAction, &QAction::triggered, this, [this] { setStepMotion({}); });
        menu->addSeparator();
        auto save = menu->addAction("Export assembly structure…");
        save->setObjectName("exportAssembly");
        connect(save, &QAction::triggered, this, [this] {
            QString path = QFileDialog::getSaveFileName(owner, "Export assembly structure",
                StepMotion::sibling(doc, ".assembly.json"), "Assembly structure (*.json)");
            if (path.isEmpty())
                return;
            try {
                StepMotion::saveStructure(doc, path);
            }
            catch (const Standard_Failure& e) {
                QMessageBox::warning(owner, "Export failed", QString::fromUtf8(e.GetMessageString()));
            }
            catch (const std::exception& e) {
                QMessageBox::warning(owner, "Export failed", QString::fromUtf8(e.what()));
            }
        });
    }
    void setStepMotion(std::shared_ptr<UrdfRobot> model)
    {
        if (explode->isChecked())
            explode->setChecked(false);
        doc->setExplodingFactor(0.);
        doc->document()->robot = std::move(model);
        attach();
        detachAction->setEnabled(bool(robot));
        const auto src = robot ? QFileInfo(robot->motionPath).fileName() : QString("Static assembly");
        motion->setText("Motion");
        sourceLabel->setText(src);
        motion->setToolTip(
            robot ? robot->motionPath : "Load joint definitions or export the STEP assembly structure");
        mode->parentWidget()->parentWidget()->adjustSize();
        doc->v3dView()->ZFitAll();
        owner->view()->redraw();
    }
    void loadMotion(const QString& path, bool manual)
    {
        QString error;
        try {
            auto model = StepMotion::load(doc, path);
            if (model)
                setStepMotion(std::move(model));
            else if (manual)
                error = "No matching sidecar found. Choose Load joint definitions to select a file.";
            if (error.isEmpty())
                return;
        }
        catch (const Standard_Failure& ex) {
            error = QString::fromUtf8(ex.GetMessageString());
        }
        catch (const std::exception& ex) {
            error = QString::fromUtf8(ex.what());
        }
        motion->setText("Motion !");
        motion->setToolTip(error);
        if (!robot)
            sourceLabel->setText("Static · " + error.left(75));
        mode->parentWidget()->parentWidget()->adjustSize();
        if (manual)
            QMessageBox::warning(owner, "Could not load joint definitions", error);
    }
    void scheduleScan()
    {
        if (scanPending)
            return;
        scanPending = true;
        QTimer::singleShot(0, this, [this] {
            scanPending = false;
            const bool step = !StepMotion::stepPath(doc).isEmpty() && doc->document()->entityCount() > 0;
            motion->setVisible(step);
            mode->parentWidget()->parentWidget()->adjustSize();
            if (step && !robot)
                loadMotion({}, false);
        });
    }
    void attach()
    {
        cancel();
        current = -1;
        objects.clear();
        rows.clear();
        if (panel) {
            panel->hide();
            panel->deleteLater();
            panel = nullptr;
            sensitivity = nullptr;
            orbit = nullptr;
        }
        robot = doc->document()->robot;
        explode->setVisible(!robot);
        panelToggle->setVisible(bool(robot));
        mode->parentWidget()->parentWidget()->adjustSize();
        if (!robot)
            return;
        if (!robot->motionPath.isEmpty()) {
            // A STEP document already contains the zero pose, possibly baked into
            // each solid. Convert its native placement to link-local only once.
            for (auto root : doc->document()->allEntityNodeIds()) {
                doc->foreachGraphicsObject(root, [&](GraphicsObjectPtr obj) {
                    const auto id = doc->nodeFromGraphicsObject(obj);
                    const int link = robot->stepLinks.value(id, -1);
                    if (link < 0)
                        return;
                    const gp_Trsf rest = doc->graphicsScene()->objectTransformation(obj);
                    objects.push_back({ link, obj, robot->links[link].world.Inverted() * rest, id });
                });
            }
        }
        else {
            // Triangle seams on imported meshes obscure the link contours.
            for (const auto& driver : doc->guiApplication()->graphicsObjectDrivers())
                if (driver->IsKind(STANDARD_TYPE(GraphicsShapeObjectDriver)))
                    doc->setActiveDisplayMode(driver, GraphicsShapeObjectDriver::DisplayMode_Shaded);
            auto rootId = doc->document()->firstEntityNodeId();
            doc->foreachGraphicsObject(rootId, [&](GraphicsObjectPtr obj) {
                const auto id = doc->nodeFromGraphicsObject(obj);
                if (!id)
                    return;
                auto label = doc->document()->modelTreeNodeLabel(id);
                for (int i = 0; i < int(robot->links.size()); ++i) {
                    for (auto& visual : robot->links[i].visuals)
                        if (visual.instance == label) {
                            objects.push_back({ i, obj, visual.local, id });
                            return;
                        }
                }
            });
        }
        panel = new QWidget(owner);
        panel->setObjectName("urdfPanel");
        panel->setFixedWidth(288);
        panel->setStyleSheet(
            "#urdfPanel{border-left:1px solid rgba(135,146,158,85);}"
            "#urdfPanel QLabel,#urdfPanel QDoubleSpinBox,#urdfPanel QPushButton{font:14px 'Segoe UI';}"
            "#urdfPanel QLabel#panelHeader{font:600 18px 'Segoe UI';}"
            "#urdfPanel QLabel#jointName{font:600 14px 'Segoe UI';}"
            "#urdfPanel QLabel#limit{font:12px 'Segoe UI';color:#8597a8;}"
            "#urdfPanel QPushButton{padding:4px 8px;}"
            "#urdfPanel QDoubleSpinBox{padding:3px 4px;min-height:21px;}"
            "#urdfPanel QSlider:horizontal{min-height:18px;max-height:18px;}"
            "#urdfPanel QSlider::groove:horizontal{height:4px;background:#64717d;border-radius:2px;}"
            "#urdfPanel QSlider::sub-page:horizontal{background:#369fe5;border-radius:2px;}"
            "#urdfPanel QSlider::handle:horizontal{width:14px;margin:-5px 0;background:#e4edf6;"
            "border:1px solid #5795c0;border-radius:7px;}");
        auto layout = new QVBoxLayout(panel);
        layout->setContentsMargins(12, 12, 12, 10);
        layout->setSpacing(7);
        auto header = new QHBoxLayout;
        auto title = new QLabel("Joint controls");
        title->setObjectName("panelHeader");
        header->addWidget(title);
        header->addStretch();
        auto reset = new QPushButton("Reset pose");
        reset->setObjectName("resetPose");
        connect(reset, &QPushButton::clicked, this, [this] { resetPose(); });
        header->addWidget(reset);
        layout->addLayout(header);
        auto robotName = new QLabel;
        robotName->setTextFormat(Qt::PlainText);
        robotName->setText(
            robot->motionPath.isEmpty() ? robot->name : QFileInfo(robot->motionPath).fileName());
        robotName->setMinimumWidth(1);
        robotName->setToolTip(robot->name);
        layout->addWidget(robotName);
        orbit = new DragSensitivity(DragSensitivity::Orbit);
        layout->addWidget(orbit);
        sensitivity = new DragSensitivity(DragSensitivity::Joint);
        layout->addWidget(sensitivity);
        scroll = new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto list = new QWidget;
        auto body = new QVBoxLayout(list);
        body->setSpacing(5);
        body->setContentsMargins(0, 2, 3, 2);
        rows.resize(robot->joints.size());
        int n = 0;
        // Keep all joints in each kinematic branch together.
        std::vector<int> branchOrder;
        std::vector<std::vector<int>> next(robot->links.size());
        for (int i : robot->order)
            next[robot->joints[i].parent].push_back(i);
        if (!robot->order.empty()) {
            std::vector<int> stack { robot->joints[robot->order.front()].parent };
            while (!stack.empty()) {
                int id = stack.back();
                stack.pop_back();
                int j = robot->links[id].parentJoint;
                if (j >= 0)
                    branchOrder.push_back(j);
                for (auto it = next[id].rbegin(); it != next[id].rend(); ++it)
                    stack.push_back(robot->joints[*it].child);
            }
        }
        for (int i : branchOrder) {
            const auto& j = robot->joints[i];
            if (!j.active() && j.source < 0)
                continue;
            auto& row = rows[i];
            row.box = new QFrame;
            row.box->setObjectName("jointRow");
            auto l = new QVBoxLayout(row.box);
            l->setContentsMargins(8, 3, 8, 3);
            l->setSpacing(2);
            auto line = new QHBoxLayout;
            auto name = new QLabel;
            name->setObjectName("jointName");
            name->setTextFormat(Qt::PlainText);
            name->setMinimumWidth(1);
            name->setText(j.name);
            name->setToolTip(j.name + "   ·   " + j.type + "\n" + robot->links[j.parent].name + " → "
                + robot->links[j.child].name);
            line->addWidget(name, 1);
            auto spin = new JointField;
            row.field = spin;
            spin->setObjectName("value_" + j.name);
            spin->setKeyboardTracking(false);
            spin->setDecimals(3);
            spin->setFixedWidth(137);
            spin->setMaximumHeight(44);
            spin->setRange(j.continuous() ? -360000. : j.low * j.displayFactor(),
                j.continuous() ? 360000. : j.high * j.displayFactor());
            spin->setSingleStep(j.linear() ? 0.5 : 1.);
            spin->setSuffix(j.linear() ? " mm" : "°");
            spin->setEnabled(j.active());
            line->addWidget(spin);
            l->addLayout(line);
            if (j.active()) {
                ++n;
                auto slider = new JointSlider(Qt::Horizontal);
                row.slider = slider;
                slider->setRange(0, 10000);
                slider->setObjectName("slider_" + j.name);
                slider->setToolTip(QString("%1 to %2%3")
                                       .arg(j.low * j.displayFactor(), 0, 'f', 2)
                                       .arg(j.high * j.displayFactor(), 0, 'f', 2)
                                       .arg(spin->suffix()));
                l->addWidget(slider);
                auto limits = new QHBoxLayout;
                for (int k = 0; k < 2; ++k) {
                    double endpoint = (k ? j.high : j.low) * j.displayFactor();
                    auto label = new QLabel(QString::number(endpoint, 'f', 1) + spin->suffix());
                    label->setObjectName("limit");
                    if (k)
                        limits->addStretch();
                    limits->addWidget(label);
                }
                l->addLayout(limits);
                connect(slider, &QSlider::valueChanged, this, [=](int value) {
                    if (!robot)
                        return;
                    auto& joint = robot->joints[i];
                    double q = joint.low + (joint.high - joint.low) * value / 10000.;
                    if (joint.continuous())
                        q += std::round((joint.q - q) / (2 * pi)) * 2 * pi;
                    change(i, q);
                });
                connect(spin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [=](double v) {
                    if (robot)
                        change(i, v / robot->joints[i].displayFactor());
                });
            }
            else {
                auto note = new QLabel;
                note->setTextFormat(Qt::PlainText);
                note->setText("Follows " + j.mimic);
                l->addWidget(note);
            }
            body->addWidget(row.box);
        }
        if (!n)
            body->addWidget(new QLabel("No movable joints"));
        body->addStretch();
        scroll->setWidget(list);
        layout->addWidget(scroll, 1);
        if (!robot->warnings.isEmpty()) {
            auto warnings = new QPushButton(QString("Import notes (%1)").arg(robot->warnings.size()));
            connect(warnings, &QPushButton::clicked, this, [=] {
                auto m = new QMenu(panel);
                m->setAttribute(Qt::WA_DeleteOnClose);
                for (auto& s : robot->warnings)
                    m->addAction(s)->setEnabled(false);
                m->popup(warnings->mapToGlobal(QPoint(0, 0)));
            });
            layout->addWidget(warnings);
        }
        info = new QLabel;
        info->setTextFormat(Qt::PlainText);
        info->setWordWrap(true);
        info->setText("Drag a link in SOLIDWORKS mode. Hold Shift for finer movement.");
        layout->addWidget(info);
        static_cast<QHBoxLayout*>(owner->layout())->addWidget(panel);
        panelToggle->setChecked(true);
        panel->show();
        sync();
        QTimer::singleShot(0, this, [this] {
            if (robot && view->isVisible())
                fit();
        });
    }
    void sync()
    {
        for (int i : robot->order) {
            auto& row = rows[i];
            if (!row.field)
                continue;
            auto& j = robot->joints[i];
            const QSignalBlocker b(row.field);
            row.field->setValue(j.q * j.displayFactor());
            if (row.slider) {
                const QSignalBlocker s(row.slider);
                const double q = j.continuous() ? std::remainder(j.q, 2 * pi) : j.q;
                row.slider->setValue(qRound(10000. * (q - j.low) / (j.high - j.low)));
            }
            if (row.box->styleSheet().isEmpty()
                || row.box->property("currentRow").toBool() != (i == current)) {
                row.box->setProperty("currentRow", i == current);
                row.box->setStyleSheet(i == current
                        ? "QFrame#jointRow{border:1px solid "
                          "#439AD5;border-radius:5px;background:rgba(58,145,200,27);}"
                        : "QFrame#jointRow{border:1px solid rgba(136,147,158,70);border-radius:5px;}");
            }
        }
    }
    void focusJoint(int i)
    {
        if (i < 0 || current == i)
            return;
        current = i;
        info->setText(robot->joints[i].name + "  ·  " + robot->joints[i].type);
        scroll->ensureWidgetVisible(rows[i].box, 1, 5);
        sync();
    }
    void pose()
    {
        doc->stopViewCameraAnimation();
        robot->update();
        for (const auto& b : objects) {
            const auto world = robot->links[b.link].world * b.local;
            doc->graphicsScene()->setObjectTransformation(b.obj, world);
        }
        doc->v3dView()->ZFitAll();
        owner->view()->redraw();
        sync();
    }
    void resetPose()
    {
        if (!robot)
            return;
        robot->reset();
        current = -1;
        info->setText(robot->motionPath.isEmpty() ? "Pose reset to the URDF joint origins and limits."
                                                  : "Restored the original STEP pose.");
        pose();
    }
    void change(int i, double value)
    {
        auto& j = robot->joints[i];
        if (!j.active() || !std::isfinite(value))
            return;
        focusJoint(i);
        j.q = j.limited(value);
        pose();
    }
    void fit()
    {
        doc->stopViewCameraAnimation();
        auto b = doc->graphicsBoundingBox(GuiDocument::OnlyVisibleGraphics);
        if (!b.IsVoid())
            GraphicsUtils::V3dView_fitAll(doc->v3dView(), b);
        doc->v3dView()->ZFitAll();
        pinned = false;
        owner->view()->redraw();
    }

    QPoint physical(QPoint p) const { return p * view->devicePixelRatioF(); }
    QPointF project(gp_Pnt p) const
    {
        const auto n = doc->v3dView()->Camera()->Project(p);
        return { (n.X() + 1) * view->width() / 2., (1. - n.Y()) * view->height() / 2. };
    }
    void zoomAt(QPoint p, double factor)
    {
        auto v = doc->v3dView();
        auto camera = v->Camera();
        const auto ndc = gp_Pnt(2. * p.x() / view->width() - 1, 1 - 2. * p.y() / view->height(), 0.);
        const auto before = camera->UnProject(ndc);
        camera->SetScale(std::clamp(camera->Scale() * factor, 1e-5, 1e11));
        gp_Trsf move;
        move.SetTranslation(gp_Vec(camera->UnProject(ndc), before));
        camera->Transform(move);
        v->ZFitAll();
        owner->controller()->signalViewScaled.send();
        owner->view()->redraw();
    }
    gp_Pnt modelCenter() const
    {
        // Wheel zoom and pan translate the camera target. Recompute the pivot
        // from the posed, visible geometry once per gesture, never per pixel.
        const auto box = doc->graphicsBoundingBox(GuiDocument::OnlyVisibleGraphics);
        if (box.IsVoid() || box.IsOpen())
            return doc->v3dView()->Camera()->Center();
        return gp_Pnt((box.CornerMin().XYZ() + box.CornerMax().XYZ()) * .5);
    }
    void rotate(double horizontal, double vertical, double roll = 0.)
    {
        const auto v = doc->v3dView();
        auto cam = v->Camera();
        gp_Trsf yaw, pitch, twist;
        yaw.SetRotation(gp_Ax1(pivot, cam->OrthogonalizedUp()), horizontal);
        pitch.SetRotation(gp_Ax1(pivot, cam->SideRight()), vertical);
        twist.SetRotation(gp_Ax1(pivot, cam->Direction()), roll);
        cam->Transform(yaw * pitch * twist);
        v->ZFitAll();
    }
    // Whole-part selection can report a hit without a normal. Intersect only
    // the clicked part, and only on demand. The ray stays in the part's frame
    // so moving a joint between the click and Ctrl+8 is supported.
    gp_Vec faceNormal(GraphicsObjectPtr obj) const
    {
        try {
            if (auto instance = OccHandle<AIS_ConnectedInteractive>::DownCast(obj))
                obj = instance->ConnectedTo();
            auto shape = OccHandle<AIS_Shape>::DownCast(obj);
            if (shape && !shape->Shape().IsNull()) {
                IntCurvesFace_ShapeIntersector hits;
                hits.Load(shape->Shape(), Precision::Confusion());
                hits.Perform(localRay, -Precision::Infinite(), Precision::Infinite());
                if (hits.IsDone() && hits.NbPnt()) {
                    int nearest = 1;
                    for (int i = 2; i <= hits.NbPnt(); ++i)
                        if (std::abs(hits.WParameter(i)) < std::abs(hits.WParameter(nearest)))
                            nearest = i;
                    BRepAdaptor_Surface surface(hits.Face(nearest));
                    BRepLProp_SLProps props(surface, hits.UParameter(nearest), hits.VParameter(nearest), 1,
                        Precision::Confusion());
                    if (props.IsNormalDefined())
                        return gp_Vec(props.Normal());
                }
            }
        }
        catch (const Standard_Failure&) {
            // Fall back to the rendered normal for degenerate or mesh-only geometry.
        }
        return localNormal;
    }
    void normalTo()
    {
        auto cam = doc->v3dView()->Camera();
        gp_Dir dir = cam->Direction();
        bool found = false;
        if (normalNode && doc->nodeVisibleState(normalNode) == CheckState::On
            && doc->guiApplication()->selectionModel()->isSelected(
                ApplicationItem({ doc->document(), normalNode }))) {
            doc->foreachGraphicsObject(normalNode, [&](GraphicsObjectPtr obj) {
                if (found)
                    return;
                const auto normal = faceNormal(obj);
                if (normal.SquareMagnitude() < 1.e-14)
                    return;
                dir = gp_Dir(normal).Transformed(obj->Transformation());
                if (dir.Dot(cam->Direction()) < 0.)
                    dir.Reverse();
                if (dir.IsEqual(cam->Direction(), 1.e-5))
                    dir.Reverse();
                found = true;
            });
        }
        if (!found) {
            const auto old = dir;
            double best = -1.;
            for (auto axis : { gp::DX(), gp::DY(), gp::DZ() }) {
                if (std::abs(old.Dot(axis)) > best) {
                    best = std::abs(old.Dot(axis));
                    dir = old.Dot(axis) > 0. ? axis : axis.Reversed();
                }
            }
        }
        const auto prevUp = cam->OrthogonalizedUp();
        auto up = std::abs(dir.Dot(prevUp)) < .999 ? prevUp : cam->SideRight();
        cam->SetDirection(dir);
        cam->SetUp(dir.Crossed(up).Crossed(dir));
        fit();
    }
    void initViewKeys()
    {
        views = new QMenu(view);
        views->setObjectName("standardViews");
        auto add = [&](const QString& text, int key, auto fn) {
            auto action = views->addAction(text);
            action->setShortcut(QKeySequence(key));
            view->addAction(action);
            connect(action, &QAction::triggered, this, [this, fn] {
                if (button != Qt::NoButton)
                    return;
                doc->stopViewCameraAnimation();
                fn();
            });
        };
        const V3d_TypeOfOrientation projections[]
            = { V3d_Yneg, V3d_Ypos, V3d_Xneg, V3d_Xpos, V3d_Zpos, V3d_Zneg, V3d_XposYnegZpos };
        const char* names[] = { "Front", "Back", "Left", "Right", "Top", "Bottom", "Isometric" };
        for (int i = 0; i < 7; ++i) {
            add(names[i], Qt::CTRL | (Qt::Key_1 + i), [this, projection = projections[i]] {
                doc->v3dView()->SetProj(projection);
                fit();
            });
        }
        add("Normal to", Qt::CTRL | Qt::Key_8, [this] { normalTo(); });
        views->addSeparator();
        add("Zoom to fit", Qt::Key_F, [this] { fit(); });
        add("Zoom out", Qt::Key_Z, [this] { zoomAt(view->rect().center(), 1.18); });
        add("Zoom in", Qt::SHIFT | Qt::Key_Z, [this] { zoomAt(view->rect().center(), 1. / 1.18); });
    }
    void enableViewKeys(bool enabled)
    {
        for (auto action : views->actions())
            action->setEnabled(enabled);
    }
    bool viewKey(QKeyEvent* e)
    {
        const int key = e->key();
        const auto mods = e->modifiers() & ~Qt::KeypadModifier;
        const bool pressKey = e->type() == QEvent::KeyPress;
        if (key == Qt::Key_Space && mods == Qt::NoModifier) {
            if (pressKey && !e->isAutoRepeat())
                views->popup(view->mapToGlobal(view->rect().center()));
            return true;
        }
        const int dx = (key == Qt::Key_Right) - (key == Qt::Key_Left);
        const int dy = (key == Qt::Key_Down) - (key == Qt::Key_Up);
        if ((dx || dy)
            && (mods == Qt::NoModifier || mods == Qt::ShiftModifier || mods == Qt::ControlModifier
                || (dx && mods == Qt::AltModifier))) {
            if (pressKey) {
                doc->stopViewCameraAnimation();
                if (mods == Qt::ControlModifier) {
                    const auto delta = physical(QPoint(dx, -dy) * 20);
                    doc->v3dView()->Pan(delta.x(), delta.y());
                }
                else {
                    if (!pinned)
                        pivot = modelCenter();
                    const double angle = mods == Qt::ShiftModifier ? pi / 2 : pi / 12;
                    if (mods == Qt::AltModifier)
                        rotate(0., 0., angle * dx);
                    else
                        rotate(-angle * dx, angle * dy);
                }
                owner->view()->redraw();
            }
            return true;
        }
        for (auto action : views->actions()) {
            if (!action->isSeparator() && action->shortcut() == QKeySequence(int(mods) | key)) {
                if (pressKey)
                    action->trigger();
                return true;
            }
        }
        return false;
    }
    void drag(QPoint p, bool fine)
    {
        auto& j = robot->joints[dragId];
        const gp_Pnt origin = gp::Origin().Transformed(j.frame);
        const gp_Dir axis = j.axis.Transformed(j.frame);
        const QPointF mouseDelta = p - last;
        double dq = 0;
        if (j.linear()) {
            const auto dir = (project(origin.Translated(gp_Vec(axis) * 100)) - project(origin)) / 100.;
            const double length2 = QPointF::dotProduct(dir, dir);
            dq = length2 > 1.e-6 ? QPointF::dotProduct(mouseDelta, dir) / length2
                                 : mouseDelta.x() * doc->v3dView()->Convert(1);
        }
        else {
            gp_Trsf r;
            r.SetRotation(gp_Ax1(origin, axis), j.q - initial);
            auto pos = grab.Transformed(r);
            gp_Vec tangent = gp_Vec(axis).Crossed(gp_Vec(origin, pos));
            const auto dir = project(pos.Translated(tangent)) - project(pos);
            const auto a = QPointF(last) - project(origin), b = QPointF(p) - project(origin);
            const double alignment = axis.Dot(doc->v3dView()->Camera()->Direction());
            if (std::abs(alignment) > .87 && std::hypot(a.x(), a.y()) > 10 && std::hypot(b.x(), b.y()) > 10) {
                const double turn = std::atan2(a.x() * b.y() - a.y() * b.x(), QPointF::dotProduct(a, b));
                dq = alignment > 0 ? turn : -turn;
            }
            else if (QPointF::dotProduct(dir, dir) > 64) {
                dq = QPointF::dotProduct(mouseDelta, dir) / QPointF::dotProduct(dir, dir);
            }
            else {
                dq = (mouseDelta.x() - mouseDelta.y()) * .008;
            }
        }
        dq *= sensitivity->factor();
        if (!j.linear())
            dq = std::clamp(dq, -pi / 3, pi / 3);
        if (fine)
            dq *= .1;
        change(dragId, j.q + dq);
    }
    void choose(QPoint p, bool multi)
    {
        auto scene = doc->graphicsScene();
        auto at = physical(p);
        scene->highlightAt(at.x(), at.y(), doc->v3dView());
        if (!doc->processAction(scene->currentHighlightedOwner())) {
            auto prev = scene->selectionMode();
            scene->setSelectionMode(multi ? Scene::SelectionMode::Multi : Scene::SelectionMode::Single);
            scene->select();
            scene->setSelectionMode(prev);
        }
        owner->view()->redraw();
    }
    void boxSelect(QPoint end, bool multi)
    {
        const auto sel = doc->graphicsScene()->mainSelector();
        auto box = QRect(physical(press), physical(end)).normalized();
        if (box.width() < 3 || box.height() < 3)
            return;
        sel->AllowOverlapDetection(end.x() < press.x());
        sel->Pick(box.left(), box.top(), box.right(), box.bottom(), doc->v3dView());
        std::set<TreeNodeId> ids;
        for (int i = 1; i <= sel->NbPicked(); ++i) {
            const auto entity = sel->Picked(i);
            if (entity && entity->HasSelectable()) {
                auto id = doc->nodeFromGraphicsObject(GraphicsObjectPtr::DownCast(entity->Selectable()));
                if (id)
                    ids.insert(id);
            }
        }
        sel->AllowOverlapDetection(false);
        sel->ClearPicked();
        auto model = doc->guiApplication()->selectionModel();
        if (!multi)
            model->clear();
        for (auto id : ids)
            model->add(ApplicationItem({ doc->document(), id }));
        owner->view()->redraw();
    }
    void popup(QPoint p)
    {
        auto menu = new QMenu(view);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        auto add
            = [&](QString text, auto fn) { connect(menu->addAction(text), &QAction::triggered, this, fn); };
        if (dragId >= 0) {
            const int id = dragId;
            focusJoint(id);
            add("Reset " + robot->joints[id].name, [=] {
                if (robot)
                    change(id, 0);
            });
        }
        if (robot)
            add("Reset robot pose", [this] { resetPose(); });
        if (picked) {
            const auto id = picked;
            auto selected = doc->guiApplication()->selectionModel();
            ApplicationItem hit({ doc->document(), id });
            if (!selected->isSelected(hit)) {
                selected->clear();
                selected->add(hit);
            }
            add("Hide component\tTab", [=] {
                doc->setNodeVisible(id, false);
                owner->view()->redraw();
            });
            add("Isolate selection\tI", [=] {
                std::vector<TreeNodeId> ids;
                for (auto& item : selected->selectedItems())
                    if (item.isDocumentTreeNode() && item.document() == doc->document())
                        ids.push_back(item.documentTreeNode().id());
                if (ids.empty())
                    return;
                for (auto n : doc->document()->allEntityNodeIds())
                    doc->setNodeVisible(n, false);
                for (auto n : ids)
                    doc->setNodeVisible(n, true);
                owner->view()->redraw();
            });
        }
        add("Show all\tCtrl+Shift+Tab", [=] {
            for (auto id : doc->document()->allEntityNodeIds())
                doc->setNodeVisible(id, true);
            owner->view()->redraw();
        });
        menu->addSeparator();
        add("Zoom to fit", [this] { fit(); });
        add("Isometric", [this] { doc->setViewCameraOrientation(V3d_XposYnegZpos); });
        menu->popup(view->mapToGlobal(p));
    }
    void cancel()
    {
        button = Qt::NoButton;
        dragId = -1;
        moved = false;
        picked = 0;
        if (band)
            band->hide();
        if (gesture)
            gesture->hide();
        view->unsetCursor();
    }
    void begin(QMouseEvent* e)
    {
        cancel();
        doc->stopViewCameraAnimation();
        view->setFocus(Qt::MouseFocusReason);
        button = e->button();
        last = press = e->pos();
        if (button == Qt::LeftButton)
            normalNode = 0;
        if (button == Qt::MiddleButton) {
            if (!pinned)
                pivot = modelCenter();
            menuOrbit->reload();
            orbitSpeed = menuOrbit->factor();
        }
        auto at = physical(press);
        auto selector = doc->graphicsScene()->mainSelector();
        selector->Pick(at.x(), at.y(), doc->v3dView());
        if (selector->NbPicked()) {
            auto hit = selector->Picked(1);
            if (hit && hit->HasSelectable()) {
                picked = doc->nodeFromGraphicsObject(GraphicsObjectPtr::DownCast(hit->Selectable()));
                grab = selector->PickedPoint(1);
                if (picked && button == Qt::LeftButton) {
                    const auto& n = selector->PickedData(1).Normal;
                    const auto obj = GraphicsObjectPtr::DownCast(hit->Selectable());
                    const auto inv = obj->Transformation().Inverted();
                    const auto camera = doc->v3dView()->Camera();
                    const auto ray = camera->IsOrthographic() ? camera->Direction()
                                                              : gp_Dir(gp_Vec(camera->Eye(), grab));
                    localRay = gp_Lin(grab, ray).Transformed(inv);
                    localNormal = gp_Vec(n.x(), n.y(), n.z()).Transformed(inv);
                    normalNode = picked;
                }
            }
        }
        if (!robot || !picked || button == Qt::MiddleButton
            || (e->modifiers() != Qt::NoModifier && e->modifiers() != Qt::ShiftModifier))
            return;
        for (const auto& obj : objects)
            if (obj.id == picked) {
                dragId = robot->driver(obj.link);
                if (dragId >= 0) {
                    auto& j = robot->joints[dragId];
                    if (button == Qt::RightButton && j.linear())
                        dragId = -1;
                    else {
                        initial = j.q;
                        focusJoint(dragId);
                    }
                }
                break;
            }
    }
    void move(QPoint p, Qt::KeyboardModifiers mods)
    {
        if (!moved && (p - press).manhattanLength() < 4)
            return;
        moved = true;
        auto v = doc->v3dView();
        if (button == Qt::MiddleButton) {
            QPoint delta = physical(p - last);
            if (mods.testFlag(Qt::ControlModifier)) {
                view->setCursor(Qt::SizeAllCursor);
                v->Pan(delta.x(), -delta.y());
            }
            else if (mods.testFlag(Qt::ShiftModifier)) {
                view->setCursor(Qt::SizeVerCursor);
                zoomAt(view->rect().center(), std::exp((p.y() - last.y()) * .008));
            }
            else if (mods.testFlag(Qt::AltModifier)) {
                rotate(0., 0., (p.x() - last.x()) * .01 * orbitSpeed);
            }
            else {
                view->setCursor(Qt::ClosedHandCursor);
                rotate((last.x() - p.x()) * pi * orbitSpeed / std::max(100, view->width()),
                    (p.y() - last.y()) * pi * orbitSpeed / std::max(100, view->height()));
            }
            owner->view()->redraw();
        }
        else if (dragId >= 0) {
            view->setCursor(Qt::ClosedHandCursor);
            drag(p, mods.testFlag(Qt::ShiftModifier));
        }
        else if (!picked && button == Qt::LeftButton) {
            if (!band)
                band = new QRubberBand(QRubberBand::Rectangle, owner);
            band->setGeometry(QRect(view->mapTo(owner, press), view->mapTo(owner, p)).normalized());
            band->show();
        }
        else if (!picked && button == Qt::RightButton) {
            if (!gesture) {
                gesture = new QLabel(owner);
                gesture->setAlignment(Qt::AlignCenter);
                gesture->setAttribute(Qt::WA_TransparentForMouseEvents);
                gesture->setStyleSheet("color:white;background:rgba(24,33,45,220);border:1px solid "
                                       "#8ba6c3;border-radius:12px;padding:8px;");
            }
            auto a = p - press;
            QString label = std::abs(a.x()) > std::abs(a.y()) ? (a.x() > 0 ? "Right" : "Left")
                                                              : (a.y() > 0 ? "Bottom" : "Top");
            gesture->setText("↑ Top\n← Left     " + label + "     Right →\n↓ Bottom");
            gesture->adjustSize();
            gesture->move(view->mapTo(owner, press) - gesture->rect().center());
            gesture->show();
            gesture->raise();
        }
        last = p;
    }
    void finish(QMouseEvent* e)
    {
        const auto p = e->pos();
        const bool multi = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
        if (button == Qt::MiddleButton && !moved) {
            pinned = picked != 0;
            if (pinned)
                pivot = grab;
        }
        else if (button == Qt::LeftButton) {
            if (!moved)
                choose(p, multi);
            else if (!picked)
                boxSelect(p, multi);
        }
        else if (button == Qt::RightButton) {
            if (!moved)
                popup(p);
            else if (!picked && (p - press).manhattanLength() > 28) {
                auto a = p - press;
                auto dir = std::abs(a.x()) > std::abs(a.y()) ? (a.x() > 0 ? V3d_Xpos : V3d_Xneg)
                                                             : (a.y() > 0 ? V3d_Zneg : V3d_Zpos);
                doc->setViewCameraOrientation(dir);
            }
        }
        cancel();
    }
    bool eventFilter(QObject* target, QEvent* e) override
    {
        if (target != view || owner->controller()->navigationStyle() != Style::SolidWorks)
            return false;
        switch (e->type()) {
        case QEvent::Show:
        case QEvent::WindowActivate:
            // Another document or Mayo window may have changed the shared preference.
            if (sensitivity)
                sensitivity->reload();
            if (orbit)
                orbit->reload();
            return false;
        case QEvent::Wheel: {
            auto wheel = static_cast<QWheelEvent*>(e);
            double steps = wheel->angleDelta().y() / 120.;
            if (!steps)
                steps = wheel->pixelDelta().y() / 80.;
            if (wheel->modifiers().testFlag(Qt::ShiftModifier))
                steps *= 2;
            reverse = QSettings().value("robot/reverseWheel", false).toBool();
            if (reverse)
                steps = -steps;
            if (steps)
                zoomAt(wheel->position().toPoint(), std::pow(1.18, std::clamp(steps, -12., 12.)));
            e->accept();
            return true;
        }
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseButtonPress: {
            auto mouse = static_cast<QMouseEvent*>(e);
            if (mouse->button() != Qt::MiddleButton
                && (measure->isChecked()
                    || (mouse->button() != Qt::LeftButton && mouse->button() != Qt::RightButton)))
                return false;
            if (e->type() == QEvent::MouseButtonDblClick && mouse->button() == Qt::MiddleButton) {
                cancel();
                fit();
            }
            else
                begin(mouse);
            return true;
        }
        case QEvent::MouseMove:
            if (button == Qt::NoButton)
                return false;
            move(static_cast<QMouseEvent*>(e)->pos(), static_cast<QMouseEvent*>(e)->modifiers());
            return true;
        case QEvent::MouseButtonRelease: {
            auto mouse = static_cast<QMouseEvent*>(e);
            if (button == Qt::NoButton)
                return mouse->button() == Qt::MiddleButton;
            if (mouse->button() == button)
                finish(mouse);
            return true;
        }
        case QEvent::ShortcutOverride:
        case QEvent::KeyPress:
            if (button == Qt::NoButton && viewKey(static_cast<QKeyEvent*>(e))) {
                e->accept();
                return true;
            }
            if (e->type() == QEvent::KeyPress && button != Qt::NoButton
                && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
                if (dragId >= 0)
                    change(dragId, initial);
                cancel();
                return true;
            }
            return false;
        case QEvent::Hide:
        case QEvent::WindowDeactivate:
            if (button != Qt::NoButton)
                cancel();
            return false;
        default:
            return false;
        }
    }
};
} // namespace
void installRobotControls(WidgetGuiDocument* w, QHBoxLayout* tools, ButtonFlat* e, ButtonFlat* m)
{
    new Controls(w, tools, e, m);
}
} // namespace Mayo
