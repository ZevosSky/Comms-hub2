/**
 * @file SecurityKeyBox.h
 * @brief Leads through signing in with a security key: touch it, its PIN, which account. Always says which site asks.
 */
#pragma once

#include "boxes/Box.h"

#include <QLineEdit>

class QListWidget;
class QSpacerItem;
class QTimer;

namespace hub
{

class SecurityKeyBox final : public Box
{
    Q_OBJECT

public:
    enum class Step { Touch, TouchAgain, Account, Pin, NewPin, Failed };
    struct State
    {
        Step step = Step::Touch;
        QStringList accounts {};    ///< Account: the names on the key.
        QString problem {};         ///< Pin: what was wrong with the last one. Failed: the heading. One sentence.
        QString advice {};          ///< Failed: what to do about it.
        int attempts = 0;           ///< Pin: how many are left. 0: nobody knows.
        int minimumLength = 4;      ///< NewPin.
        bool canRetry = false;      ///< Failed.
    };

    SecurityKeyBox(const QString& serviceName, const QString& site, QWidget* parent);

    /** One box for the whole way. A new one for each step would lose what is being typed. */
    void setState(const State& state);
    static bool isOpen();

    void done(int answer) override;

signals:
    // Anything else that ends the box is a "no": finished().
    void accountChosen(int index);
    void pinEntered(const QString& pin);
    void retried();

private:
    void askForTouch(bool late);
    void refresh();
    void setWaiting(bool waiting);
    int chosenAccount() const;                              ///< -1: none.

    QString m_site;
    State m_state;
    QWidget* m_fields;              // Children, like everything in a box.
    QLineEdit* m_pin;
    QLineEdit* m_repeated;
    PlainText* m_repeatedLabel;
    QListWidget* m_accounts;
    QSpacerItem* m_aboveAccounts;                           // Of the body.
    QTimer* m_late;                 // The site itself may wait for many minutes.
};

} // namespace hub
