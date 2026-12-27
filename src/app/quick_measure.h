// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <QWidget>
#include <memory>

namespace Mayo {
class WidgetGuiDocument;

class QuickMeasure : public QWidget {
    Q_OBJECT
public:
    explicit QuickMeasure(WidgetGuiDocument* owner);
    ~QuickMeasure() override;
    void setActive(bool on);
    void clear();

signals:
    void closeRequested();
    void classicRequested();

private:
    bool eventFilter(QObject* target, QEvent* event) override;
    struct State;
    std::unique_ptr<State> d;
};
} // namespace Mayo
