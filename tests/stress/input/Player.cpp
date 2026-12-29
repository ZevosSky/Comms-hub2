/**
 * @file Player.cpp
 * @brief See Input.h.
 */
#include "input/Input.h"

#include <QStringList>

#include <chrono>

using namespace Qt::StringLiterals;

namespace stress
{

namespace
{

void send(Input& input, const Beat& beat)
{
    switch (beat.kind)
    {
    case Beat::Kind::Move: input.move(beat.point); break;
    case Beat::Kind::Press: input.button(beat.detail, true); break;
    case Beat::Kind::Release: input.button(beat.detail, false); break;
    case Beat::Kind::Wheel: input.wheel(beat.detail, false); break;
    case Beat::Kind::WheelSideways: input.wheel(beat.detail, true); break;
    case Beat::Kind::KeyDown: input.key(beat.detail, true, false); break;
    case Beat::Kind::KeyRepeat: input.key(beat.detail, true, true); break;
    case Beat::Kind::KeyUp: input.key(beat.detail, false, false); break;
    }
}

} // namespace

QString ScreenWindow::told() const
{
    QStringList words { program.isEmpty() ? u"a program"_s : program, kind };
    if (!title.isEmpty()) { words.append(u'"' + title.simplified().left(60) + u'"'); }
    words.append(u"%1,%2 %3x%4"_s.arg(place.x()).arg(place.y()).arg(place.width()).arg(place.height()));
    return words.join(u' ');
}

Player::Player(std::unique_ptr<Input> input) : m_input(std::move(input)) {}

Player::~Player()
{
    stop();
}

void Player::play(const QList<Beat>& beats)
{
    stop();
    if (beats.isEmpty()) { return; }
    m_ends = false;
    m_playing = true;
    m_thread = std::thread([this, beats]
    {
        const auto start = std::chrono::steady_clock::now();
        for (const Beat& beat : beats)
        {
            std::this_thread::sleep_until(start + std::chrono::milliseconds(beat.at));
            // What goes down has to come up again, or every step after this one would find a button held.
            const bool lets = beat.kind == Beat::Kind::Release || beat.kind == Beat::Kind::KeyUp;
            if (!m_ends || lets) { send(*m_input, beat); }
        }
        m_input->finish();
        m_playing = false;
    });
}

void Player::stop()
{
    m_ends = true;
    if (m_thread.joinable()) { m_thread.join(); }
}

} // namespace stress
