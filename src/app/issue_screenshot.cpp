// SPDX-License-Identifier: BSD-2-Clause
#include "issue_screenshot.h"

#include "dialog_save_image_view.h"
#include "issue_arrows.h"
#include "qtwidgets_utils.h"
#include "theme.h"
#include "widget_gui_document.h"
#include "widget_occ_view.h"
#include "../base/caf_utils.h"
#include "../graphics/graphics_utils.h"
#include "../gui/gui_document.h"
#include "../qtcommon/filepath_conv.h"
#include "../qtcommon/qstring_conv.h"

#include <Image_PixMap.hxx>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QImageWriter>
#include <QLabel>
#include <QMenu>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

namespace Mayo {
namespace {

QString safeName(QString name)
{
    // Model labels may contain path separators and Windows-reserved characters.
    static const QRegularExpression invalid(R"([\\/:*?"<>|\x00-\x1f]+)");
    name = name.trimmed().replace(invalid, "_");
    while (name.endsWith('.') || name.endsWith(' '))
        name.chop(1);
    return name;
}

QString partName(const TDF_Label& label)
{
    if (label.IsNull())
        return {};
    // Use the same product name as the default STEP model tree.
    if (XCaf::isShapeReference(label)) {
        const auto product = XCaf::shapeReferred(label);
        if (!product.IsNull()) {
            auto name = safeName(to_QString(CafUtils::labelAttrStdName(product)));
            if (!name.isEmpty())
                return name;
        }
    }
    return safeName(to_QString(CafUtils::labelAttrStdName(label)));
}

} // namespace

