/**
 * @file SecurityKeyRequest.cpp
 * @brief The engine's words for what goes on with a security key, in the app's.
 */
#include "engine/qtwebengine/SecurityKeyRequest.h"

#include "boxes/SecurityKeyBox.h"
#include "engine/common/InputHold.h"

#include <QWebEngineWebAuthUxRequest>

#include <optional>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

using Request = QWebEngineWebAuthUxRequest;
using Step = SecurityKeyBox::Step;

QString describe(Request::PinEntryError error)
{
    switch (error)
    {
    case Request::PinEntryError::NoError: break;
    case Request::PinEntryError::InternalUvLocked: return u"The key no longer takes your fingerprint."_s;
    case Request::PinEntryError::WrongPin: return u"That was not the right PIN."_s;
    case Request::PinEntryError::TooShort: return u"That PIN is too short."_s;
    case Request::PinEntryError::InvalidCharacters: return u"The key does not take these characters."_s;
    case Request::PinEntryError::SameAsCurrentPin: return u"That is the PIN it has already."_s;
    }
    return {};
}

void explainFailure(Request::RequestFailureReason reason, SecurityKeyBox::State& state)
{
    using Reason = Request::RequestFailureReason;
    state.advice = u"Ask for it again on the page, or choose another way to sign in there."_s;
    switch (reason)
    {
    case Reason::Timeout: state.problem = u"No security key answered"_s; return;
    case Reason::KeyNotRegistered: state.problem = u"The site does not know this security key"_s; return;
    case Reason::KeyAlreadyRegistered:
        state.problem = u"The site knows this security key already"_s;
        state.advice = u"There is no need to add it again. To add another one, plug that in and try again."_s;
        state.canRetry = true;
        return;
    case Reason::SoftPinBlock:
        state.problem = u"Too many wrong PINs"_s;
        state.advice = u"Take the key out, plug it in again, then try again."_s;
        state.canRetry = true;
        return;
    case Reason::HardPinBlock:
        state.problem = u"The security key has locked itself"_s;
        state.advice = u"There were too many wrong PINs. Only a reset makes it work again, and that removes every account on it. Choose another way to sign in on the page."_s;
        return;
    case Reason::AuthenticatorRemovedDuringPinEntry: state.problem = u"The security key was taken out too early"_s; return;
    case Reason::AuthenticatorMissingResidentKeys:
    case Reason::AuthenticatorMissingUserVerification:
    case Reason::AuthenticatorMissingLargeBlob:
    case Reason::NoCommonAlgorithms: state.problem = u"This security key cannot do what the site needs"_s; return;
    case Reason::StorageFull: state.problem = u"There is no room left on the security key"_s; return;
    case Reason::UserConsentDenied:
    case Reason::WinUserCancelled: break;
    }
    state.problem = u"The security key said no"_s;
}

/** Nullopt: it is over. */
std::optional<SecurityKeyBox::State> stateOf(const Request& request)
{
    SecurityKeyBox::State state;
    switch (request.state())
    {
    case Request::WebAuthUxState::FinishTokenCollection: state.step = Step::TouchAgain; break;
    case Request::WebAuthUxState::SelectAccount:
        state.step = Step::Account;
        state.accounts = request.userNames();
        break;
    case Request::WebAuthUxState::CollectPin:
    {
        const QWebEngineWebAuthPinRequest pin = request.pinRequest();
        state.step = pin.reason == Request::PinEntryReason::Challenge ? Step::Pin : Step::NewPin;
        state.problem = describe(pin.error);
        state.attempts = pin.remainingAttempts;
        state.minimumLength = pin.minPinLength;
        break;
    }
    case Request::WebAuthUxState::RequestFailed:
        state.step = Step::Failed;
        explainFailure(request.requestFailureReason(), state);
        break;
    case Request::WebAuthUxState::Cancelled:
    case Request::WebAuthUxState::Completed: return std::nullopt;
    default: break; // It waits for a key. Not every Qt we support has a name for that.
    }
    return state;
}

} // namespace

void showSecurityKeyBox(Request& request, const QString& serviceName, QWidget& parent)
{
    const std::optional<SecurityKeyBox::State> first = stateOf(request);
    if (!first) { return; }
    auto* box = new SecurityKeyBox(serviceName, request.relyingPartyId(), &parent);
    box->setState(*first);
    new InputHold(*box); // Its child.
    // The engine may be in the middle of telling us, so nothing here deletes or calls it at once.
    QObject::connect(&request, &Request::stateChanged, box, [box, &request]
    {
        if (const auto next = stateOf(request)) { box->setState(*next); }
        else { box->disconnect(&request); box->hide(); box->deleteLater(); }
    });
    QObject::connect(&request, &QObject::destroyed, box, [box] { box->hide(); box->deleteLater(); });
    QObject::connect(box, &SecurityKeyBox::pinEntered, &request, &Request::setPin);
    QObject::connect(box, &SecurityKeyBox::accountChosen, &request, [&request](int index) { request.setSelectedAccount(request.userNames().value(index)); });
    QObject::connect(box, &SecurityKeyBox::retried, &request, &Request::retry);
    QObject::connect(box, &QDialog::finished, &request, &Request::cancel, Qt::QueuedConnection);
    QObject::connect(box, &QDialog::finished, box, &QObject::deleteLater);
    box->show();
}

} // namespace hub
