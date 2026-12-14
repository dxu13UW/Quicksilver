#include "ui/update_banner.h"
#include "ui/text_tone.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace qs::ui {

namespace {
bool openWith(const UrlOpener &opener, const QString &url)
{
    if (!update::isSafeReleaseUrl(url))
        return false;
    const QUrl u(url, QUrl::StrictMode);
    return opener ? opener(u) : QDesktopServices::openUrl(u);
}
} // namespace

// ---- UpdateNotesDialog ----

UpdateNotesDialog::UpdateNotesDialog(const update::Status &status, UrlOpener opener, QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("whatsNewDialog"));
    setWindowTitle(QStringLiteral("What's new in Quicksilver %1").arg(status.latest));
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(false);

    auto *heading = new QLabel(QStringLiteral("What's new in Quicksilver %1").arg(status.latest));
    heading->setTextFormat(Qt::PlainText);
    QFont hf = heading->font();
    hf.setBold(true);
    hf.setPointSizeF(hf.pointSizeF() * 1.15);
    heading->setFont(hf);

    m_notes = new QPlainTextEdit;
    m_notes->setObjectName(QStringLiteral("whatsNewNotes"));
    m_notes->setReadOnly(true);
    m_notes->setPlainText(status.notes.trimmed().isEmpty() ? QStringLiteral("This release has no notes.")
                                                           : status.notes);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    if (update::isSafeReleaseUrl(status.releaseUrl)) {
        m_openPage = buttons->addButton(QStringLiteral("Open release page on GitHub"), QDialogButtonBox::ActionRole);
        m_openPage->setObjectName(QStringLiteral("whatsNewOpenPage"));
        m_openPage->setToolTip(status.releaseUrl);
        const QString url = status.releaseUrl;
        connect(m_openPage, &QPushButton::clicked, this, [opener, url] { openWith(opener, url); });
    }

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(heading);
    layout->addWidget(m_notes, 1);
    layout->addWidget(buttons);
    resize(560, 420);
}

// ---- UpdateBanner ----

UpdateBanner::UpdateBanner(UpdateController *controller, QWidget *parent) : QWidget(parent), m_controller(controller)
{
    setObjectName(QStringLiteral("updateArea"));
    m_frame = new QFrame;
    m_frame->setObjectName(QStringLiteral("updateBanner"));
    m_frame->setStyleSheet(QStringLiteral("QFrame#updateBanner { border: 1px solid %1; border-radius: 6px; }")
                               .arg(toneHex(Tone::Accent)));
    m_text = new QLabel;
    m_text->setObjectName(QStringLiteral("updateBannerText"));
    m_text->setTextFormat(Qt::PlainText);
    QFont bf = m_text->font();
    bf.setBold(true);
    m_text->setFont(bf);
    m_whatsNew = new QPushButton(QStringLiteral("What's new"));
    m_whatsNew->setObjectName(QStringLiteral("updateWhatsNew"));
    m_install = new QPushButton(QStringLiteral("Restart and update"));
    m_install->setObjectName(QStringLiteral("updateInstall"));
    m_install->setToolTip(QStringLiteral("Closes Quicksilver and runs the downloaded installer. Windows asks for "
                                         "permission first."));
    m_downloadPage = new QPushButton(QStringLiteral("Open download page"));
    m_downloadPage->setObjectName(QStringLiteral("updateDownloadPage"));
    m_later = new QPushButton(QStringLiteral("Later"));
    m_later->setObjectName(QStringLiteral("updateLater"));
    m_later->setToolTip(QStringLiteral("Hide this until Quicksilver starts again or a newer version is out"));
    m_error = new QLabel;
    m_error->setObjectName(QStringLiteral("updateBannerError"));
    m_error->setTextFormat(Qt::PlainText);
    m_error->setWordWrap(true);
    m_error->setStyleSheet(toneStyle(Tone::Red));
    m_error->hide();

    auto *row = new QHBoxLayout;
    row->addWidget(m_text, 1);
    for (QPushButton *b : {m_whatsNew, m_install, m_downloadPage, m_later})
        row->addWidget(b);
    auto *frameLayout = new QVBoxLayout(m_frame);
    frameLayout->setContentsMargins(10, 6, 10, 6);
    frameLayout->addLayout(row);
    frameLayout->addWidget(m_error);

    m_note = new QLabel;
    m_note->setObjectName(QStringLiteral("updateNote"));
    m_note->setTextFormat(Qt::PlainText);
    m_note->setWordWrap(true);
    m_note->hide();
    m_noteTimer = new QTimer(this);
    m_noteTimer->setSingleShot(true);
    m_noteTimer->setInterval(kNoteMs);
    connect(m_noteTimer, &QTimer::timeout, m_note, &QLabel::hide);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_frame);
    layout->addWidget(m_note);

    connect(m_whatsNew, &QPushButton::clicked, this, &UpdateBanner::openNotes);
    connect(m_install, &QPushButton::clicked, this, &UpdateBanner::onInstall);
    connect(m_later, &QPushButton::clicked, m_controller, &UpdateController::later);
    connect(m_downloadPage, &QPushButton::clicked, this, &UpdateBanner::openDownloadPage);
    connect(m_controller, &UpdateController::bannerChanged, this, &UpdateBanner::refresh);
    connect(m_controller, &UpdateController::statusChanged, this, &UpdateBanner::refresh);
    connect(m_controller, &UpdateController::manualResult, this, &UpdateBanner::showNote);
    refresh();
}

