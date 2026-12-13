#pragma once
// The currency rates section of the dashboard (DASH-1, NFR-REL-3): a heading
// with the league, the source and the data's age, a STALE marker, a name
// filter, and either the sortable table or a message (waiting, loading,
// no rates). Updates keep the user's sort and scroll (the model updates rows
// in place).

#include <QPointer>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTableView;
class QTimer;

namespace qs {

class CurrencyIcons;
class RatesFeed;
class RatesSortProxy;

class RatesPanel : public QWidget {
    Q_OBJECT
public:
    explicit RatesPanel(RatesFeed *feed, QWidget *parent = nullptr);

    // Currency icons beside names and in the meta line (optional).
    void setCurrencyIcons(CurrencyIcons *icons);

    QTableView *table() const { return m_table; }
    QLineEdit *filterEdit() const { return m_filter; }
    // Ctrl+F (command center, Dashboard tab): focus the name filter and
    // select its text. Does nothing while the filter is disabled (no rates).
    void focusFilter();
    RatesSortProxy *proxy() const { return m_proxy; }
    // For tests and screenshots.
    bool showingTable() const;
    QString headingText() const;
    QString metaText() const;
    QString messageText() const;
    bool staleMarkerVisible() const;

    // H4: the backend failed and won't retry by itself. While there are no
    // rates, the message page says so (instead of "waiting") and offers
    // Restart backend / Open log folder.
    void setBackendFailed(bool failed);
    bool backendFailedShown() const;
    QPushButton *restartButton() const { return m_restart; }
    QPushButton *openLogButton() const { return m_openLog; }

signals:
    void restartRequested();
    void openLogFolderRequested();

public slots:
    void refresh();

private:
    RatesFeed *m_feed;
    RatesSortProxy *m_proxy;
    QLabel *m_heading;
    QLabel *m_meta;
    QLabel *m_staleChip;
    QLabel *m_offlineChip;
    QLineEdit *m_filter;
    QStackedWidget *m_stack;
    QTableView *m_table;
    QLabel *m_messageTitle;
    QLabel *m_messageBody;
    QWidget *m_messageActions;
    QPushButton *m_restart;
    QPushButton *m_openLog;
    bool m_backendFailed = false;
    QTimer *m_tick;
    QPointer<CurrencyIcons> m_icons;
};

} // namespace qs
