#include "scrollcapture/ScrollCaptureSession.h"

namespace snaptray::scrollcapture {

using State = ScrollCaptureSession::State;

State ScrollCaptureSession::Attempt::state() const
{
    return status ? status->load() : State::Idle;
}

bool ScrollCaptureSession::Attempt::transition(State from, State to) const
{
    return status && status->compare_exchange_strong(from, to);
}

bool ScrollCaptureSession::Attempt::cancel() const
{
    State observed = state();
    while (observed == State::Capturing || observed == State::WaitingForTop || observed == State::Finalizing) {
        if (status->compare_exchange_weak(observed, State::Cancelled)) return true;
    }
    return false;
}

bool ScrollCaptureSession::Attempt::cancelled() const
{
    const auto value = state();
    return value == State::Cancelled || value == State::Retired;
}

bool ScrollCaptureSession::Attempt::beginCommit() const
{
    return transition(State::Finalizing, State::Committing);
}

ScrollCaptureSession::~ScrollCaptureSession()
{
    m_current.cancel();
}

bool ScrollCaptureSession::current(const Attempt& attempt) const
{
    return attempt.status && attempt.status == m_current.status;
}

ScrollCaptureSession::Attempt ScrollCaptureSession::newAttempt()
{
    m_current.status = std::make_shared<std::atomic<State>>(State::Capturing);
    m_pending = 0;
    m_canRecheck = false;
    return m_current;
}

ScrollCaptureSession::Attempt ScrollCaptureSession::start(int maxSteps, int strictPairs, bool allowRestart)
{
    const auto previous = state();
    if (previous != State::Idle && previous != State::Cancelled
        && previous != State::Rejected && previous != State::Completed) return {};
    if (maxSteps < 1 || strictPairs < 1) return {};
    m_remaining = maxSteps;
    m_strictPairs = strictPairs;
    m_canRestart = allowRestart;
    m_reference = {};
    return newAttempt();
}

std::optional<ScrollCaptureSession::Step> ScrollCaptureSession::beginStep(const Attempt& attempt)
{
    if (!current(attempt) || state() != State::Capturing || m_pending || !m_remaining)
        return std::nullopt;
    // Remaining counts down uniquely across both attempts.
    m_canRecheck = false;
    m_pending = m_remaining--;
    return Step{attempt, m_pending};
}

std::optional<ScrollCaptureSession::Step> ScrollCaptureSession::beginRecheck(const Attempt& attempt)
{
    if (!current(attempt) || state() != State::Capturing || m_pending || !m_canRecheck)
        return std::nullopt;
    // Negative tickets distinguish the retry from its original completion.
    m_canRecheck = false;
    m_pending = -(m_remaining + 1);
    return Step{attempt, m_pending};
}

bool ScrollCaptureSession::completeStep(const Step& step)
{
    if (!current(step.attempt) || state() != State::Capturing || !m_pending
        || step.sequence != m_pending) return false;
    m_canRecheck = m_pending > 0;
    m_pending = 0;
    m_reference = {};
    return true;
}

bool ScrollCaptureSession::beginFinalization(const Attempt& attempt)
{
    return current(attempt) && !m_pending && attempt.transition(State::Capturing, State::Finalizing);
}

bool ScrollCaptureSession::finish(const Attempt& attempt, bool success)
{
    if (!current(attempt)) return false;
    if (success) return attempt.transition(State::Committing, State::Completed);
    m_reference = {};
    return attempt.transition(State::Capturing, State::Rejected)
        || attempt.transition(State::WaitingForTop, State::Rejected)
        || attempt.transition(State::Finalizing, State::Rejected)
        || attempt.transition(State::Committing, State::Rejected);
}

bool ScrollCaptureSession::waitForTop(const Attempt& attempt)
{
    if (!current(attempt) || !m_canRestart || !m_remaining
        || !attempt.transition(State::Finalizing, State::WaitingForTop)) return false;
    m_canRestart = false;
    m_reference = {};
    return true;
}

std::optional<ScrollCaptureSession::Attempt> ScrollCaptureSession::observeTop(
    const Attempt& attempt, bool sameDocument, bool atTop, const QImage& frame, qint64 elapsedMs)
{
    if (!current(attempt) || state() != State::WaitingForTop) return std::nullopt;
    if (!sameDocument || elapsedMs < 0 || elapsedMs >= returnTimeoutMs || (atTop && frame.isNull())) {
        finish(attempt, false);
        return std::nullopt;
    }
    if (!atTop || frame != m_reference) {
        m_reference = atTop ? frame : QImage{};
        m_since = elapsedMs;
        m_identical = 0;
        return std::nullopt;
    }
    if (++m_identical < m_strictPairs || elapsedMs - m_since < stableTopMs) return std::nullopt;
    if (!attempt.transition(State::WaitingForTop, State::Retired)) return std::nullopt;
    return newAttempt();
}

QImage ScrollCaptureSession::verifiedTop(const Attempt& attempt) const
{
    return current(attempt) && state() == State::Capturing ? m_reference : QImage{};
}

} // namespace snaptray::scrollcapture
