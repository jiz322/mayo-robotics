/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "dialog_save_image_view.h"
#include "ui_dialog_save_image_view.h"
#include "issue_arrows.h"
#include "qtwidgets_utils.h"
#include "../graphics/graphics_utils.h"

#include <QtCore/QHash>
#include <QtGui/QClipboard>
#include <QtGui/QImage>
#include <QtGui/QImageWriter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QPushButton>

namespace Mayo {

DialogSaveImageView::DialogSaveImageView(const OccHandle<V3d_View>& view, QWidget* parent, IssueArrows* arrows)
    : QDialog(parent),
      m_ui(new Ui_DialogSaveImageView),
      m_view(view),
      m_arrows(arrows)
{
    m_ui->setupUi(this);

    auto saveBtn = new QPushButton(tr("Save"), this);
    auto copyBtn = new QPushButton(tr("Copy"), this);
    auto previewBtn = new QPushButton(tr("Preview"), this);
    m_ui->buttonBox->addButton(saveBtn, QDialogButtonBox::ActionRole);
    m_ui->buttonBox->addButton(copyBtn, QDialogButtonBox::ActionRole);
    m_ui->buttonBox->addButton(previewBtn, QDialogButtonBox::ActionRole);
    QObject::connect(saveBtn, &QAbstractButton::clicked, this, &DialogSaveImageView::saveFile);
    QObject::connect(copyBtn, &QAbstractButton::clicked, this, &DialogSaveImageView::clipboardCopy);
    QObject::connect(previewBtn, &QAbstractButton::clicked, this, &DialogSaveImageView::preview);

    m_ui->edit_Width->setValue(GraphicsUtils::AspectWindow_width(view->Window()));
    m_ui->edit_Height->setValue(GraphicsUtils::AspectWindow_height(view->Window()));
}

DialogSaveImageView::~DialogSaveImageView()
{
    delete m_ui;
}

void DialogSaveImageView::saveFile()
{
    QHash<QString, QByteArray> mapFilterFormat;
    QStringList listFormat;
    foreach (const QByteArray& name, QImageWriter::supportedImageFormats()) {
        const QString strName = QString::fromLatin1(name);
        listFormat.append(tr("%1 files(*.%2)").arg(strName.toUpper(), strName.toLower()));
        mapFilterFormat.insert(listFormat.back(), name);
    }

    QString selectedFormat;
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        tr("Select image file"),
        QString{},
        listFormat.join(QLatin1String(";;")),
        &selectedFormat
    );
    if (!fileName.isEmpty()) {
        auto itFound = mapFilterFormat.find(selectedFormat);
        const char* format =
                itFound != mapFilterFormat.cend() ?
                    itFound.value().constData() :
                    nullptr;

        Image_PixMap occPix;
        const QImage img = this->createImageView(occPix);
        if (img.isNull() || !img.save(fileName, format)) {
            QtWidgetsUtils::asyncMsgBoxCritical(this, tr("Error"), tr("Failed to save image '%1'").arg(fileName));
        }
    }
}

void DialogSaveImageView::clipboardCopy()
{
    Image_PixMap occPix;
    const QImage img = this->createImageView(occPix);
    if (!img.isNull())
        QApplication::clipboard()->setImage(img.copy(), QClipboard::Clipboard);
}

void DialogSaveImageView::preview()
{
    Image_PixMap occPix;
    const QImage img = this->createImageView(occPix);
    if (!img.isNull()) {
        auto label = new QLabel(this, Qt::Dialog);
        label->setPixmap(QPixmap::fromImage(img));
        label->setWindowTitle(
            tr("%1x%2 %3")
                .arg(img.width())
                .arg(img.height())
                .arg(m_ui->checkBox_KeepRatio->isChecked() ? tr("Keep ratio") : tr("Free ratio"))
        );
        label->setAttribute(Qt::WA_DeleteOnClose, true);
        label->show();
    }
}

QImage DialogSaveImageView::createImageView(Image_PixMap& storage) const
{
    return renderViewImage(m_view, storage, {m_ui->edit_Width->value(), m_ui->edit_Height->value()},
                           m_ui->checkBox_KeepRatio->isChecked(), m_arrows);
}

QImage renderViewImage(const OccHandle<V3d_View>& view, Image_PixMap& storage, const QSize& size,
                       bool keepRatio, const IssueArrows* arrows)
{
    storage.SetTopDown(true);
    if (!view->ToPixMap(storage, size.width(), size.height(), Graphic3d_BT_RGBA, keepRatio))
        return {};

    QImage image(storage.ChangeData(), int(storage.Width()), int(storage.Height()),
                 int(storage.SizeRowBytes()), QImage::Format_RGBA8888);
    if (arrows)
        arrows->drawOnImage(image, keepRatio);
    return image;
}

} // namespace Mayo
