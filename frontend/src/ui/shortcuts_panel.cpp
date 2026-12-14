#include "ui/shortcuts_panel.h"
#include "ui/text_tone.h"

#include "core/chat_shortcuts.h"

#include <QDir>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

namespace qs {

ShortcutsPanel::ShortcutsPanel(ChatShortcutStore *store, QWidget *parent) : QWidget(parent), m_store(store)
{
    // The price-check key, shown read-only above the chat shortcuts (0.4.1).
    m_priceTable = new QTableWidget(1, 2);
    m_priceTable->setObjectName(QStringLiteral("priceCheckTable"));
    m_priceTable->setHorizontalHeaderLabels({QStringLiteral("Key"), QStringLiteral("Price check")});
    m_priceTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_priceTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_priceTable->setFocusPolicy(Qt::NoFocus);
    m_priceTable->setTabKeyNavigation(false);
    m_priceTable->setShowGrid(false);
    m_priceTable->setWordWrap(false);
    m_priceTable->setAccessibleName(QStringLiteral("Price check key"));
    m_priceTable->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_priceTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_priceTable->verticalHeader()->hide();
    m_priceTable->horizontalHeader()->setHighlightSections(false);
    m_priceTable->horizontalHeader()->setSectionsClickable(false);
    m_priceTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_priceTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_priceTable->setColumnWidth(0, 140);
    m_priceTable->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    {
        auto *keyItem = new QTableWidgetItem(store->priceHotkey().toString());
        auto *whatItem = new QTableWidgetItem(QStringLiteral("Price-checks the item under the cursor"));
        for (QTableWidgetItem *item : {keyItem, whatItem})
            item->setFlags(Qt::ItemIsEnabled); // not selectable, not editable
        m_priceTable->setItem(0, 0, keyItem);
        m_priceTable->setItem(0, 1, whatItem);
    }

    auto *heading = new QLabel(QStringLiteral("Chat shortcuts"));
    QFont hf = heading->font();
    hf.setPointSizeF(hf.pointSizeF() * 1.25);
    hf.setBold(true);
    heading->setFont(hf);

    auto *intro = new QLabel(
        QStringLiteral("While Path of Exile is the active window, each key below sends one chat message or "
                       "command, as if you opened chat, typed it and pressed Enter. In every other program the key "
                       "keeps its usual job. Close the chat box before you press one: if it is already open with "
                       "text in it, the shortcut sends that text instead."));
    intro->setWordWrap(true);
    intro->setStyleSheet(ui::toneStyle(ui::Tone::Muted));

    m_unavailable = new QLabel;

    m_unavailable->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    m_unavailable->setWordWrap(true);
    m_unavailable->setStyleSheet(ui::toneStyle(ui::Tone::Amber));
    m_unavailable->hide();

    m_table = new QTableWidget(0, 2);
    m_table->setObjectName(QStringLiteral("shortcutsTable"));
    m_table->setHorizontalHeaderLabels({QStringLiteral("Key"), QStringLiteral("Sends")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setTabKeyNavigation(false);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setAccessibleName(QStringLiteral("Chat shortcuts"));
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->setColumnWidth(0, 140);

    m_key = new QLineEdit;
    m_key->setPlaceholderText(QStringLiteral("F5, Shift+F6, Ctrl+Alt+H"));
    m_key->setAccessibleName(QStringLiteral("Shortcut key"));
    m_key->setMaximumWidth(220);
    m_text = new QLineEdit;
    m_text->setPlaceholderText(QStringLiteral("/hideout, /menagerie, @friend on my way"));
    m_text->setAccessibleName(QStringLiteral("Chat text to send"));
    auto *form = new QFormLayout;
    form->addRow(QStringLiteral("Key:"), m_key);
    form->addRow(QStringLiteral("Chat text:"), m_text);

    m_add = new QPushButton(QStringLiteral("Add shortcut"));
    m_save = new QPushButton(QStringLiteral("Save changes"));
    m_save->setToolTip(QStringLiteral("Replace the selected shortcut with the key and text above"));
    m_remove = new QPushButton(QStringLiteral("Remove"));
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(m_add);
    buttons->addWidget(m_save);
    buttons->addWidget(m_remove);
    buttons->addStretch(1);

    m_message = new QLabel;

    m_message->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    m_message->setWordWrap(true);
    m_message->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_message->hide();

    auto *rules = new QLabel;
    m_rules = rules;
    rules->setObjectName(QStringLiteral("shortcutRules"));
    rules->setTextFormat(Qt::PlainText);
    rules->setTextInteractionFlags(Qt::TextSelectableByMouse);
    refreshRules(QString());
    rules->setWordWrap(true);
    rules->setStyleSheet(ui::toneStyle(ui::Tone::Muted));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_priceTable);
    layout->addSpacing(6);
    layout->addWidget(heading);
    layout->addWidget(intro);
    layout->addWidget(m_unavailable);
    layout->addWidget(m_table, 1);
    layout->addLayout(form);
    layout->addLayout(buttons);
    layout->addWidget(m_message);
    layout->addWidget(rules);

    connect(m_table, &QTableWidget::itemSelectionChanged, this, &ShortcutsPanel::onSelection);
    connect(m_add, &QPushButton::clicked, this, &ShortcutsPanel::onAdd);
    connect(m_save, &QPushButton::clicked, this, &ShortcutsPanel::onSave);
    connect(m_remove, &QPushButton::clicked, this, &ShortcutsPanel::onRemove);
    connect(store, &ChatShortcutStore::changed, this, &ShortcutsPanel::refill);
    refill();
    fitPriceTable();
}

void ShortcutsPanel::fitPriceTable()
{
    // Exactly the header and its one row (row heights can change with the
    // command center's text size, so this runs again on show).
    m_priceTable->resizeRowsToContents();
    if (m_priceTable->rowHeight(0) < m_table->verticalHeader()->defaultSectionSize())
        m_priceTable->setRowHeight(0, m_table->verticalHeader()->defaultSectionSize());
    m_priceTable->setFixedHeight(m_priceTable->horizontalHeader()->sizeHint().height() + m_priceTable->rowHeight(0) +
                                 2 * m_priceTable->frameWidth());
}

void ShortcutsPanel::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    fitPriceTable();
    m_priceTable->setColumnWidth(0, m_table->columnWidth(0)); // keys line up with the chat table
}

int ShortcutsPanel::selectedRow() const
{
    const auto rows = m_table->selectionModel()->selectedRows();
    return rows.isEmpty() ? -1 : rows.first().row();
}

void ShortcutsPanel::refill()
{
    const int keep = selectedRow();
    {
        const QSignalBlocker block(m_table);
        m_table->clearSelection();
        const auto &list = m_store->shortcuts();
        m_table->setRowCount(int(list.size()));
        for (int i = 0; i < list.size(); ++i) {
            m_table->setItem(i, 0, new QTableWidgetItem(list.at(i).key.toString()));
            m_table->setItem(i, 1, new QTableWidgetItem(list.at(i).text));
        }
        if (keep >= 0 && keep < list.size())
            m_table->selectRow(keep);
    }
    m_save->setEnabled(selectedRow() >= 0);
    m_remove->setEnabled(selectedRow() >= 0);
}

void ShortcutsPanel::onSelection()
{
    const int row = selectedRow();
    m_save->setEnabled(row >= 0);
    m_remove->setEnabled(row >= 0);
    if (row >= 0 && row < m_store->shortcuts().size()) {
        const chat::Shortcut &s = m_store->shortcuts().at(row);
        m_key->setText(s.key.toString());
        m_text->setText(s.text);
    }
}

void ShortcutsPanel::showMessage(const QString &text, bool error)
{
    m_messageIsError = error;
    m_message->setText(text);
    m_message->setStyleSheet(ui::toneStyle(error ? ui::Tone::Red : ui::Tone::Green));
    m_message->setVisible(!text.isEmpty());
}

QString ShortcutsPanel::messageText() const { return m_message->isVisibleTo(this) ? m_message->text() : QString(); }
QString ShortcutsPanel::unavailableText() const
{
    return m_unavailable->isVisibleTo(this) ? m_unavailable->text() : QString();
}

void ShortcutsPanel::onAdd()
{
    const QString error = m_store->add(m_key->text(), m_text->text());
    if (!error.isEmpty())
        return showMessage(error, true);
    const chat::Shortcut s = m_store->shortcuts().last();
    m_table->selectRow(int(m_store->shortcuts().size()) - 1);
    showMessage(QStringLiteral("Added: %1 sends \"%2\".").arg(s.key.toString(), s.text), false);
}

void ShortcutsPanel::onSave()
{
    const int row = selectedRow();
    const QString error = m_store->update(row, m_key->text(), m_text->text());
    if (!error.isEmpty())
        return showMessage(error, true);
    const chat::Shortcut s = m_store->shortcuts().at(row);
    m_key->setText(s.key.toString());
    m_text->setText(s.text);
    showMessage(QStringLiteral("Saved: %1 sends \"%2\".").arg(s.key.toString(), s.text), false);
}

void ShortcutsPanel::onRemove()
{
    const int row = selectedRow();
    const QString keyText = row >= 0 ? m_store->shortcuts().at(row).key.toString() : QString();
    const QString error = m_store->remove(row);
    if (!error.isEmpty())
        return showMessage(error, true);
    m_table->clearSelection();
    m_key->clear();
    m_text->clear();
    showMessage(QStringLiteral("Removed the %1 shortcut.").arg(keyText), false);
}

void ShortcutsPanel::setConfigPath(const QString &path) { refreshRules(path); }

void ShortcutsPanel::refreshRules(const QString &configPath)
{
    m_rules->setText(QStringLiteral("One line, up to %1 characters. Each key can be used once, and not the "
                                    "price-check hotkey (%2). Letters and digits need Ctrl or Alt; F-keys work "
                                    "alone. Saved in %3.")
                         .arg(chat::kMaxTextLength)
                         .arg(m_store->priceHotkey().toString(),
                              configPath.isEmpty() ? QStringLiteral("client.ini")
                                                   : QDir::toNativeSeparators(configPath)));
}

void ShortcutsPanel::showKeyUnavailable(const QString &keyText)
{
    m_unavailable->setText(QStringLiteral("%1 is held by another program, so it does nothing in the game right now. "
                                          "Close that program or pick another key.")
                               .arg(keyText));
    m_unavailable->show();
}

} // namespace qs
