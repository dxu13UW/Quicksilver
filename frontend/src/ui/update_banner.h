#pragma once
// The update banner at the top of the command center (0.5.0; PROTOCOL
// "Updates"). Never in the in-game overlay.
//
// - Ready: "Quicksilver 0.5.1 is ready to install" with What's new,
//   Restart and update, Later.
// - Available with a download_error: "Quicksilver 0.5.1 is available" with
//   Open download page (and Later).
// - Anything else: no banner.
// A short note line under it shows "Check for updates now" results for 10 s.
// Install errors ("Update cancelled") stay in the banner until the next
// change. Everything the backend sends is shown as plain text; links open
// only if update::isSafeReleaseUrl.

#include "core/updates.h"

#include <QDialog>
#include <QPointer>
#include <QUrl>
#include <QWidget>

#include <functional>

class QFrame;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTimer;

namespace qs::ui {

using UrlOpener = std::function<bool(const QUrl &)>;

// "What's new": the release notes as plain text, plus a button for the
// release page when its URL is safe. Non-modal.
class UpdateNotesDialog : public QDialog {
    Q_OBJECT
public:
    UpdateNotesDialog(const update::Status &status, UrlOpener opener, QWidget *parent = nullptr);
    QPlainTextEdit *notesView() const { return m_notes; }
    QPushButton *openPageButton() const { return m_openPage; } // null when the URL isn't safe

private:
    QPlainTextEdit *m_notes = nullptr;
    QPushButton *m_openPage = nullptr;
};

class UpdateBanner : public QWidget {
    Q_OBJECT
public:
    explicit UpdateBanner(UpdateController *controller, QWidget *parent = nullptr);

    void setUrlOpener(UrlOpener opener) { m_opener = std::move(opener); }
    static constexpr int kNoteMs = 10000;

    bool bannerShown() const;
    QString text() const;
    QString errorText() const;
    QString noteText() const;
    bool noteIsError() const { return m_noteIsError; }
    QPushButton *whatsNewButton() const { return m_whatsNew; }
    QPushButton *installButton() const { return m_install; }
    QPushButton *laterButton() const { return m_later; }
    QPushButton *downloadPageButton() const { return m_downloadPage; }
    UpdateNotesDialog *notesDialog() const { return m_dialog; }

public slots:
    void showNote(const QString &text, bool error);
    void openNotes();

private:
    void refresh();
    void onInstall();
    void openDownloadPage();

    UpdateController *m_controller;
    UrlOpener m_opener;
    QFrame *m_frame = nullptr;
    QLabel *m_text = nullptr;
    QLabel *m_error = nullptr;
    QLabel *m_note = nullptr;
    QPushButton *m_whatsNew = nullptr;
    QPushButton *m_install = nullptr;
    QPushButton *m_later = nullptr;
    QPushButton *m_downloadPage = nullptr;
    QTimer *m_noteTimer = nullptr;
    bool m_noteIsError = false;
    QString m_shownFor; // "<banner>|<latest>" the error line belongs to
    QPointer<UpdateNotesDialog> m_dialog;
};

} // namespace qs::ui
