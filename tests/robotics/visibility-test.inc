// SPDX-License-Identifier: BSD-2-Clause
#include "widget_gui_document.h"
#include "widget_main_control.h"
#include "issue_arrows.h"
#include "dialog_save_image_view.h"
#include "../qtcommon/filepath_conv.h"
#include <QTemporaryDir>
#include <QPlainTextEdit>
#include <QToolButton>
#include <TDataStd_Name.hxx>
#include <Image_PixMap.hxx>
#include "../base/application.h"
#include <QKeyEvent>
#include <QInputMethodEvent>
#include <QEventLoop>
#include <QTimer>
#include <QMouseEvent>
#include <QWindow>
#include <QTreeWidget>
#include <QFile>
#include <QTextStream>
#include <XCAFDoc_ShapeTool.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <QComboBox>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include "button_flat.h"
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
        const auto box = BRepPrimAPI_MakeBox(16., 16., 8.).Shape();
        BRepMesh_IncrementalMesh mesh(box, 0.1);
        auto part = shapes->AddShape(box, false);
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
        // Compare the rendered feedback with a real selection on this theme.
        auto sample = [&](const char* name) {
            const auto frame = view->grab().toImage();
            const auto px = testViewPosition * frame.devicePixelRatio();
            auto color = frame.pixelColor(px);
            log << name << " " << color.name() << "\n";
            frame.save(name);
            return color;
        };
        auto settle = [] {
            QEventLoop loop;
            QTimer::singleShot(280, &loop, &QEventLoop::quit);
            loop.exec(QEventLoop::ExcludeUserInputEvents);
        };
        settle();
        const auto normalColor = sample("normal.png");
        sel->add(ApplicationItem({ d, first }));
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        const auto selectionColor = sample("selected.png");
        sel->clear();
        check(normalColor != selectionColor, "Selected part changes color");
        sel->add(ApplicationItem({ d, other }));
        key(Qt::Key_Tab);
        check(sample("hiding.png") == selectionColor, "Tab flashes the selection color on the correct instance");
        check(!on(first) && point(50, 8, 4) != first, "Flash does not block picking through the part");
        settle();
        check(sample("hidden.png") != selectionColor, "Tab flash expires");
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        check(on(first) && sample("restoring.png") == selectionColor, "Shift+Tab flashes restored geometry");
        settle();
        check(sample("restored.png") == normalColor, "Restored part returns to its original color");
        check(sel->isSelected(ApplicationItem({ d, other })) && !sel->isSelected(ApplicationItem({ d, first }))
                  && g->graphicsScene()->selectedCount() == 1,
              "Tab feedback preserves the selection");
        sel->clear();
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
        check(!on(first) && on(second) && count() == 3, "Shift+Tab restores the deepest hidden instance first");
        key(Qt::Key_Tab, Qt::ShiftModifier);
        check(on(first) && on(second) && count() == 4, "Next Shift+Tab restores the outer layer");
        key(Qt::Key_Tab);
        key(Qt::Key_Tab);
        v->SetProj(V3d_Zneg);
        v->FitAll(g->graphicsBoundingBox(), 0.08, false);
        point(50, 8, 4);
        key(Qt::Key_Backtab, Qt::ShiftModifier);
        check(on(first) && !on(second) && count() == 3, "Restoration depth follows the current camera");
        v->SetProj(V3d_Zpos);
        v->FitAll(g->graphicsBoundingBox(), 0.08, false);
        point(50, 8, 24);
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
        // Select a known top face. A second Normal To should flip the view.
        sel->clear();
        key(Qt::Key_5, Qt::ControlModifier);
        check(point(50, 8, 28) == first, "Top face under pointer");
        for (auto t : { QEvent::MouseButtonPress, QEvent::MouseButtonRelease }) {
            QMouseEvent mouse(t, testViewPosition, testViewPosition, view->mapToGlobal(testViewPosition),
                Qt::LeftButton, t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                Qt::NoModifier);
            QCoreApplication::sendEvent(view, &mouse);
        }
        check(sel->isSelected(ApplicationItem({ d, first })), "Picked face belongs to selected part");
        key(Qt::Key_1, Qt::ControlModifier);
        key(Qt::Key_8, Qt::ControlModifier);
        const auto normal = v->Camera()->Direction();
        check(normal.IsParallel(gp::DZ(), 1.e-5), "Ctrl+8 follows the selected face normal");
        key(Qt::Key_8, Qt::ControlModifier);
        check(v->Camera()->Direction().IsOpposite(normal, 1.e-5), "Ctrl+8 flips the selected normal");
        auto pages = mw.findChild<WidgetMainControl*>();
        auto app = g->guiApplication()->application();
        auto extraDoc = app->newDocument();
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        check(pages && pages->widgetGuiDocumentCount() == 2, "Two documents in the viewer");
        QApplication::setActiveWindow(&mw);
        auto cycle = [&] {
            auto widget = pages->currentWidgetGuiDocument()->view()->widget();
            widget->setFocus();
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Tab, Qt::ControlModifier);
            QCoreApplication::sendEvent(widget, &press);
            QKeyEvent release(QEvent::KeyRelease, Qt::Key_Tab, Qt::ControlModifier);
            QCoreApplication::sendEvent(widget, &release);
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        };
        pages->setCurrentDocumentIndex(0);
        view->setFocus();
        sel->clear();
        sel->add(ApplicationItem({ d, first }));
        key(Qt::Key_5, Qt::ControlModifier);
        point(50, 8, 28);
        const QPoint tip = testViewPosition;
        const QPoint tail = tip + QPoint(-112, -88);
        auto draw = [&](QPoint from, QPoint to, bool cancel = false) {
            auto target = pages->currentWidgetGuiDocument()->view()->widget();
            for (auto t : { QEvent::MouseButtonPress, QEvent::MouseMove, QEvent::MouseButtonRelease }) {
                auto pos = t == QEvent::MouseButtonPress ? from : to;
                QMouseEvent mouse(t, pos, pos, target->mapToGlobal(pos),
                    t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                    t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(target, &mouse);
                if (cancel && t == QEvent::MouseMove)
                    key(Qt::Key_Escape);
            }
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        };
        key(Qt::Key_A);
        auto arrowButton = w->findChild<ButtonFlat*>("issueArrows");
        auto arrows = w->findChild<IssueArrows*>();
        check(arrowButton && arrowButton->isChecked() && arrows, "A enables issue arrows");
        auto screenshot = w->findChild<QToolButton*>("issueScreenshot");
        check(screenshot && screenshot->isVisible() && !screenshot->isEnabled(),
            "Screenshot appears in arrow mode and needs a completed arrow");
        auto editor = w->findChild<QPlainTextEdit*>("issueComment");
        check(editor && !editor->isVisible(), "Editor stays hidden until an arrow is placed");
        auto enterView = [&] {
            QEnterEvent enter(tip, view->mapTo(&mw, tip), view->mapToGlobal(tip));
            QCoreApplication::sendEvent(view, &enter);
        };
        // Exercise both Qt delivery paths. Sending every key straight to the text
        // widget would bypass a stale keyboard grab and window-level shortcuts.
        auto type = [&](int code, QString text, Qt::KeyboardModifiers mods = Qt::NoModifier) {
            for (auto t : { QEvent::KeyPress, QEvent::KeyRelease }) {
                QKeyEvent event(t, code, mods, text);
                if (auto grabber = QWidget::keyboardGrabber())
                    QCoreApplication::sendEvent(grabber, &event);
                else
                    QCoreApplication::sendEvent(mw.windowHandle(), &event);
            }
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        };
        QTemporaryDir project(QDir::current().filePath("feedback-XXXXXX"));
        check(project.isValid(), "Temporary feedback project");
        const auto sourcePath = d->filePath();
        d->setFilePath(filepathFrom(project.filePath("arm.rev2.step")));
        QDir shots(project.filePath("Feedback"));
        auto notes = [&](const QString& name) {
            QFile text(shots.filePath(name + ".txt"));
            return text.open(QIODevice::ReadOnly) ? QString::fromUtf8(text.readAll()) : QString();
        };
        draw(tail, tail);
        draw(tail, QPoint(-10, 50));
        draw(tail, tip, true);
        check(arrowButton->isChecked() && arrows->count() == 0, "Click, outside release and Esc discard previews");
        auto shaftColor = [&] {
            const auto frame = w->grab().toImage();
            return frame.pixelColor(view->mapTo(w, (tail + tip) / 2) * frame.devicePixelRatio());
        };
        const auto beforeArrow = shaftColor();
        enterView();
        draw(tail, tip);
        check(arrows->count() == 1 && arrows->lastNumber() == 1 && shaftColor() != beforeArrow,
            "First completed arrow draws over the view with number 1");
        check(editor->isVisible() && editor->hasFocus() && editor->toPlainText().isEmpty(),
            "New arrow automatically focuses an empty editable comment");
        check(QWidget::keyboardGrabber() != view, "Feedback editor releases the view keyboard grab");
        type(Qt::Key_A, "a");
        type(Qt::Key_M, "m");
        type(Qt::Key_I, "i");
        type(Qt::Key_F, "f");
        type(Qt::Key_Backspace, {});
        check(editor->toPlainText() == "ami" && arrowButton->isChecked() && arrows->count() == 1,
            "Typing and backspace edit text without invoking model shortcuts");
        // Crossing the viewport again while typing used to grab the keyboard back.
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(view, &leave);
        enterView();
        check(editor->hasFocus() && QWidget::keyboardGrabber() != view,
            "Moving the pointer over the model keeps the keyboard in the editor");
        const auto direction = v->Camera()->Direction();
        const auto scale = v->Camera()->Scale();
        type(Qt::Key_Tab, "\t");
        check(editor->toPlainText() == "ami\t" && editor->hasFocus(), "Tab edits text without hiding a part");
        type(Qt::Key_Backspace, {});
        type(Qt::Key_Space, " ");
        type(Qt::Key_Z, "z");
        type(Qt::Key_Z, "Z", Qt::ShiftModifier);
        type(Qt::Key_1, {}, Qt::ControlModifier);
        type(Qt::Key_Left, {});
        type(Qt::Key_Tab, {}, Qt::ControlModifier);
        check(editor->toPlainText() == "ami zZ" && editor->textCursor().position() == 5
                && v->Camera()->Direction().IsEqual(direction, 1.e-8) && v->Camera()->Scale() == scale
                && editor->hasFocus() && pages->currentDocumentIndex() == 0,
            "Space, zoom, view, cursor and document shortcuts stay in the comment");
        type(Qt::Key_A, {}, Qt::ControlModifier);
        QKeyEvent replaceSelection(QEvent::KeyPress, Qt::Key_F, Qt::NoModifier, "f");
        QCoreApplication::sendEvent(QApplication::focusWidget(), &replaceSelection);
        QKeyEvent releaseF(QEvent::KeyRelease, Qt::Key_F, Qt::NoModifier, "f");
        QCoreApplication::sendEvent(QApplication::focusWidget(), &releaseF);
        check(editor->toPlainText() == "f", "Ctrl+A selects comment text");
        type(Qt::Key_Z, {}, Qt::ControlModifier);
        check(editor->toPlainText() == "ami zZ" && arrows->count() == 1, "Ctrl+Z undoes text only");
        editor->clear();
        QInputMethodEvent commit;
        commit.setCommitString(QStringLiteral("\u5de6\u79fb"));
        QCoreApplication::sendEvent(QApplication::focusWidget(), &commit);
        check(editor->toPlainText() == QStringLiteral("\u5de6\u79fb"), "IME commit reaches the comment");
        editor->setPlainText("Check clearance");
        type(Qt::Key_Return, "\r");
        check(!editor->isVisible() && view->hasFocus() && !shots.exists(),
            "Enter returns focus to the model without creating a folder or collecting text");
        point(88, 8, 8);
        draw(testViewPosition + QPoint(testViewPosition.x() < 150 ? 112 : -112, 88), testViewPosition);
        check(arrows->count() == 2 && arrows->lastNumber() == 2 && sel->isSelected(ApplicationItem({ d, first })),
            "Second arrow increments the number without changing the selection");
        check(editor->isVisible() && editor->toPlainText().isEmpty(), "Second comment starts empty");
        const QString secondNote = QStringLiteral("Move 2 mm \u2192 \u5de6");
        editor->setPlainText(secondNote);
        type(Qt::Key_Return, "\r");
        draw(tail, tail);
        check(editor->isVisible() && editor->toPlainText() == "Check clearance" && arrows->lastNumber() == 2,
            "Clicking the first number reopens its comment without consuming an index");
        type(Qt::Key_Return, "\r", Qt::ShiftModifier);
        editor->insertPlainText("at full extension");
        check(editor->toPlainText() == "Check clearance\nat full extension", "Shift+Enter adds a line");
        mw.grab().save("issue-arrows.png");
        QSize exportSize;
        {
            DialogSaveImageView dialog(v, &mw, arrows);
            Image_PixMap storage;
            const QImage image = dialog.createImageView(storage);
            exportSize = image.size();
            const QPoint mid = ((tail + tip) / 2) * view->devicePixelRatioF();
            check(!image.isNull() && image.pixelColor(mid) == shaftColor(),
                "Save View to Image includes the arrow in the same position");
            image.save("issue-export.png");
        }
        check(screenshot->isEnabled() && !shots.exists(), "Image preview and editing do not collect comments");
        screenshot->click();
        auto confirmation = w->findChild<QLabel*>("screenshotSaved");
        enterView();
        check(confirmation && confirmation->isVisible() && confirmation->text().contains("1_arm.rev2.png")
                && confirmation->testAttribute(Qt::WA_TransparentForMouseEvents) && view->hasFocus(),
            "Screenshot confirmation stays visible as the pointer returns to the view without taking input");
        mw.grab().save("screenshot-saved.png");
        const auto firstNotes = "1. Check clearance\n   at full extension\n2. " + secondNote + "\n";
        check(notes("1_arm.rev2") == firstNotes && !QDir(project.filePath("Screenshots")).exists(),
            "Screenshot stores current UTF-8 comments by index in Feedback only");
        const QImage saved(shots.filePath("1_arm.rev2.png"));
        check(!saved.isNull() && saved.size() == exportSize,
            "Full resolution PNG starts with the lowest index and ignores ordinary selection");
        check(saved.pixelColor(((tail + tip) / 2) * view->devicePixelRatioF()) == shaftColor(),
            "The saved PNG includes the same arrow as the screen");
        draw(tail, tail);
        editor->setPlainText("Updated");
        type(Qt::Key_Return, "\r");
        check(notes("1_arm.rev2") == firstNotes, "Editing an existing comment leaves disk unchanged");
        screenshot->click();
        check(shots.exists("1_arm.rev2 (2).png") && shots.exists("1_arm.rev2.png"),
            "A repeat capture preserves the original");
        check(confirmation->isVisible() && confirmation->text().contains("1_arm.rev2 (2).png")
                && w->findChildren<QLabel*>("screenshotSaved").size() == 1,
            "Repeat captures update one confirmation with the actual filename");
        QEventLoop waitForDismissal;
        QTimer::singleShot(3600, &waitForDismissal, &QEventLoop::quit);
        waitForDismissal.exec(QEventLoop::ExcludeUserInputEvents);
        check(!confirmation->isVisible(), "Screenshot confirmation disappears automatically");
        check(notes("1_arm.rev2 (2)") == "1. Updated\n2. " + secondNote + "\n"
                && notes("1_arm.rev2") == firstNotes,
            "A repeat capture keeps its own matching comment snapshot");
        check(saved == QImage(shots.filePath("1_arm.rev2 (2).png")) && saved.textKeys().isEmpty(),
            "Changing the comment and closing the editor leaves every PNG pixel and metadata text-free");
        TDataStd_Name::Set(part, TCollection_ExtendedString("Left/hinge:2"));
        key(Qt::Key_I);
        sel->clear();
        screenshot->click();
        check(count() == 1 && shots.exists("1_arm.rev2_Left_hinge_2.png")
                && notes("1_arm.rev2_Left_hinge_2") == notes("1_arm.rev2 (2)"),
            "Isolation survives deselection and unsafe part-name characters are replaced");
        all();
        screenshot->click();
        check(shots.exists("1_arm.rev2 (3).png") && arrows->count() == 2 && arrows->lastNumber() == 2,
            "Show all drops the part name and screenshots leave arrow numbers unchanged");
        {
            // Keep the expected warning off the desktop, like the test window.
            struct HideWarning : QObject {
                bool eventFilter(QObject* obj, QEvent* event) override
                {
                    if (event->type() == QEvent::Polish) {
                        if (auto box = qobject_cast<QMessageBox*>(obj))
                            box->setAttribute(Qt::WA_DontShowOnScreen);
                    }
                    return false;
                }
            } hideWarning;
            qApp->installEventFilter(&hideWarning);
            // An existing file cannot contain a Feedback folder.
            const auto projectPath = d->filePath();
            d->setFilePath(filepathFrom(shots.filePath("1_arm.rev2.png/blocked.step")));
            screenshot->click();
            d->setFilePath(projectPath);
            auto warning = w->findChild<QMessageBox*>();
            check(warning && warning->icon() == QMessageBox::Warning && !confirmation->isVisible(),
                "A failed capture clears the previous confirmation and reports the error");
            warning->accept();
        }
        key(Qt::Key_Backspace);
        check(arrows->count() == 1 && arrows->lastNumber() == 1, "Backspace removes only the last arrow");
        QFile reserved(shots.filePath("1_arm.rev2 (4).txt"));
        check(reserved.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Reserve an existing feedback filename");
        reserved.write("User edits");
        reserved.close();
        screenshot->click();
        check(notes("1_arm.rev2 (4)") == "User edits" && !shots.exists("1_arm.rev2 (4).png")
                && shots.exists("1_arm.rev2 (5).png") && notes("1_arm.rev2 (5)") == "1. Updated\n",
            "An existing text file reserves the pair and an undone comment is excluded");
        cycle();
        check(pages->currentDocumentIndex() == 1, "Ctrl+Tab switches documents");
        auto extraWidget = pages->currentWidgetGuiDocument();
        auto extraButton = extraWidget->findChild<ButtonFlat*>("issueArrows");
        check(extraButton && !extraButton->isChecked(), "Arrow mode is local to the document");
        extraButton->setChecked(true);
        draw(tail, tip);
        auto extraArrows = extraWidget->findChild<IssueArrows*>();
        check(extraArrows && extraArrows->count() == 1 && extraArrows->lastNumber() == 3,
            "New document shares the counter without reusing the removed number");
        cycle();
        check(pages->currentDocumentIndex() == 0, "Ctrl+Tab wraps around");
        app->closeDocument(extraDoc);
        check(arrows->count() == 1 && arrows->lastNumber() == 1, "Each document keeps its own arrows");
        key(Qt::Key_Escape);
        check(arrowButton->isChecked() && arrows->count() == 0, "Esc clears arrows");
        check(!editor->isVisible() && editor->toPlainText().isEmpty(), "Clear discards the editor contents");
        check(!screenshot->isEnabled(), "Clearing arrows disables capture");
        key(Qt::Key_Escape);
        check(!arrowButton->isChecked(), "Esc exits empty arrow mode");
        check(!screenshot->isVisible(), "Screenshot is hidden outside arrow mode");
        key(Qt::Key_A);
        draw(tail, tip);
        check(arrows->lastNumber() == 4, "Closing a document and clearing arrows preserve the counter");
        screenshot->click();
        check(shots.exists("4_arm.rev2.png") && notes("4_arm.rev2") == "4. \n",
            "Next capture keeps an empty comment paired with the new index after clearing");
        key(Qt::Key_A);
        check(!arrowButton->isChecked() && arrows->count() == 0, "A exits and clears arrows");
        key(Qt::Key_A);
        draw(tail, tip);
        check(arrows->lastNumber() == 5, "Reopening arrow mode continues numbering");
        const auto beforeDiscard = shots.entryList(QDir::Files);
        editor->setPlainText("Never collect this draft");
        type(Qt::Key_Return, "\r");
        sel->clear();
        TopoDS_Shape plate = BRepPrimAPI_MakeBox(gp_Pnt(24, -42, 0), 72., 28., 6.).Shape();
        for (double x : { 42., 72. }) {
            auto tool = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(x, -28, -1), gp::DZ()), 6., 8.).Shape();
            plate = BRepAlgoAPI_Cut(plate, tool).Shape();
        }
        BRepMesh_IncrementalMesh plateMesh(plate, .03);
        const auto plateLabel = shapes->AddShape(plate, false);
        d->addEntityTreeNode(plateLabel);
        QApplication::setActiveWindow(&mw);
        view->setFocus();
        key(Qt::Key_M);
        auto panel = w->findChild<QWidget*>("quickMeasure");
        check(panel && panel->isVisible(), "M opens Measure");
        check(!arrowButton->isChecked() && arrows->count() == 0, "Measure exits arrow mode and clears arrows");
        check(shots.entryList(QDir::Files) == beforeDiscard && !editor->isVisible(),
            "Leaving arrow mode without Screenshot stores nothing");
        key(Qt::Key_A);
        draw(tail, tip);
        check(!panel->isVisible() && arrows->lastNumber() == 6, "Arrow mode closes Measure and keeps numbering");
        editor->setPlainText("Discard on undo");
        type(Qt::Key_Return, "\r");
        key(Qt::Key_Z, Qt::ControlModifier);
        check(arrows->count() == 0, "Ctrl+Z removes the last arrow");
        for (int i = 0; i < 4; ++i)
            draw(QPoint(1, 140 + i * 90), QPoint(21, 140 + i * 90));
        check(arrows->lastNumber() == 10, "Short edge drags reach double digits without reusing a number");
        mw.grab().save("issue-edges.png");
        screenshot->click();
        check(shots.exists("7_arm.rev2.png") && notes("7_arm.rev2") == "7. \n8. \n9. \n10. \n"
                && !shots.exists("6_arm.rev2.txt") && !shots.exists("5_arm.rev2.txt"),
            "Arrows 7 through 10 omit all discarded and undone comments");
        key(Qt::Key_Escape);
        draw(tail, tip);
        screenshot->click();
        check(shots.exists("11_arm.rev2.png"), "Double-digit prefixes keep the full number");
        auto circle = w->findChild<QToolButton*>("markCircle");
        auto rectangle = w->findChild<QToolButton*>("markRectangle");
        auto pen = w->findChild<QToolButton*>("markDraw");
        auto finish = w->findChild<QToolButton*>("finishDrawing");
        check(circle && rectangle && pen && finish && circle->isVisible(), "Annotation tools are visible");
        circle->click();
        draw({225, 255}, {295, 255});
        check(arrows->lastNumber() == 12 && editor->hasFocus(), "Circle opens comment after arrow 11");
        type(Qt::Key_A, "a");
        check(editor->toPlainText() == "a" && arrowButton->isChecked(), "Circle accepts shortcut letters");
        editor->setPlainText("Circle");
        rectangle->click();
        draw({860, 280}, {860, 166});
        check(arrows->count() == 2, "A flat rectangle does not take a number");
        draw({860, 280}, {674, 166});
        check(arrows->lastNumber() == 13 && editor->hasFocus(), "Reverse rectangle drag opens comment 13");
        type(Qt::Key_F, "f");
        check(editor->toPlainText() == "f", "Rectangle accepts shortcut letters");
        editor->setPlainText("Box");
        pen->click();
        check(finish->isVisible() && !finish->isEnabled(), "An empty drawing cannot be committed");
        draw({190, 580}, {300, 680});
        draw({350, 640}, {440, 640});
        check(finish->isEnabled() && !screenshot->isEnabled() && !circle->isEnabled()
                && arrows->lastNumber() == 13 && !editor->isVisible(), "Pen lifts keep the same unfinished issue");
        key(Qt::Key_Escape);
        check(!finish->isEnabled() && screenshot->isEnabled() && arrows->count() == 3,
            "Esc discards the draft only");
        draw({190, 580}, {300, 580});
        draw({190, 615}, {300, 615});
        key(Qt::Key_Backspace);
        draw({190, 650}, {300, 650});
        key(Qt::Key_Return);
        check(arrows->lastNumber() == 14 && editor->hasFocus() && circle->isEnabled()
                && screenshot->isEnabled(), "Enter finishes all remaining strokes as one issue");
        type(Qt::Key_Z, "z");
        check(editor->toPlainText() == "z", "Drawing accepts shortcut letters");
        editor->setPlainText("Drawing");
        for (const auto& entry : std::vector<std::pair<QPoint, QString>>{
                {{176, 206}, "Circle"}, {{674, 166}, "Box"}, {{190, 580}, "Drawing"}}) {
            draw(entry.first, entry.first + QPoint(2, 1));
            check(editor->isVisible() && editor->toPlainText() == entry.second,
                "Click a number to edit its comment in Draw mode");
        }
        type(Qt::Key_A, {}, Qt::ControlModifier);
        type(Qt::Key_M, "m");
        check(editor->toPlainText() == "m" && arrows->count() == 4, "Reopened drawing comment receives typing");
        editor->setPlainText("Two lines");
        screenshot->click();
        check(notes("11_arm.rev2 (2)") == "11. \n12. Circle\n13. Box\n14. Two lines\n",
            "One UTF-8 file lists all four annotation types in order");
        QImage mixed(shots.filePath("11_arm.rev2 (2).png"));
        const QColor red(214, 46, 65);
        auto pixel = [&](int x, int y) { return mixed.pixelColor(QPoint(x, y) * view->devicePixelRatioF()); };
        check(!mixed.isNull() && mixed.size() == exportSize && pixel(225, 325) == red && pixel(860, 220) == red
                && pixel(245, 580) == red && pixel(245, 650) == red && pixel(245, 615) != red
                && pixel(225, 255) != red && pixel(790, 220) != red,
            "Saved image has hollow outlines, separate strokes, and no undone stroke");
        key(Qt::Key_Z, Qt::ControlModifier);
        check(arrows->lastNumber() == 13 && !arrows->feedbackText().contains("Two lines"),
            "Undo removes an entire finished drawing");
        key(Qt::Key_Escape);
        auto penEvent = [&](QEvent::Type event, QPoint pos) {
            QMouseEvent mouse(event, pos, pos, view->mapToGlobal(pos),
                event == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                event == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(view, &mouse);
        };
        penEvent(QEvent::MouseButtonPress, {250, 240});
        penEvent(QEvent::MouseMove, {345, 240});
        penEvent(QEvent::MouseMove, {345, 300});
        penEvent(QEvent::MouseButtonRelease, {250, 240});
        circle->click();
        check(finish->isEnabled() && pen->isChecked() && !screenshot->isEnabled(),
            "A closed loop remains one draft and blocks tool changes until finished");
        finish->click();
        check(arrows->count() == 1 && arrows->firstNumber() == 15 && editor->isVisible(),
            "Finish button assigns the next number after undo and clear");
        screenshot->click();
        check(notes("15_arm.rev2") == "15. \n", "A freehand-only screenshot gets the correct prefix");
        circle->click();
        check(circle->isChecked() && !finish->isVisible() && arrows->count() == 1,
            "Switching tools retains a finished drawing");
        d->setFilePath(sourcePath);
        type(Qt::Key_M, "m");
        check(panel->isVisible(), "Measure shortcut resumes after editing");
        auto mode = panel->findChild<QComboBox*>("measureMode");
        auto unit = panel->findChild<QComboBox*>("measureUnit");
        auto span = panel->findChild<QComboBox*>("measureSpan");
        auto name = panel->findChild<QLabel*>("measureTitle");
        auto value = panel->findChild<QLabel*>("measureValue");
        auto detail = panel->findChild<QLabel*>("measureDetails");
        auto hint = panel->findChild<QLabel*>("measureHint");
        auto clear = panel->findChild<QPushButton*>("measureClear");
        unit->setCurrentIndex(0);
        panel->findChild<QComboBox*>("measureDecimals")->setCurrentIndex(3);
        key(Qt::Key_5, Qt::ControlModifier);
        auto click = [&](double x, double y, double z) {
            point(x, y, z);
            for (auto t : { QEvent::MouseButtonPress, QEvent::MouseButtonRelease }) {
                QMouseEvent e(t, testViewPosition, testViewPosition, view->mapToGlobal(testViewPosition),
                    Qt::LeftButton, t == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                    Qt::NoModifier);
                QCoreApplication::sendEvent(view, &e);
            }
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            log << name->text() << " " << value->text() << " " << hint->text() << "\n";
            log.flush();
        };
        click(50, 8, 28);
        check(value->text() == "256.000 mm²", "Exact face area on a translated occurrence");
        click(88, 8, 8);
        check(value->text() == "29.732 mm" && detail->text().contains("22.000 mm")
                && detail->text().contains("-20.000 mm"),
            "Minimum distance and signed XYZ offsets");
        click(42.25, 8, 28);
        check(value->text() == "16.000 mm", "Automatic edge snap");
        click(50, .25, 28);
        check(detail->text().contains("90.000°"), "Angle between edges");
        clear->click();
        click(42, -21.7, 6);
        check(
            value->text() == "12.000 mm" && detail->text().contains("6.000 mm"), "Hole diameter and radius");
        click(72, -21.7, 6);
        check(value->text() == "18.000 mm" && span->isVisible(), "Distance between hole rims");
        span->setCurrentIndex(1);
        check(value->text() == "30.000 mm", "Center spacing");
        // Inspect the dimension from another angle with just the plate visible.
        auto showOtherSolids = [&](bool show) {
            for (auto id : d->allEntityNodeIds()) {
                if (d->modelTree().nodeData(id) != plateLabel)
                    g->setNodeVisible(id, show);
            }
        };
        showOtherSolids(false);
        key(Qt::Key_7, Qt::ControlModifier);
        key(Qt::Key_F);
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        mw.grab().save("measure.png");
        check(value->text() == "30.000 mm", "Center dimension survives changing orientation and fit");
        showOtherSolids(true);
        key(Qt::Key_5, Qt::ControlModifier);
        key(Qt::Key_F);
        span->setCurrentIndex(2);
        check(value->text() == "30.000 mm", "Hole axis spacing");
        unit->setCurrentIndex(3);
        check(value->text() == "1.181 in", "Unit conversion");
        unit->setCurrentIndex(0);
        mode->setCurrentIndex(2);
        key(Qt::Key_Up);
        const double wallY = -28. + (v->Camera()->Direction().Y() > 0 ? 6. : -6.);
        click(42, wallY, 3);
        check(value->text() == "12.000 mm" && detail->text().contains("75.398 mm"),
            "Bore diameter and perimeter excluding its seam");
        click(72, wallY, 3);
        span->setCurrentIndex(span->count() - 1);
        check(span->isVisible() && value->text() == "30.000 mm", "Spacing of parallel cylindrical axes");
        key(Qt::Key_5, Qt::ControlModifier);
        mode->setCurrentIndex(1);
        click(48, 8, 28);
        click(54, 8, 28);
        check(name->text() == "Distance" && std::abs(value->text().section(' ', 0, 0).toDouble() - 6.) < .5,
            "Point-to-point clicks on the same face");
        key(Qt::Key_Escape);
        check(panel->isVisible() && value->text().isEmpty(), "Esc clears measurement");
        key(Qt::Key_Escape);
        check(!panel->isVisible(), "Esc exits Measure");
        auto ruler = w->findChild<ButtonFlat*>("measureShapes");
        ruler->setChecked(true);
        panel->findChild<QPushButton*>("measureClassic")->click();
        check(!panel->isVisible() && w->findChild<QComboBox*>("combo_MeasureType")->isVisible(),
            "Classic tools still available");
        ruler->setChecked(false);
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
