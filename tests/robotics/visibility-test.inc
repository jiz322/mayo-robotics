// SPDX-License-Identifier: BSD-2-Clause
#include "widget_gui_document.h"
#include <QKeyEvent>
#include <QWindow>
#include <QTreeWidget>
#include <QFile>
#include <QTextStream>
#include <XCAFDoc_ShapeTool.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <QDialog>
namespace Mayo {
static int visibilityTest(MainWindow& mw)
{
    QFile file("results.txt");
    file.open(QIODevice::WriteOnly | QIODevice::Text);
    QTextStream log(&file);
    auto check = [&](bool ok, const char* desc) {
        log << (ok ? "OK   " : "FAIL ") << desc << "\n";
        log.flush();
        if (!ok)
            throw std::runtime_error(desc);
    };
    try {
        auto w = mw.findChild<WidgetGuiDocument*>();
        check(w != nullptr, "Opened STEP file in a real document view");
        auto g = w->guiDocument();
        auto d = g->document();
        check(d->entityCount() > 0, "Imported cube.step");
        auto view = w->view()->widget();
        auto v = g->v3dView();
        check(!v->Window().IsNull() && view->isVisible(), "Initialized 3D window");
        auto shapes = d->xcaf().shapeTool();
        auto assembly = shapes->NewShape();
        auto part = shapes->AddShape(BRepPrimAPI_MakeBox(16., 16., 8.).Shape(), false);
        for (gp_Vec offset : { gp_Vec(42., 0., 0.), gp_Vec(42., 0., 20.), gp_Vec(80., 0., 0.) }) {
            gp_Trsf location;
            location.SetTranslation(offset);
            shapes->AddComponent(assembly, part, TopLoc_Location(location));
        }
        shapes->UpdateAssemblies();
        d->addEntityTreeNode(assembly);
        g->stopViewCameraAnimation();
        v->SetProj(V3d_Zpos);
        v->FitAll(0.08, false);
        v->ZFitAll();
        v->MustBeResized();
        auto sel = g->guiApplication()->selectionModel();
        sel->clear();
        QPoint testViewPosition;
        auto point = [&](double x, double y, double z) {
            int px = 0, py = 0;
            v->Convert(x, y, z, px, py);
            testViewPosition = QPoint(px, py) / view->devicePixelRatioF();
            log << "Target " << px << "," << py << " on " << view->width() << "x" << view->height()
                << " ratio " << view->devicePixelRatioF() << "\n";
            log.flush();
            return g->visibilityNodeAt(px, py, false);
        };
        auto key = [&](int code, Qt::KeyboardModifiers mods = Qt::NoModifier, bool repeat = false) {
            // Position the offscreen test surface, never the user's pointer.
            auto window = mw.windowHandle();
            for (int i = 0; i < 3; ++i) {
                auto offset = view->mapFromGlobal(QCursor::pos()) - testViewPosition;
                if (offset.manhattanLength() < 2)
                    break;
                window->setPosition(window->position() + offset);
            }
            const auto actual = view->mapFromGlobal(QCursor::pos());
            if ((testViewPosition - actual).manhattanLength() > 2)
                log << "delta " << (actual - testViewPosition).x() << "," << (actual - testViewPosition).y()
                    << "\n";
            QKeyEvent press(QEvent::KeyPress, code, mods, "", repeat);
            QCoreApplication::sendEvent(view, &press);
            QKeyEvent up(QEvent::KeyRelease, code, mods, "", repeat);
            QCoreApplication::sendEvent(view, &up);
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        };
        auto all = [&] { key(Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier); };
        auto on = [&](TreeNodeId id) { return g->nodeVisibleState(id) == CheckState::On; };
        auto count = [&] {
            int n = 0;
            for (auto id : d->allEntityNodeIds())
                g->foreachGraphicsObject(
                    id, [&](GraphicsObjectPtr obj) { n += GraphicsUtils::AisObject_isVisible(obj); });
            return n;
        };
        const int total = count();
        check(total == 4, "Three instances plus the STEP part");
        auto imported = point(5, 5, 5);
        if (!imported)
            imported = point(0, 0, 0);
        check(imported != 0, "Hit the imported solid");
        key(Qt::Key_Tab);
        check(!on(imported) && count() == 3, "Tab hides imported STEP geometry");
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        check(on(imported) && count() == 4, "Shift+Tab restores STEP geometry");
        const auto other = point(88, 8, 4);
        const auto first = point(50, 8, 24);
        check(other && first && other != first, "Resolved independent assembly instances");
        key(Qt::Key_I);
        check(count() == 4, "Empty selection cannot hide the assembly");
        key(Qt::Key_Tab, Qt::NoModifier, true);
        check(count() == 4, "No auto-repeat");
        key(Qt::Key_Tab);
        check(!on(first) && on(other) && count() == 3, "Hide front instance only");
        const auto second = point(50, 8, 4);
        check(second && second != first && second != other, "Next instance is pickable");
        key(Qt::Key_Tab);
        check(!on(second) && count() == 2, "Second Tab hides next layer");
        point(68, 8, 4);
        key(Qt::Key_Tab, Qt::ShiftModifier);
        check(count() == 2, "Empty ray restores nothing");
        point(50, 8, 24);
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        check(on(first) && !on(second) && count() == 3, "Restore nearest hidden instance");
        key(Qt::Key_Tab, Qt::ShiftModifier);
        check(on(second) && count() == 4, "Restore behind visible geometry");
        sel->add(ApplicationItem({ d, other }));
        key(Qt::Key_I);
        check(count() == 1 && on(other), "I isolates selected instance");
        all();
        check(count() == 4 && on(first) && on(second), "Ctrl+Shift+Tab restores all");
        sel->add(ApplicationItem({ d, first }));
        key(Qt::Key_I);
        check(count() == 2 && on(first) && on(other), "I isolates multiple instances");
        key(Qt::Key_Tab, Qt::ShiftModifier | Qt::ControlModifier);
        check(count() == 4, "Show all with alternate Qt key encoding");
        sel->clear();
        g->setNodeVisible(other, false);
        point(88, 8, 4);
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        check(on(other) && count() == 4, "Unhide an instance hidden via the tree");
        for (int i = 0; i < 12; ++i) {
            key(Qt::Key_Tab);
            key(Qt::Key_Tab, Qt::ShiftModifier);
        }
        check(count() == 4 && point(88, 8, 4) == other, "Repeated hide/show leaves picking intact");
        v->SetProj(V3d_Xpos);
        v->FitAll(g->graphicsBoundingBox(), 0.08, false);
        point(88, 8, 4);
        key(Qt::Key_Tab);
        check(count() == 3, "Hide after changing camera orientation");
        v->SetProj(V3d_Zpos);
        v->FitAll(g->graphicsBoundingBox(), 0.08, false);
        point(88, 8, 4);
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        check(count() == 4, "Reproject hidden instance after rotating");
        auto tree = mw.findChild<QTreeWidget*>("treeWidget_Model");
        auto uncheckedCount = [&] {
            int n = 0;
            for (QTreeWidgetItemIterator it(tree); *it; ++it)
                if ((*it)->data(0, Qt::CheckStateRole).isValid() && (*it)->checkState(0) == Qt::Unchecked)
                    ++n;
            return n;
        };
        check(tree && uncheckedCount() == 0, "Visibility tree synchronized after show all");
        point(50, 8, 24);
        key(Qt::Key_Tab);
        check(uncheckedCount() > 0 && !on(first), "Tree updates on Tab");
        all();
        check(uncheckedCount() == 0, "Tree restored on Ctrl+Shift+Tab");
        point(50, 8, 24);
        key(Qt::Key_Tab, Qt::ControlModifier);
        check(count() == 4, "Ctrl+Tab preserved");
        key(Qt::Key_I, Qt::ControlModifier);
        check(count() == 4, "Ctrl+I preserved");
        key(Qt::Key_Tab);
        key(Qt::Key_Tab);
        auto stillHidden = count();
        key(Qt::Key_Tab);
        check(stillHidden == 2 && count() == 2, "No stale target under empty space");
        key(Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
        check(count() == 4, "All parts restored at end");
        auto mod = [&](QEvent::Type t, int k, Qt::KeyboardModifiers flags) {
            QKeyEvent e(t, k, flags);
            QCoreApplication::sendEvent(view, &e);
        };
        key(Qt::Key_Tab);
        mod(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier);
        mod(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier | Qt::ShiftModifier);
        all();
        mod(QEvent::KeyRelease, Qt::Key_Shift, Qt::ControlModifier);
        mod(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier);
        check(count() == 4 && g->graphicsScene()->selectionMode() == GraphicsScene::SelectionMode::Single,
            "Releasing Shift before Ctrl resets multi-selection");
        log << "PASS\n";
        return 0;
    }
    catch (const Standard_Failure& e) {
        log << "OCC failure " << e.GetMessageString() << "\n";
    }
    catch (const std::exception& e) {
        log << e.what() << "\n";
    }
    return 11;
}
} // namespace Mayo
