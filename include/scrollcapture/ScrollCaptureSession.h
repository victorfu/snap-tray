#pragma once

#include <QImage>
#include <atomic>
#include <memory>
#include <optional>

namespace snaptray::scrollcapture {

// Serialize transitions on the capture owner. An Attempt may be copied to
// workers: cancellation and the final commit compete for the same atomic
// state. Old tickets cannot affect a later attempt or a new session.
class ScrollCaptureSession final
{
public:
    enum class State { Idle, Capturing, Finalizing, WaitingForTop, Retired,
                       Committing, Completed, Rejected, Cancelled };

    class Attempt {
    public:
        Attempt() = default;
        State state() const;
        bool cancel() const;
        bool beginCommit() const;
        bool cancelled() const;
    private:
        friend class ScrollCaptureSession;
        std::shared_ptr<std::atomic<State>> status;
        bool transition(State from, State to) const;
    };

    struct Step {
        Attempt attempt;
        int sequence;
    };

    static constexpr int returnTimeoutMs = 10000;
    static constexpr int stableTopMs = 300;

    ScrollCaptureSession() = default;
    ~ScrollCaptureSession();
    ScrollCaptureSession(const ScrollCaptureSession&) = delete;
    ScrollCaptureSession& operator=(const ScrollCaptureSession&) = delete;

    Attempt start(int maxSteps, int strictPairs, bool allowRestart);
    State state() const { return m_current.state(); }
    int remaining() const { return m_remaining; }

    std::optional<Step> beginStep(const Attempt& attempt);
    // Re-evaluate one settled frame after the same input, even at the limit.
    std::optional<Step> beginRecheck(const Attempt& attempt);
    bool completeStep(const Step& step);
    bool beginFinalization(const Attempt& attempt);
    bool finish(const Attempt& attempt, bool success);

    // The caller validates document identity and height on every sample.
    // Supply no frame while away from the top. A successful restart has
    // its own generation, a verified seed and only the unspent budget.
    bool waitForTop(const Attempt& attempt);
    std::optional<Attempt> observeTop(const Attempt& attempt, bool sameDocument,
                                      bool atTop, const QImage& frame, qint64 elapsedMs);
    QImage verifiedTop(const Attempt& attempt) const;

private:
    Attempt newAttempt();
    bool current(const Attempt& attempt) const;

    Attempt m_current;
    int m_remaining = 0;
    int m_pending = 0;
    bool m_canRecheck = false;
    bool m_canRestart = false;
    int m_strictPairs = 1;
    int m_identical = 0;
    qint64 m_since = 0;
    QImage m_reference;
};

} // namespace snaptray::scrollcapture