IssueScreenshotButton::IssueScreenshotButton(WidgetGuiDocument* owner, QWidget* parent)
    : QToolButton(parent), m_owner(owner), m_confirmation(new QLabel(owner->view()->widget()))
{
    setObjectName("issueScreenshot");
    setText(tr("Screenshot"));
    setIcon(mayoTheme()->icon(Theme::Icon::Camera));
    setIconSize({20, 20});
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    setPopupMode(QToolButton::MenuButtonPopup);
    setStyleSheet("QToolButton { font: 13px 'Segoe UI'; padding: 5px; }");
    ensurePolished();
    setMinimumWidth(fontMetrics().horizontalAdvance(text()) + iconSize().width() + 54);
    setAutoRaise(true);
    setFocusPolicy(Qt::NoFocus);
    setToolTip(tr("Save all numbered annotations in a PNG and comments in a matching text file.\n"
                  "Use the menu to open or change the feedback folder."));
    setEnabled(false);
    hide();
    connect(this, &QToolButton::clicked, this, &IssueScreenshotButton::saveScreenshot);

    // A view overlay stays visible after the pointer leaves the button and is
    // excluded from the rendered image, even on consecutive captures.
    m_confirmation->setObjectName("screenshotSaved");
    m_confirmation->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_confirmation->setFocusPolicy(Qt::NoFocus);
    m_confirmation->setTextFormat(Qt::RichText);
    m_confirmation->setAlignment(Qt::AlignCenter);
    m_confirmation->setStyleSheet("background:#12543f; color:white; border-radius:8px;"
                                 "padding:10px 16px; font:14px 'Segoe UI';");
    m_confirmation->hide();
    m_confirmationTimer.setSingleShot(true);
    connect(&m_confirmationTimer, &QTimer::timeout, m_confirmation, &QWidget::hide);

    auto options = new QMenu(this);
    setMenu(options);
    options->addAction(tr("Open feedback folder"), this, [this] {
        const auto path = folder();
        if (!QDir().mkpath(path) || !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            reportError(tr("Could not open %1").arg(QDir::toNativeSeparators(path)));
    });
    options->addAction(tr("Choose folder for this document…"), this, [this] {
        const auto path = QFileDialog::getExistingDirectory(this, tr("Feedback folder"), folder());
        if (!path.isEmpty())
            m_customFolder = path;
    });
    auto reset = options->addAction(tr("Use default folder"), this, [this] { m_customFolder.clear(); });
    connect(options, &QMenu::aboutToShow, this, [this, reset] {
        reset->setEnabled(!m_customFolder.isEmpty());
    });
}

QString IssueScreenshotButton::folder() const
{
    if (!m_customFolder.isEmpty())
        return m_customFolder;
    const auto& path = m_owner->guiDocument()->document()->filePath();
    if (!path.empty())
        return filepathTo<QFileInfo>(path).absoluteDir().filePath("Feedback");
    const auto pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    return QDir(pictures.isEmpty() ? QDir::homePath() : pictures).filePath("Mayo Robotics/Feedback");
}

QString IssueScreenshotButton::fileStem() const
{
    const auto doc = m_owner->guiDocument()->document();
    auto project = safeName(filepathTo<QFileInfo>(doc->filePath()).completeBaseName());
    if (project.isEmpty())
        project = safeName(to_QString(doc->name()));
    if (project.isEmpty())
        project = "Untitled";

    QStringList parts;
    for (auto id : m_owner->isolatedNodes()) {
        auto name = partName(doc->modelTreeNodeLabel(id));
        if (name.isEmpty())
            name = "Part-" + QString::number(id);
        if (!parts.contains(name))
            parts.append(name);
    }
    QString stem = project;
    if (!parts.isEmpty())
        stem += "_" + parts.join("_");

    // Leave space for the arrow number and duplicate suffix even for long assemblies.
    stem.truncate(180);
    if (stem.at(stem.size() - 1).isHighSurrogate())
        stem.chop(1);
    return QString::number(m_owner->issueArrows()->firstNumber()) + "_" + stem;
}

void IssueScreenshotButton::reportError(const QString& message)
{
    QtWidgetsUtils::asyncMsgBoxWarning(m_owner, tr("Screenshot"),
        message + tr("\nChoose another folder from the Screenshot menu."));
}

void IssueScreenshotButton::showConfirmation(const QString& imagePath)
{
    const auto view = m_confirmation->parentWidget();
    m_confirmation->ensurePolished();
    const auto path = m_confirmation->fontMetrics().elidedText(
        QDir::toNativeSeparators(imagePath), Qt::ElideLeft, qBound(0, view->width() - 64, 460));
    m_confirmation->setText(QStringLiteral("<b>✓&nbsp; %1</b><br>%2")
        .arg(tr("Screenshot saved with comments").toHtmlEscaped(), path.toHtmlEscaped()));
    m_confirmation->adjustSize();
    m_confirmation->move((view->width() - m_confirmation->width()) / 2,
                         qMax(0, view->height() - m_confirmation->height() - 24));
    m_confirmation->show();
    m_confirmation->raise();
    m_confirmationTimer.start(3000);
}

void IssueScreenshotButton::saveScreenshot()
{
    const auto arrows = m_owner->issueArrows();
    if (!arrows || !arrows->count())
        return;

    m_confirmation->hide();
    const QDir dir(folder());
    if (!QDir().mkpath(dir.absolutePath())) {
        reportError(tr("Could not create %1").arg(QDir::toNativeSeparators(dir.absolutePath())));
        return;
    }
    const auto view = m_owner->guiDocument()->v3dView();
    const auto size = GraphicsUtils::AspectWindow_size(view->Window());
    Image_PixMap storage;
    const auto image = renderViewImage(view, storage, {size.x(), size.y()}, true, arrows);
    if (image.isNull()) {
        QtWidgetsUtils::asyncMsgBoxWarning(m_owner, tr("Screenshot"), tr("Could not render the view."));
        return;
    }

    const auto stem = fileStem();
    const auto comments = arrows->feedbackText().toUtf8();
    for (int n = 1; ; ++n) {
        const auto suffix = n == 1 ? QString() : QStringLiteral(" (%1)").arg(n);
        const auto path = dir.filePath(stem + suffix);
        QFile file(path + ".png");
        QFile notes(path + ".txt");
        if (notes.exists())
            continue;
        // Reserve the name exclusively, including across simultaneous viewer processes.
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            if (file.exists())
                continue;
            reportError(tr("Could not create %1\n%2")
                .arg(QDir::toNativeSeparators(file.fileName()), file.errorString()));
            return;
        }
        QImageWriter writer(&file, "png");
        if (!writer.write(image) || !file.flush()) {
            const auto reason = file.error() == QFileDevice::NoError ? writer.errorString() : file.errorString();
            file.remove();
            reportError(tr("Could not save %1\n%2").arg(file.fileName(), reason));
            return;
        }
        file.close();
        // No comment text reaches disk until the PNG has been written successfully.
        // Never replace an edited text file, even if its original PNG was moved.
        if (!notes.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            file.remove();
            if (notes.exists())
                continue;
            reportError(tr("Could not create %1\n%2")
                .arg(QDir::toNativeSeparators(notes.fileName()), notes.errorString()));
            return;
        }
        if (notes.write(comments) != comments.size() || !notes.flush()) {
            const auto reason = notes.errorString();
            notes.remove();
            file.remove();
            reportError(tr("Could not save %1\n%2").arg(QDir::toNativeSeparators(notes.fileName()), reason));
            return;
        }
        notes.close();
        arrows->finishComment();
        showConfirmation(file.fileName());
        return;
    }
}

} // namespace Mayo
