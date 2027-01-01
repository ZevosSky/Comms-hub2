/**
 * @file SignInDialog.cpp
 * @brief HTTP sign-in dialog.
 */
#include "engine/common/SignInDialog.h"

#include "engine/common/PageMessages.h"
#include "platform/dock/DockStage.h"

#include <QAuthenticator>
#include <QBoxLayout>
#include <QGridLayout>
#include <QPointer>
#include <QPushButton>
#include <QTimer>

#include <chrono>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace hub
{

namespace
{

QString explain(const SignInDialog::Question& question)
{
    QString why = u"It is needed for a page in %1."_s.arg(question.serviceName);
    // Edge would answer such a server by itself, with what Windows knows. A stranger in the same network could be that server.
    if (question.isForWindows) { why += u" At work this is often the password of Windows. Type it only if you know this address."_s; }
    return question.isEncrypted ? why : why + u" This connection is not encrypted, so others could read your password."_s;
}

} // namespace

SignInDialog::SignInDialog(const Question& question, QWidget& page)
    : Box(u"Sign in - %1"_s.arg(question.serviceName),
          (question.isProxy ? u"The proxy %1 asks for a user name and password"_s : u"%1 asks for a user name and password"_s).arg(question.host),
          explain(question), { u"Cancel"_s, u"Sign in"_s }, &page)
{
    setObjectName(u"signInDialog"_s);
    setWindowModality(Qt::WindowModal);
    setAskedByPage();
    if (!question.isEncrypted) { setWarning(); }

    m_password.setEchoMode(QLineEdit::Password);
    auto* form = new QGridLayout;
    form->setContentsMargins(Reach, 14, Reach - Ring, 0);
    form->setVerticalSpacing(8);
    form->setHorizontalSpacing(12);
    form->setColumnStretch(1, 1);
    const auto field = [&](const QString& name, QLineEdit& edit)
    {
        const int row = form->rowCount();
        edit.setAccessibleName(name);
        form->addWidget(new PlainText(name, QPalette::WindowText, this), row, 0, Qt::AlignVCenter);
        form->addWidget(&edit, row, 1);
    };
    field(u"User name"_s, m_user);
    field(u"Password"_s, m_password);
    form->setColumnMinimumWidth(0, em(6));
    body().addLayout(form);
    setTabOrder(&m_user, &m_password);
    setTabOrder(&m_password, buttons().constFirst());
    setDefault(1);
    m_user.setFocus(Qt::OtherFocusReason);

    // The page waits for the answer, so a question nobody is there to answer must not stay for ever.
    QTimer::singleShot(2min, this, &QDialog::reject);
    // Nor lie in front of another app. Who only minimises the window, to look the password up, finds it as it was. So it is after a film that the
    // dock has made way for. But the box belongs to the window it was asked in: nobody sees it once the page is in another one.
    watchSight(page, *this, [this, &page, home = page.window()]
    {
        const QWidget* const window = page.window();
        const bool comesBack = window->isMinimized() || window->property(DockStage::MakesWay).toBool();
        if (window != home || (!isInFront(page, nullptr) && !comesBack)) { reject(); }
    });
}

void SignInDialog::ask(const Question& question, QAuthenticator& answer, QWidget& page)
{
    const QPointer<SignInDialog> dialog(new SignInDialog(question, page));
    const bool accepted = dialog->exec() == 1;
    if (!dialog || !accepted)
    {
        answer = QAuthenticator();
        delete dialog;
        return;
    }
    answer.setUser(dialog->user());
    answer.setPassword(dialog->password());
    delete dialog;
}

} // namespace hub
