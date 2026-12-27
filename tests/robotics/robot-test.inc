// SPDX-License-Identifier: BSD-2-Clause
#include "step_motion.h"
#include <QJsonArray>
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
    if (QCoreApplication::arguments().last().endsWith("cube.step"))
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
        bool step = !StepMotion::stepPath(g).isEmpty();
        if (step) {
            auto motion = w->findChild<QToolButton*>("stepMotion");
            check(motion && motion->isVisible(), "STEP motion menu");
            out << "Motion " << motion->toolTip() << "\n";
            StepMotion::saveStructure(g, "export.assembly.json");
            check(QFile::exists("export.assembly.json"), "Export STEP assembly");
        }
        check(bool(robot), "Loaded kinematics");
        auto& r = *robot;
        out << r.name << "  links " << r.links.size() << " joints " << r.joints.size() << " notes "
            << r.warnings.join("; ") << "\n";
        check(r.warnings.isEmpty(), "No missing assets");
        const bool indexer = step && r.name == "Indexing arm";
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
        check(controls == (big ? 6 : indexer ? 2 : 4), "All independently movable axes have sliders");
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
            if (step) {
                const int link = r.stepLinks.value(id, -1);
                if (link >= 0)
                    os.push_back({ link, id, o, r.links[link].world.Inverted() * o->LocalTransformation() });
                return;
            }
            auto label = d->modelTreeNodeLabel(id);
            for (int i = 0; i < int(r.links.size()); ++i)
                for (auto& a : r.links[i].visuals)
                    if (a.instance == label)
                        os.push_back({ i, id, o, a.local });
        });
        out << "objects " << total << " mapped " << os.size() << "\n";
        check(total
                    == (big           ? (step ? 56 : 55)
                            : indexer ? 11
                                      : 8)
                && int(os.size()) == total,
            "Every visual maps to a rendered instance");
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
        if (indexer) {
            const bool urdf = StepMotion::stepPath(g).endsWith(".stp", Qt::CaseInsensitive);
            check(r.motionPath.endsWith(urdf ? ".urdf" : ".joints.json"), "Selected intended sidecar");
            auto original = StepMotion::structure(g);
            const auto nodes = original.value("components").toArray();
            check(nodes.size() == 15, "Collapsed reference and product pairs");
            QString capId;
            int caps = 0;
            bool cylinders = false;
            for (const auto& value : nodes) {
                const auto v = value.toObject();
                if (v.value("name").toString() == "Cap") {
                    capId = v.value("id").toString();
                    ++caps;
                }
                if (!v.value("cylinders").toArray().isEmpty())
                    cylinders = true;
            }
            check(caps == 2 && cylinders, "Duplicate names and analytic cylinders exported");
            std::vector<gp_Trsf> rest;
            for (const auto& item : os)
                rest.push_back(item.p->LocalTransformation());
            field("swing")->setValue(90.);
            field("extend")->setValue(25.);
            check(consistent(), "STEP group placements follow both joints");
            bool ok = true;
            for (size_t i = 0; i < os.size(); ++i) {
                const gp_Trsf delta = os[i].p->LocalTransformation() * rest[i].Inverted();
                const auto key = r.links[os[i].link].name;
                gp_Pnt p(129, -8, 16);
                const gp_Pnt expected = key == "Base" ? p : gp_Pnt(20, key == "Arm" ? 101 : 126, 16);
                ok = ok && p.Transformed(delta).Distance(expected) < 1.e-6;
            }
            check(ok, "Independent 90 degree pivot and 25 mm travel on a rotated axis");
            check(
                StepMotion::structure(g) == original, "Export reports original placements even while posed");
            field("swing")->setValue(38.);
            field("extend")->setValue(24.);
            QKeyEvent fitKey(QEvent::KeyPress, Qt::Key_F, Qt::NoModifier);
            QCoreApplication::sendEvent(vw, &fitKey);
            capture("posed.png");
            field("extend")->setValue(105.);
            check(r.joints[index("extend")].q == 35, "Prismatic travel clamped");
            reset->click();
            check(consistent(), "Reset STEP model");
            auto attempt = [&](QString selector, QString axis) -> QString {
                const auto json = QString(
                    R"({"joints":[{"name":"test","type":"continuous","parent":"$world","child":"tip","origin_mm":[0,0,0],"axis":%1}],"bindings":{"tip":"%2"}})")
                                      .arg(axis, selector);
                QFile f("test.joints.json");
                if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    throw std::runtime_error("Test file");
                f.write(json.toUtf8());
                f.close();
                try {
                    auto parsed = StepMotion::load(g, f.fileName());
                    return QString::number(parsed->stepLinks.size());
                }
                catch (const std::exception& e) {
                    return QString::fromUtf8(e.what());
                }
            };
            check(attempt("Cap", "[0,0,1]").contains("Ambiguous"), "Reject ambiguous name");
            check(attempt(capId, "[0,0,1]") == "1", "Occurrence ID binds one component");
            check(attempt("Missing", "[0,0,1]").contains("No STEP component"), "Reject unknown component");
            check(attempt(capId, "[0,0,0]").contains("Zero axis"), "Reject zero axis");
            check(d->robot == robot && consistent(), "Failed loads leave pose intact");
        }
        else if (big) {
            const auto knee = r.joints[index("knee1")].child, other = r.joints[index("knee2")].child;
            auto pos = [&](int i) { return gp_Pnt(100, 200, 300).Transformed(r.links[i].world); };
            auto a = pos(knee), b = pos(other);
            field("hip_roll1")->setValue(18.0);
            check(a.Distance(pos(knee)) > 1. && b.Distance(pos(other)) < 1.e-7,
                "Hip moves its descendants only");
            field("hip_pitch1")->setValue(47.);
            field("knee1")->setValue(-84.);
            capture("posed.png");
            check(consistent(), "Every rendered part follows the pose");
            if (step) {
                QFile f("matrices.txt");
                f.open(QIODevice::WriteOnly | QIODevice::Truncate);
                QTextStream lines(&f);
                lines.setRealNumberPrecision(16);
                for (const auto& o : os) {
                    lines << o.id;
                    const auto& t = o.p->LocalTransformation();
                    for (int row = 1; row <= 3; ++row)
                        for (int c = 1; c <= 4; ++c)
                            lines << " " << t.Value(row, c);
                    lines << "\n";
                }
            }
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
                        if (obj.id == id && r.driver(obj.link) == j && at({ x - 5, y }) == id
                            && at({ x + 5, y }) == id && at({ x, y - 5 }) == id && at({ x, y + 5 }) == id)
                            return QPoint(x, y);
                }
            return QPoint(-1, -1);
        };
        auto testId = index(big ? "knee1" : indexer ? "swing" : "elbow");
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
        const gp_Pnt anchor(2. * a.x() / vw->width() - 1., 1. - 2. * a.y() / vw->height(), 0.);
        const auto worldAnchor = cam->UnProject(anchor);
        wheel(-1);
        const auto projected = cam->Project(worldAnchor);
        check(std::hypot(projected.X() - anchor.X(), projected.Y() - anchor.Y()) < 1.e-6,
            "Wheel preserves projected point under cursor");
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
        if (step) {
            auto menu = w->findChild<QToolButton*>("stepMotion")->menu();
            menu->findChild<QAction*>("detachMotion")->trigger();
            pump();
            check(!d->robot && consistent(), "Detach restores the STEP assembly");
            menu->findChild<QAction*>("reloadMotion")->trigger();
            pump();
            check(d->robot && d->robot->stepLinks.size() == total, "Reload finds STEP links");
        }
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