void UpdateBanner::refresh()
{
    using B = UpdateController::Banner;
    const B kind = m_controller->banner();
    const QString latest = m_controller->status().latest;
    const QString key = QStringLiteral("%1|%2").arg(int(kind)).arg(latest);
    if (key != m_shownFor) {
        m_shownFor = key;
        m_error->hide(); // an old error is about another banner
        m_install->setEnabled(true);
    }
    m_frame->setVisible(kind != B::None);
    m_whatsNew->setVisible(kind == B::Ready);
    m_install->setVisible(kind == B::Ready);
    m_downloadPage->setVisible(kind == B::Available);
    m_later->setVisible(kind != B::None);
    if (kind == B::Ready)
        m_text->setText(QStringLiteral("Quicksilver %1 is ready to install").arg(latest));
    else if (kind == B::Available)
        m_text->setText(QStringLiteral("Quicksilver %1 is available").arg(latest));
    else
        m_text->clear();
    m_downloadPage->setToolTip(update::downloadPageUrl(m_controller->status()));
}

bool UpdateBanner::bannerShown() const { return m_frame->isVisibleTo(this); }
QString UpdateBanner::text() const { return bannerShown() ? m_text->text() : QString(); }
QString UpdateBanner::errorText() const { return m_error->isVisibleTo(this) ? m_error->text() : QString(); }
QString UpdateBanner::noteText() const { return m_note->isVisibleTo(this) ? m_note->text() : QString(); }

void UpdateBanner::showNote(const QString &text, bool error)
{
    m_noteIsError = error;
    m_note->setText(text);
    m_note->setStyleSheet(toneStyle(error ? Tone::Red : Tone::Muted));
    m_note->setVisible(!text.isEmpty());
    m_noteTimer->start();
}

void UpdateBanner::openNotes()
{
    if (m_dialog) {
        m_dialog->raise();
        m_dialog->activateWindow();
        return;
    }
    m_dialog = new UpdateNotesDialog(m_controller->status(), m_opener, window());
    m_dialog->show();
}

void UpdateBanner::onInstall()
{
    m_install->setEnabled(false); // one click, one attempt
    const QString error = m_controller->install();
    if (error.isEmpty())
        return; // quitting
    m_error->setText(error);
    m_error->show();
    m_install->setEnabled(true);
}

void UpdateBanner::openDownloadPage() { openWith(m_opener, update::downloadPageUrl(m_controller->status())); }

} // namespace qs::ui
