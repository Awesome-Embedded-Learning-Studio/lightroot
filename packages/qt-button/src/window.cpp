#include "window.h"

#include <QRawFont>

Window::Window() {
    ui.setupUi(this);
    ui.platform->setText(ui.platform->text().arg(qVersion()));
    caption = ui.button->text();
    connect(ui.button, &QPushButton::clicked, this, &Window::increment);
    renderCount();
}

void Window::increment() {
    ++clicks;
    renderCount();
}

void Window::renderCount() {
    QPalette colors = palette();
    colors.setColor(QPalette::Window, clicks % 2 ? QColor(0xe64419) : QColor(0x173b7d));
    setPalette(colors);
    ui.button->setText(caption.arg(clicks));
}

bool Window::hasGlyphs() const {
    const auto supports = [](const auto* widget) {
        const auto font = QRawFont::fromFont(widget->font());
        if (!font.isValid() || font.familyName() != QStringLiteral("Noto Sans CJK SC")) {
            return false;
        }
        for (QChar ch : widget->text()) {
            if (!font.supportsCharacter(ch)) {
                return false;
            }
        }
        return true;
    };
    return supports(ui.greeting) && supports(ui.translation) && supports(ui.button);
}

bool Window::testClick() {
    const auto before = clicks;
    ui.button->click();
    return clicks == before + 1 && ui.button->text() == caption.arg(clicks);
}
