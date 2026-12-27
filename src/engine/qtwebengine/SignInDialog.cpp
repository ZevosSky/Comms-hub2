/**
 * @file SignInDialog.cpp
 * @brief HTTP sign-in dialog.
 */
#include "engine/qtwebengine/SignInDialog.h"

#include <QAuthenticator>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTimer>

#include <chrono>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace hub
{

SignInDialog::SignInDialog(const Question& question, QWidget* parent) : QDialog(parent)
{
    setObjectName(u"signInDialog"_s);
    setWindowTitle(u"Sign in - %1"_s.arg(question.serviceName));
    setWindowModality(Qt::WindowModal);

    const auto text = [this](const QString& content)
    {
        auto* label = new QLabel(content, this);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        return label;
    };
    auto* form = new QFormLayout(this);
    form->addRow(text((question.isProxy ? u"The proxy %1 asks for a user name and password."_s
                                        : u"%1 asks for a user name and password."_s).arg(question.host)));
    if (!question.isEncrypted) { form->addRow(text(u"This connection is not encrypted, so others could read your password."_s)); }

    m_password.setEchoMode(QLineEdit::Password);
    form->addRow(u"User name"_s, &m_user);
    form->addRow(u"Password"_s, &m_password);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    buttons->addButton(u"Sign in"_s, QDialogButtonBox::AcceptRole)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(buttons);

    // The page waits for the answer, so a question nobody is there to answer must not stay for ever.
    QTimer::singleShot(2min, this, &QDialog::reject);
}

void SignInDialog::ask(const Question& question, QAuthenticator& answer, QWidget& parent)
{
    const QPointer<SignInDialog> dialog(new SignInDialog(question, &parent));
    const bool accepted = dialog->exec() == QDialog::Accepted;
    if (!dialog || !accepted)
    {
        answer = QAuthenticator();
        delete dialog;
        return;
    }
    answer.setUser(dialog->m_user.text());
    answer.setPassword(dialog->m_password.text());
    delete dialog;
}

} // namespace hub
