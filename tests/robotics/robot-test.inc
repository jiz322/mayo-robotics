// SPDX-License-Identifier: BSD-2-Clause
#include "step_motion.h"
#include <QJsonArray>
#include <QMenu>
#include <stdexcept>
#include <cmath>
#include "visibility-test.inc"
#include "widget_gui_document.h"
#include "widget_occ_view_controller.h"
#include "issue_arrows.h"
#include <QToolButton>
#include <QPushButton>
#include <QDoubleSpinBox>
#include <QSettings>
#include <StdSelect_ViewerSelector3d.hxx>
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
        if (indexer) {
            // Review the moving assembly using the same viewport input as an actual user.
            auto toggle = w->findChild<ButtonFlat*>("issueArrows");
            check(toggle, "Annotation toggle available");
            toggle->setChecked(true);
            auto marks = w->issueArrows();
            auto note = w->findChild<QPlainTextEdit*>("issueComment");
            check(marks && note, "Annotation overlay and editor available");
            auto tool = [&](const char* name) {
                auto button = w->findChild<QToolButton*>(name);
                check(button && button->isVisible() && button->isEnabled(), name);
                button->click();
            };
            swipe(Qt::LeftButton, {482, 180}, {370, 350});
            note->setPlainText("Widen this slot by 1 mm.");
            tool("markCircle");
            swipe(Qt::LeftButton, {210, 255}, {270, 255});
            note->setPlainText("Check clearance around the pivot cap.");
            tool("markRectangle");
            swipe(Qt::LeftButton, {536, 434}, {695, 636});
            note->setPlainText("Check the pin at full extension.");
            tool("markDraw");
            auto stroke = [&](const std::vector<QPoint>& points) {
                input(QEvent::MouseButtonPress, points.front(), Qt::LeftButton);
                for (auto p : points)
                    input(QEvent::MouseMove, p, Qt::LeftButton);
                input(QEvent::MouseButtonRelease, points.back(), Qt::LeftButton);
            };
            stroke({{184, 494}, {204, 503}, {227, 511}, {256, 518}, {288, 522}, {321, 523},
                    {357, 521}, {391, 515}, {424, 505}, {454, 492}, {480, 477}});
            stroke({{448, 470}, {482, 476}, {471, 508}});
            capture("drawing.png");
            tool("finishDrawing");
            note->setPlainText("Check clearance through this sweep.");
            check(marks->count() == 4 && marks->firstNumber() == 1 && marks->lastNumber() == 4
                    && consistent() && r.joints[index("swing")].q == 0 && r.joints[index("extend")].q == 0,
                "All annotation tools share numbers and leave the STEP pose unchanged");
            capture("annotations.png");
            QTemporaryDir project(QDir::current().filePath("review-XXXXXX"));
            check(project.isValid(), "Temporary annotation project");
            const auto source = d->filePath();
            d->setFilePath(filepathFrom(project.filePath("indexer.step")));
            tool("issueScreenshot");
            auto confirmation = vw->findChild<QLabel*>("screenshotSaved");
            check(confirmation && confirmation->isVisible() && vw->rect().contains(confirmation->geometry()),
                "Save confirmation fits inside the view with the Joints panel open");
            capture("screenshot-saved.png");
            d->setFilePath(source);
            const auto prefix = project.filePath("Feedback/1_indexer");
            const QImage image(prefix + ".png");
            QFile notes(prefix + ".txt");
            check(!image.isNull() && notes.open(QIODevice::ReadOnly), "Mixed STEP feedback pair");
            const auto text = notes.readAll();
            check(text == marks->feedbackText().toUtf8(), "Open comment included in saved feedback");
            image.save("1_indexer.png");
            QFile output("1_indexer.txt");
            if (output.open(QIODevice::WriteOnly))
                output.write(text);
            toggle->setChecked(false);
        }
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
        auto arrowButton = w->findChild<ButtonFlat*>("issueArrows");
        check(arrowButton && !arrowButton->icon().isNull(), "Issue arrow tool available");
        arrowButton->setChecked(true);
        const double initialJoint = r.joints[testId].q;
        swipe(Qt::LeftButton, a, a + QPoint(34, -8));
        check(w->issueArrows() && w->issueArrows()->lastNumber() == (indexer ? 5 : 1)
                && r.joints[testId].q == initialJoint && consistent(),
            "Drawing over an articulated part leaves the joint in place");
        arrowButton->setChecked(false);
        swipe(Qt::LeftButton, a, a);
        check(g->guiApplication()->selectionModel()->isSelected(ApplicationItem({ d, hit })),
            "Left click selects");
        swipe(Qt::LeftButton, a, a, Qt::ControlModifier);
        check(!g->guiApplication()->selectionModel()->isSelected(ApplicationItem({ d, hit })),
            "Ctrl-click toggles");
        auto sensitivity = w->findChild<QDoubleSpinBox*>("dragSensitivity");
        auto speedSlider = w->findChild<QSlider*>("dragSensitivitySlider");
        check(sensitivity && speedSlider && sensitivity->isVisible(), "Joint drag sensitivity control");
        // Compare one mouse delta from the same pose. Later deltas follow a changing tangent.
        auto sampleDrag = [&](int id, QPoint start, QPoint delta, Qt::MouseButton button,
                              Qt::KeyboardModifiers mods = Qt::NoModifier) {
            input(QEvent::MouseButtonPress, start, button);
            input(QEvent::MouseMove, start + delta, button, mods);
            input(QEvent::MouseButtonRelease, start + delta, button, mods);
            const double q = r.joints[id].q;
            reset->click();
            pump();
            return q;
        };
        sensitivity->setValue(100);
        const QPoint delta(9, -5);
        const double normal = sampleDrag(testId, a, delta, Qt::LeftButton);
        check(std::abs(normal) > 1.e-6, "Reference joint drag");
        speedSlider->setValue(50);
        check(sensitivity->value() == 50 && QSettings().value("robot/dragSensitivity").toInt() == 50,
            "Drag preference persists through pose resets");
        check(std::abs(sampleDrag(testId, a, delta, Qt::LeftButton) - normal * .5) < 1.e-6,
            "Half-speed left drag");
        sensitivity->setValue(200);
        check(speedSlider->value() == 200
                && std::abs(sampleDrag(testId, a, delta, Qt::RightButton) - normal * 2) < 1.e-6,
            "Double-speed right drag");
        check(std::abs(sampleDrag(testId, a, delta, Qt::LeftButton, Qt::ShiftModifier) - normal * .2) < 1.e-6,
            "Shift during a drag gives one-tenth speed");
        QSettings().setValue("robot/dragSensitivity", 100);
        QEvent activated(QEvent::WindowActivate);
        QCoreApplication::sendEvent(vw, &activated);
        check(sensitivity->value() == 100 && speedSlider->value() == 100,
            "Refresh drag preference when switching windows");
        if (indexer) {
            const int linear = index("extend");
            const auto tip = find(linear);
            check(tip.x() >= 0, "Found prismatic link");
            const QPoint extension(8, 3);
            const double travel = sampleDrag(linear, tip, extension, Qt::LeftButton);
            sensitivity->setValue(50);
            check(travel > 0
                    && std::abs(sampleDrag(linear, tip, extension, Qt::LeftButton) - travel * .5) < 1.e-6,
                "Half-speed prismatic drag");
            sensitivity->setValue(100);
        }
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
        auto jointPanel = w->findChild<QWidget*>("urdfPanel");
        auto orbitSpeed = jointPanel->findChild<QDoubleSpinBox*>("orbitSensitivity");
        check(orbitSpeed && orbitSpeed->isVisible(), "Orbit sensitivity in panel");
        orbitSpeed->setValue(100);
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
        auto viewKey = [&](int key, Qt::KeyboardModifiers mods = Qt::NoModifier) {
            QKeyEvent press(QEvent::KeyPress, key, mods);
            QCoreApplication::sendEvent(vw, &press);
            QKeyEvent release(QEvent::KeyRelease, key, mods);
            QCoreApplication::sendEvent(vw, &release);
            pump();
        };
        const auto bounds = g->graphicsBoundingBox(GuiDocument::OnlyVisibleGraphics);
        const gp_Pnt modelCenter((bounds.CornerMin().XYZ() + bounds.CornerMax().XYZ()) * .5);
        const auto pi = std::acos(-1.);
        auto testOrbit = [&](int percent) {
            orbitSpeed->setValue(percent);
            const auto before = cam->Project(modelCenter);
            const auto oldDir = cam->Direction();
            swipe(Qt::MiddleButton, a, a + QPoint(64, 0));
            const auto after = cam->Project(modelCenter);
            auto error
                = std::hypot((before.X() - after.X()) * vw->width(), (before.Y() - after.Y()) * vw->height())
                / 2;
            out << "orbit " << percent << "% drift " << error << " px\n";
            check(error < 1.e-5, "Model pivot fixed in screen space");
            check(std::abs(oldDir.Angle(cam->Direction()) - 64 * pi / vw->width() * percent / 100.) < 1.e-6,
                "Orbit sensitivity scales camera rotation");
            swipe(Qt::MiddleButton, a + QPoint(64, 0), a);
        };
        wheel(-4);
        check(modelCenter.Distance(cam->Center()) > 1.e-5, "Off-center wheel zoom moves camera target");
        testOrbit(50);
        testOrbit(200);
        wheel(4);
        orbitSpeed->setValue(100);
        check(std::abs(cam->Scale() - sc) < 1.e-6, "Orbit leaves zoom unchanged");
        auto selector = g->graphicsScene()->mainSelector();
        const QPoint pixel = a * vw->devicePixelRatioF();
        selector->Pick(pixel.x(), pixel.y(), v);
        check(selector->NbPicked() > 0, "Picked a custom orbit pivot");
        const auto pin = selector->PickedPoint(1);
        swipe(Qt::MiddleButton, a, a);
        wheel(-2);
        const auto screenPin = cam->Project(pin);
        swipe(Qt::MiddleButton, a, a + QPoint(0, 56));
        const auto movedPin = cam->Project(pin);
        check(std::hypot(movedPin.X() - screenPin.X(), movedPin.Y() - screenPin.Y()) < 1.e-6,
            "Custom pivot survives wheel zoom");
        swipe(Qt::MiddleButton, a + QPoint(0, 56), a);
        viewKey(Qt::Key_F);
        testOrbit(100);
        auto center = cam->Center();
        auto direction = cam->Direction();
        swipe(Qt::MiddleButton, a, a + QPoint(34, 32), Qt::ControlModifier);
        check(center.Distance(cam->Center()) > 1.e-6 && direction.Angle(cam->Direction()) < 1.e-6,
            "Ctrl-middle pan");
        swipe(Qt::MiddleButton, a, a + QPoint(12, -22), Qt::ShiftModifier);
        check(cam->Scale() < sc, "Shift-middle zoom");
        const auto up = cam->OrthogonalizedUp(), right = cam->SideRight();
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
        const gp_Dir expectedDirs[] = { gp::DY(), gp::DY().Reversed(), gp::DX(), gp::DX().Reversed(),
            gp::DZ().Reversed(), gp::DZ(), gp_Dir(-1, 1, -1) };
        for (int i = 0; i < 7; ++i) {
            viewKey(Qt::Key_1 + i, Qt::ControlModifier);
            check(cam->Direction().IsEqual(expectedDirs[i], 1.e-6), "Standard view orientation");
        }
        const auto isoScale = cam->Scale();
        viewKey(Qt::Key_Z, Qt::ShiftModifier);
        check(cam->Scale() < isoScale, "Shift+Z zooms in");
        viewKey(Qt::Key_Z);
        check(std::abs(cam->Scale() - isoScale) < 1.e-6, "Z zooms out");
        wheel(3);
        viewKey(Qt::Key_F);
        check(std::abs(cam->Scale() - isoScale) < 1.e-6, "F restores fit");
        viewKey(Qt::Key_1, Qt::ControlModifier);
        viewKey(Qt::Key_Right);
        check(std::abs(gp::DY().Angle(cam->Direction()) - pi / 12) < 1.e-6, "Arrow rotates 15 degrees");
        g->guiApplication()->selectionModel()->clear();
        viewKey(Qt::Key_8, Qt::ControlModifier);
        check(cam->Direction().IsEqual(gp::DY(), 1.e-6), "Normal to nearest world axis");
        viewKey(Qt::Key_Up, Qt::ShiftModifier);
        check(std::abs(gp::DY().Angle(cam->Direction()) - pi / 2) < 1.e-6, "Shift+arrow rotates 90 degrees");
        viewKey(Qt::Key_7, Qt::ControlModifier);
        auto orientations = vw->findChild<QMenu*>("standardViews");
        check(orientations, "Orientation menu exists");
        orientations->setAttribute(Qt::WA_DontShowOnScreen);
        viewKey(Qt::Key_Space);
        check(orientations->isVisible(), "Space opens orientation menu");
        orientations->hide();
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
