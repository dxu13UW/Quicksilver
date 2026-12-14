#pragma once
// The command center's "Shortcuts" tab (F9; REQUIREMENTS CMD-1, CMD-4): the
// chat shortcut list (key -> chat text) with a small form to add, change and
// remove entries. Above it (0.4.1) a fixed, read-only "Price check" row shows
// the price-check key (from client.ini) so every key Quicksilver uses is
// listed in one place; it isn't edited here. Every change goes through ChatShortcutStore, which validates
// and saves it to client.ini first; a refusal is shown in plain words and
// nothing changes.

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace qs {

class ChatShortcutStore;

class ShortcutsPanel : public QWidget {
    Q_OBJECT
public:
    explicit ShortcutsPanel(ChatShortcutStore *store, QWidget *parent = nullptr);

    QTableWidget *table() const { return m_table; }
    // The read-only price-check row (one row: key, what it does).
    QTableWidget *priceCheckTable() const { return m_priceTable; }
    QLineEdit *keyEdit() const { return m_key; }
    QLineEdit *textEdit() const { return m_text; }
    QPushButton *addButton() const { return m_add; }
    QPushButton *saveButton() const { return m_save; }
    QPushButton *removeButton() const { return m_remove; }
    QString messageText() const;
    bool messageIsError() const { return m_messageIsError; }
    QString unavailableText() const;

public slots:
    // Another program holds this key, so it does nothing in the game.
    void showKeyUnavailable(const QString &keyText);
    // client.ini's full path for the "Saved in …" line (UX H2).
    void setConfigPath(const QString &path);

private:
    void refill();
    void onSelection();
    void onAdd();
    void onSave();
    void onRemove();
    void showMessage(const QString &text, bool error);
    void refreshRules(const QString &configPath);
    int selectedRow() const;
    void fitPriceTable();

protected:
    void showEvent(QShowEvent *e) override;

private:

    ChatShortcutStore *m_store;
    QTableWidget *m_table = nullptr;
    QTableWidget *m_priceTable = nullptr;
    QLineEdit *m_key = nullptr;
    QLineEdit *m_text = nullptr;
    QPushButton *m_add = nullptr;
    QPushButton *m_save = nullptr;
    QPushButton *m_remove = nullptr;
    QLabel *m_rules = nullptr;
    QLabel *m_message = nullptr;
    QLabel *m_unavailable = nullptr;
    bool m_messageIsError = false;
};

} // namespace qs
