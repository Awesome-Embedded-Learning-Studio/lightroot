#pragma once

#include "ui_window.h"

class Window final : public QWidget {
    Q_OBJECT

public:
    Window();
    bool hasGlyphs() const;
    bool testClick();

private slots:
    void increment();

private:
    void renderCount();
    Ui::Window ui;
    QString caption;
    quint64 clicks = 0;
};
