#include "window.h"

#include <QApplication>
#include <QFile>
#include <QSocketNotifier>
#include <QTimer>
#include <QWindow>

#include <cerrno>
#include <clocale>
#include <cstdio>
#include <cstring>
#include <langinfo.h>
#include <unistd.h>

namespace {
void defaultEnv(const char* name, const char* value) {
    if (qEnvironmentVariableIsEmpty(name)) {
        qputenv(name, value);
    }
}

int failure(const char* message) {
    std::fprintf(stderr, "qt-button: %s\n", message);
    return 1;
}

int probe(Window& window) {
    const auto platform = QApplication::platformName();
    bool supported = platform == "linuxfb" && std::strcmp(qVersion(), "6.9.1") == 0;
#if !defined(Q_PROCESSOR_ARM)
    // A desktop test must not substitute for a LinuxFB run on the board.
    supported = supported || platform == "offscreen";
#endif
    if (!supported || std::strcmp(qVersion(), QT_VERSION_STR) != 0) {
        return failure("unexpected Qt platform or version");
    }
    if (!window.hasGlyphs()) {
        return failure("Noto Sans CJK SC is missing or lacks required glyphs");
    }

    // Only read when the event loop says a byte is available. In particular, do
    // not wait for the rest of a partial serial line on the GUI thread.
    QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
    input.setEnabled(false);
    QByteArray line;
    bool clicked = false;
    bool finished = false;
    const auto announceFrame = [&] {
        window.repaint();
        // LinuxFB posts its framebuffer update after the widget paint event.
        QTimer::singleShot(60, &input, [&] {
            if (!window.windowHandle()->isExposed() || window.size() != QSize(480, 272)) {
                QApplication::exit(failure("expected a visible 480x272 window"));
                return;
            }
            std::puts(clicked ? "LR_QT_CLICKED" : "LR_QT_READY");
            std::fflush(stdout);
            input.setEnabled(true);
        });
    };
    QObject::connect(&input, &QSocketNotifier::activated, &input, [&] {
        char ch;
        const auto bytes = ::read(STDIN_FILENO, &ch, 1);
        if (bytes < 0 && (errno == EINTR || errno == EAGAIN)) {
            return;
        }
        if (bytes != 1 || line.size() > 6) {
            QApplication::exit(failure("invalid or closed probe input"));
            return;
        }
        if (ch != '\n') {
            line.append(ch);
            return;
        }
        if (line.endsWith('\r')) {
            line.chop(1);
        }
        input.setEnabled(false);
        if (!clicked && line == "click" && window.testClick()) {
            clicked = true;
            line.clear();
            announceFrame();
        } else if (clicked && line == "quit") {
            finished = true;
            QApplication::quit();
        } else {
            QApplication::exit(failure("expected click then quit, with a working button"));
        }
    });
    std::printf("Qt %s platform=%s font=Noto Sans CJK SC locale=%s\n", qVersion(),
                qPrintable(platform), std::setlocale(LC_CTYPE, nullptr));
    announceFrame();
    const int status = QApplication::exec();
    return finished ? status : 1;
}
} // namespace

int main(int argc, char** argv) {
    defaultEnv("LANG", "C.UTF-8");
    defaultEnv("QT_QPA_PLATFORM", "linuxfb");
    defaultEnv("QT_QPA_FONTDIR", "/usr/share/fonts");
    defaultEnv("QT_QPA_PLATFORM_PLUGIN_PATH", "/usr/lib/qt6/plugins/platforms");
    if (!std::setlocale(LC_CTYPE, "") || std::strcmp(nl_langinfo(CODESET), "UTF-8") != 0) {
        return failure("a UTF-8 locale is required");
    }
    QApplication app(argc, argv);
    const bool testing = app.arguments().contains("--probe");
    QFile style(":/style.qss");
    if (!style.open(QIODevice::ReadOnly)) {
        return failure("could not read embedded stylesheet");
    }
    app.setFont(QFont(QStringLiteral("Noto Sans CJK SC")));
    app.setStyleSheet(QString::fromUtf8(style.readAll()));
    Window window;
    if (testing && app.platformName() == "offscreen") {
        window.show();
    } else {
        window.showFullScreen();
    }
    return testing ? probe(window) : app.exec();
}
