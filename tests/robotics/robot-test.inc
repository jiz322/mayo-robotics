// SPDX-License-Identifier: BSD-2-Clause
#include <QMenu>
#include <stdexcept>
#include <cmath>
#include "visibility-test.inc"
#include "widget_gui_document.h"
#include "widget_occ_view_controller.h"
#include <QToolButton>
#include <QPushButton>
#include <QDoubleSpinBox>
#include <QSlider>
#include <QWheelEvent>
#include <QFile>
#include <QTextStream>
#include <QTreeWidget>
#include <QWindow>
#include <QAbstractButton>
namespace Mayo {
static int checkRobot(MainWindow& mw)
{
    if (QCoreApplication::arguments().last().endsWith(".step"))
        return visibilityTest(mw);
    QFile file("robot-qa.txt");
    file.open(QIODevice::WriteOnly | QIODevice::Text);
    QTextStream out(&file);
    auto check = [&](bool ok, const char* msg) {
        out << (ok ? "OK  " : "FAIL ") << msg << "\n";
        out.flush();
        if (!ok)
            throw std::runtime_error(msg);
    };
    auto pump = []() { QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents); };
    try {
        auto w = mw.findChild<WidgetGuiDocument*>();
        check(w, "Document view");
        auto g = w->guiDocument();
        auto v = g->v3dView();
        auto d = g->document();
        auto robot = d->robot;
        auto vw = w->view()->widget();
        out << "size " << vw->width() << "x" << vw->height() << " dpi " << vw->devicePixelRatioF()
            << " root count " << d->entityCount() << "\n";
        auto capture = [&](QString path) {
            pump();
            mw.grab().save(path);
        };
        capture("start.png");
        check(w->controller()->navigationStyle() == View3dNavigationStyle::SolidWorks, "SOLIDWORKS default");
        check(bool(robot), "Parsed URDF");
        auto& r = *robot;
        out << r.name << "  links " << r.links.size() << " joints " << r.joints.size() << " notes "
            << r.warnings.join("; ") << "\n";
        check(r.warnings.isEmpty(), "No missing assets");
        bool big = r.name.startsWith("big_thigh_s33");
        auto field = [&](QString name) {
            auto p = w->findChild<QDoubleSpinBox*>("value_" + name);
            if (!p)
                throw std::runtime_error(("Missing spin " + name).toStdString());
            return p;
        };
        auto index = [&](QString name) {
            for (int i : r.order)
                if (r.joints[i].name == name)
                    return i;
            throw std::runtime_error("Missing joint");
        };
        int controls = 0;
        for (auto i : w->findChildren<QSlider*>())
            if (i->objectName().startsWith("slider_"))
                ++controls;
        out << "controls " << controls << "\n";
        check(controls == (big ? 6 : 4), "All independently movable axes have sliders");
        auto reset = w->findChild<QPushButton*>("resetPose");
        check(reset, "Reset button");
        struct Obj {
            int link;
            TreeNodeId id;
            GraphicsObjectPtr p;
            gp_Trsf local;
        };
        std::vector<Obj> os;
        int total = 0;
        g->foreachGraphicsObject(d->firstEntityNodeId(), [&](GraphicsObjectPtr o) {
            ++total;
            auto id = g->nodeFromGraphicsObject(o);
            auto label = d->modelTreeNodeLabel(id);
            for (int i = 0; i < int(r.links.size()); ++i)
                for (auto& a : r.links[i].visuals)
                    if (a.instance == label)
                        os.push_back({ i, id, o, a.local });
        });
        out << "objects " << total << " mapped " << os.size() << "\n";
        check(total == (big ? 55 : 8) && int(os.size()) == total, "Every visual maps to a rendered instance");
        auto consistent = [&] {
            for (auto& obj : os) {
                gp_Trsf t = obj.p->LocalTransformation();
                gp_Trsf wanted = r.links[obj.link].world * obj.local;
                for (int i = 1; i <= 3; ++i)
                    for (int k = 1; k <= 4; ++k)
                        if (std::abs(t.Value(i, k) - wanted.Value(i, k)) > 1.e-5) {
                            out << "Mismatch " << r.links[obj.link].name << " (" << i << "," << k << ") "
                                << t.Value(i, k) << " vs " << wanted.Value(i, k) << "\n";
                            return false;
                        }
            }
            return true;
        };
        check(consistent(), "Loaded positions and RPY match the scene");
        if (big) {
            const auto knee = r.joints[index("knee1")].child, other = r.joints[index("knee2")].child;
            auto pos = [&](int i) { return gp_Pnt(100, 200, 300).Transformed(r.links[i].world); };
            auto a = pos(knee), b = pos(other);
            field("hip_roll1")->setValue(18.0);
            check(a.Distance(pos(knee)) > 1. && b.Distance(pos(other)) < 1.e-7,
                "Hip moves its descendants only");
            field("hip_pitch1")->setValue(47.);
            field("knee1")->setValue(-84.);
            capture("posed.png");
            check(consistent(), "All 55 visuals follow the pose");
            field("knee2")->setValue(-200);
            check(std::abs(r.joints[index("knee2")].q + 1.4) < .00002, "Knee limit");
            w->findChild<QSlider*>("slider_knee1")->setValue(10000);
            check(std::abs(r.joints[index("knee1")].q - 1.4) < .00001, "Slider to upper limit");
            reset->click();
            check(a.Distance(pos(knee)) < 1.e-7 && consistent(), "Reset entire kinematic chain");
        }
        else {
            field("turntable")->setValue(370.);
            field("elbow")->setValue(-20);
            field("reach")->setValue(82.5);
            field("grip")->setValue(20.);
            check(std::abs(r.joints[index("turntable")].q - 370 * 3.141592653589793 / 180.) < 1.e-6,
                "Continuous joint past one turn");
            check(r.joints[index("reach")].q == 82.5 && r.joints[index("paired")].q == 20,
                "Prismatic mm and mimic");
            check(consistent(), "Fixed chain and primitive placements");
            capture("posed.png");
            reset->click();
        }
        auto input
            = [&](QEvent::Type t, QPoint p, Qt::MouseButton b, Qt::KeyboardModifiers mods = Qt::NoModifier) {
                  QMouseEvent e(t, p, p, vw->mapToGlobal(p), t == QEvent::MouseMove ? Qt::NoButton : b,
                      t == QEvent::MouseButtonRelease ? Qt::NoButton : b, mods);
                  QCoreApplication::sendEvent(vw, &e);
              };
        auto swipe
            = [&](Qt::MouseButton b, QPoint a, QPoint end, Qt::KeyboardModifiers mods = Qt::NoModifier) {
                  input(QEvent::MouseButtonPress, a, b, mods);
                  for (int k = 1; k <= 4; ++k)
                      input(QEvent::MouseMove, a + (end - a) * k / 4, b, mods);
                  input(QEvent::MouseButtonRelease, end, b, mods);
                  pump();
              };
        auto at = [&](QPoint p) {
            p = p * vw->devicePixelRatioF();
            return g->visibilityNodeAt(p.x(), p.y(), false);
        };
        auto find = [&](int j) {
            for (int y = 65; y < vw->height() - 10; y += 9)
                for (int x = 12; x < vw->width() - 10; x += 9) {
                    auto id = at({ x, y });
                    if (!id)
                        continue;
                    for (auto& obj : os)
                        if (obj.id == id && r.driver(obj.link) == j)
                            return QPoint(x, y);
                }
            return QPoint(-1, -1);
        };
        auto testId = index(big ? "knee1" : "elbow");
        auto a = find(testId);
        out << "drag " << a.x() << "," << a.y() << "\n";
        check(a.x() >= 0, "Found draggable rendered link");
        auto hit = at(a);
        swipe(Qt::LeftButton, a, a);
        check(g->guiApplication()->selectionModel()->isSelected(ApplicationItem({ d, hit })),
            "Left click selects");
        swipe(Qt::LeftButton, a, a, Qt::ControlModifier);
        check(!g->guiApplication()->selectionModel()->isSelected(ApplicationItem({ d, hit })),
            "Ctrl-click toggles");
        input(QEvent::MouseButtonPress, a, Qt::LeftButton);
        input(QEvent::MouseMove, a + QPoint(34, -8), Qt::LeftButton);
        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(vw, &esc);
        input(QEvent::MouseButtonRelease, a + QPoint(34, -8), Qt::LeftButton);
        check(std::abs(r.joints[testId].q) < .00001 && consistent(), "Esc cancels joint motion");
        swipe(Qt::LeftButton, a, a + QPoint(34, -8));
        check(std::abs(r.joints[testId].q) > .00001 && consistent(), "Left drag updates actual scene");
        reset->click();
        pump();
        swipe(Qt::RightButton, a, a + QPoint(6, 26));
        check(std::abs(r.joints[testId].q) > .00001 && consistent(), "Right drag rotates joint");
        g->setNodeVisible(hit, false);
        reset->click();
        pump();
        check(at(a) != hit
                && g->visibilityNodeAt(
                       qRound(a.x() * vw->devicePixelRatioF()), qRound(a.y() * vw->devicePixelRatioF()), true)
                    == hit,
            "Hidden component follows joint and remains recoverable");
        g->setNodeVisible(hit, true);
        pump();
        check(at(a) == hit && consistent(), "Restored link can be picked again");
        reset->click();
        pump();
        auto cam = v->Camera();
        double sc = cam->Scale();
        auto wheel = [&](int steps) {
            QWheelEvent e(a, vw->mapToGlobal(a), {}, QPoint(0, steps * 120), Qt::NoButton, Qt::NoModifier,
                Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(vw, &e);
        };
        wheel(-1);
        check(cam->Scale() < sc && at(a) == hit, "Wheel down zooms in at cursor");
        wheel(1);
        check(std::abs(cam->Scale() - sc) < 1.e-6, "Wheel up zooms out");
        auto rev = w->findChild<QToolButton*>("navigationMode")->menu()->actions().last();
        rev->trigger();
        wheel(1);
        const bool reversed = cam->Scale() < sc;
        wheel(-1);
        rev->trigger();
        check(reversed && std::abs(cam->Scale() - sc) < 1.e-6, "Reverse wheel preference");
        auto center = cam->Center();
        auto direction = cam->Direction();
        swipe(Qt::MiddleButton, a, a + QPoint(34, 32), Qt::ControlModifier);
        check(center.Distance(cam->Center()) > 1.e-6 && direction.Angle(cam->Direction()) < 1.e-6,
            "Ctrl-middle pan");
        swipe(Qt::MiddleButton, a, a + QPoint(12, -22), Qt::ShiftModifier);
        check(cam->Scale() < sc, "Shift-middle zoom");
        const auto up = cam->OrthogonalizedUp(), right = cam->SideRight();
        const double pi = std::acos(-1.);
        swipe(Qt::MiddleButton, a, a + QPoint(0, 40));
        check(std::abs(direction.AngleWithRef(cam->Direction(), right) - 40 * pi / vw->height()) < 1.e-6,
            "Downward orbit reverses vertical rotation");
        swipe(Qt::MiddleButton, a + QPoint(0, 40), a);
        check(direction.Angle(cam->Direction()) < 1.e-6 && up.Angle(cam->OrthogonalizedUp()) < 1.e-6,
            "Upward orbit restores the original orientation");
        swipe(Qt::MiddleButton, a, a + QPoint(40, 0));
        check(std::abs(direction.AngleWithRef(cam->Direction(), up) + 40 * pi / vw->width()) < 1.e-6,
            "Rightward orbit retains horizontal rotation");
        swipe(Qt::MiddleButton, a + QPoint(40, 0), a);
        check(direction.Angle(cam->Direction()) < 1.e-6 && up.Angle(cam->OrthogonalizedUp()) < 1.e-6,
            "Leftward orbit restores the original orientation");
        swipe(Qt::MiddleButton, a, a + QPoint(45, 27));
        check(direction.Angle(cam->Direction()) > .01, "Middle orbit");
        input(QEvent::MouseButtonDblClick, a, Qt::MiddleButton);
        input(QEvent::MouseButtonRelease, a, Qt::MiddleButton);
        pump();
        check(find(testId).x() >= 0, "Middle double-click fits");
        auto toggle = w->findChild<QToolButton*>("toggleJoints");
        toggle->click();
        pump();
        check(!field(r.joints[testId].name)->isVisible(), "Collapse panel");
        toggle->click();
        pump();
        check(field(r.joints[testId].name)->isVisible(), "Restore panel");
        auto m = w->findChild<QToolButton*>("navigationMode");
        m->menu()->actions().at(1)->trigger();
        check(
            w->controller()->navigationStyle() == View3dNavigationStyle::Mayo, "Can switch to original mode");
        m->menu()->actions().at(0)->trigger();
        check(w->controller()->navigationStyle() == View3dNavigationStyle::SolidWorks,
            "Can switch back to SOLIDWORKS mode");
        out << "PASS\n";
        return 0;
    }
    catch (const Standard_Failure& e) {
        out << "OCCT " << e.GetMessageString() << "\n";
    }
    catch (const std::exception& e) {
        out << "Exception " << e.what() << "\n";
    }
    return 11;
}
} // namespace Mayo
