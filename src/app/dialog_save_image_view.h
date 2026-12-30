/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#pragma once

#include "../base/occ_handle.h"
#include <QtCore/QPointer>
#include <QtWidgets/QDialog>
#include <V3d_View.hxx>

class Image_PixMap;

namespace Mayo {

class IssueArrows;

// Render the scene and its committed annotations, excluding all UI controls.
// The returned image shares the caller's pixel buffer.
QImage renderViewImage(const OccHandle<V3d_View>& view, Image_PixMap& storage, const QSize& size,
                       bool keepRatio, const IssueArrows* arrows);

class DialogSaveImageView : public QDialog {
    Q_OBJECT
public:
    DialogSaveImageView(const OccHandle<V3d_View>& view, QWidget* parent = nullptr, IssueArrows* arrows = nullptr);
    ~DialogSaveImageView();

    // The returned image shares the caller's pixel buffer.
    QImage createImageView(Image_PixMap& storage) const;

private:
    void saveFile();
    void clipboardCopy();
    void preview();

    class Ui_DialogSaveImageView* m_ui = nullptr;
    OccHandle<V3d_View> m_view;
    QPointer<IssueArrows> m_arrows;
};

} // namespace Mayo
