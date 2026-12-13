#include "ui/price_check_overlay.h"

#include "core/price_check.h"
#include "core/game_port.h"
#include "ui/overlay_window.h"

#include <QDebug>
#include <QDir>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QScreen>

namespace qs {

PriceCheckOverlay::PriceCheckOverlay(GamePort *port, PriceCheck *check, OverlayWindow *window, QObject *parent)
    : QObject(parent), m_port(port), m_check(check), m_window(window)
{
    m_openUrl = [](const QUrl &url) { return QDesktopServices::openUrl(url); };
    m_poll.setInterval(kPollMs);
    connect(&m_poll, &QTimer::timeout, this, &PriceCheckOverlay::pollMouse);

    connect(check, &PriceCheck::changed, this, &PriceCheckOverlay::onCheckChanged);
    connect(window, &OverlayWindow::checkLiveClicked, this, [this] {
        if (m_check->checkLive())
            qInfo() << "overlay: live listings requested by click";
    });
    connect(window, &OverlayWindow::openTradeSiteClicked, this, [this](const QUrl &url) {
        // Only ever a pathofexile.com/trade link (price::safeTradeUrl), and only on this click.
        qInfo() << "overlay: opening the trade site in the browser";
        if (m_openUrl && !m_openUrl(url))
            qWarning() << "overlay: the browser couldn't be opened";
    });
    connect(port, &GamePort::hotkeyUnavailable, this, [this](const QString &reason) {
        m_anchor = m_port->cursorPos();
        m_window->showFailure(QStringLiteral("Hotkey unavailable"),
                              reason + QStringLiteral(". Choose another key in %1 (in Quicksilver: Settings at the bottom "
                                                      "of the sidebar > Open settings folder), then restart "
                                                      "Quicksilver.")
                                           .arg(m_configPath.isEmpty()
                                                    ? QStringLiteral("client.ini")
                                                    : QDir::toNativeSeparators(m_configPath)));
        popUp();
    });
    connect(port, &GamePort::escapePressed, this, [this] { dismiss(QStringLiteral("Esc")); });
    connect(port, &GamePort::gameForegroundChanged, this, [this](bool inFront) {
        if (!inFront)
            dismiss(QStringLiteral("game left the foreground"));
    });
}

void PriceCheckOverlay::onCheckChanged()
{
    const PriceCheck::View &v = m_check->view();
    if (v.phase == PriceCheck::Phase::Idle)
        return; // dismissed; the window is already hidden
    if (v.serial != m_serial) {
        // A new hotkey press: open at the cursor as it is now.
        m_serial = v.serial;
        m_anchor = m_port->cursorPos();
    }
    m_window->render(v);
    popUp();
}

bool PriceCheckOverlay::isOpen() const { return m_window->isVisible(); }

void PriceCheckOverlay::popUp()
{
    QScreen *screen = QGuiApplication::screenAt(m_anchor);
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect bounds = screen ? screen->geometry() : QRect(m_anchor - QPoint(800, 600), QSize(1600, 1200));
    const bool wasOpen = isOpen();
    m_window->popUpNear(m_anchor, bounds);
    if (!wasOpen) {
        m_clicks.reset();
        m_port->setEscapeWanted(true);
        m_poll.start();
    }
}

void PriceCheckOverlay::pollMouse()
{
    if (!isOpen()) {
        m_poll.stop();
        return;
    }
    if (m_clicks.sample(m_port->mouseButtonDown(), m_port->cursorPos(), m_window->frameGeometry()))
        dismiss(QStringLiteral("click outside"));
}

void PriceCheckOverlay::dismiss(const QString &why)
{
    m_poll.stop();
    m_port->setEscapeWanted(false);
    if (!isOpen()) {
        m_check->dismiss();
        return;
    }
    m_window->hide();
    qInfo().noquote() << "overlay: closed (" + why + ")";
    m_check->dismiss(); // cancels a check that is still open
    emit dismissed(why);
}

} // namespace qs
