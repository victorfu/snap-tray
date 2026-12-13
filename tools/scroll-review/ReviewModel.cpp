#include "ReviewModel.h"

#include "ToolbarStyle.h"
#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/RowHashShiftEstimator.h"
#include "settings/Settings.h"
#include "ui/DesignSystem.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QStyleHints>
#include <QtConcurrentRun>

namespace SnapTray {
using namespace snaptray::scrollcapture;

namespace {
// The same four independent cross-run checks as the design prototype.
constexpr struct Fixture { const char* digest; const char* name; } fixtures[] = {
    {"f012e4beabdf774f4f56185777d3551d7243759eac1c4eb3c61fc279f3b0d0f3", "Article"},
    {"206d3deda459ae8ecb3ac0fc8d4b94fd0864bcc3f605b2f83c202c5a3d04bd92", "RFC 1149"},
    {"5291f0dd592e7bebba31c82180914c0445706542f87fc72f2325a60b6c494bff", "W3C"},
    {"60af8b5aa151c69ca5c8ce6b84ab838410a234cce309f393fad7f88eb4fec481", "Debian"}
};
constexpr int maxBytes = 16 * 1024 * 1024;
constexpr int maxSteps = 128;
constexpr int minSide = 96;
constexpr int settleMs = 120;
}

ReviewModel::ReviewModel(const QImage& source, QObject* parent)
    : QObject(parent), m_source(source)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(settleMs);
    connect(&m_settle, &QTimer::timeout, this, &ReviewModel::append);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &ReviewModel::updateAppearance);
    updateAppearance();
}

void ReviewModel::setAppearance(int mode)
{
    if (mode < 0 || mode > 2 || mode == m_appearance) return;
    m_appearance = mode;
    updateAppearance();
    emit appearanceChanged();
}

void ReviewModel::updateAppearance()
{
    // Both the standalone executable and its test have a private INI store.
    const bool dark = m_appearance == 2 || (m_appearance == 0
        && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    auto settings = getSettings();
    settings.setValue("appearance/toolbarStyle", int(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light));
    settings.sync();
    DesignSystem::instance().refreshTheme();
}

void ReviewModel::pickFile()
{
    if (m_phase == Capturing || m_phase == Checking) return;
    const auto path = QFileDialog::getOpenFileName(nullptr, tr("開啟驗證長圖"), {}, tr("PNG 圖片 (*.png)"));
    if (!path.isEmpty()) load(path);
}

bool ReviewModel::load(const QString& path)
{
    if (m_phase == Capturing || m_phase == Checking) return false;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly) && file.size() <= maxBytes) {
        const auto bytes = file.read(maxBytes + 1);
        const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        for (const auto& fixture : fixtures) {
            if (hash != fixture.digest) continue;
            const auto image = QImage::fromData(bytes, "PNG").convertToFormat(QImage::Format_ARGB32);
            if (image.isNull()) break;
            m_source = image;
            m_label = QString::fromLatin1(fixture.name);
            reset();
            return true;
        }
    }
    m_error = tr("請選擇已核對的 article、rfc、w3 或 debian 原始 PNG。");
    emit changed();
    return false;
}

void ReviewModel::clear(Phase phase)
{
    m_attempt.cancel();
    m_settle.stop();
    m_pending = false;
    m_stream.reset();
    m_result = {};
    m_accepted = {};
    m_phase = phase;
    m_error.clear();
}

void ReviewModel::reset()
{
    clear(Selecting);
    emit changed();
    emit sourceChanged();
}

void ReviewModel::inspect()
{
    if (m_source.isNull() || m_phase != Selecting) return;
    clear(Reviewing);
    emit changed();
    emit sourceChanged();
}

void ReviewModel::cancel()
{
    if (m_phase != Capturing && m_phase != Checking) return;
    clear(Cancelled);
    emit changed();
}

void ReviewModel::reject(const QString& reason)
{
    m_session.finish(m_attempt, false);
    clear(Rejected);
    m_error = reason;
    emit changed();
}

void ReviewModel::start(const QRect& region)
{
    if (m_phase != Selecting || m_source.isNull()) return;
    if (!m_source.rect().contains(region) || region.width() < minSide || region.height() < minSide
        || region.bottom() == m_source.height() - 1) {
        reject(tr("範圍太小或已到頁尾，請重新選取。"));
        return;
    }
    m_attempt = m_session.start(maxSteps, 1, false);
    m_stream = std::make_shared<Stream>();
    m_accepted = region;
    m_requestedTop = region.top();
    m_frameHeight = region.height();
    m_error.clear();
    m_phase = Capturing;
    emit changed();
}

bool ReviewModel::canFinish() const
{
    return m_phase == Capturing && !busy() && m_accepted.height() > m_frameHeight;
}

void ReviewModel::moveTo(int top)
{
    if (m_phase != Capturing || top == m_requestedTop) return;
    if (top < m_requestedTop || top > m_source.height() - m_frameHeight) {
        reject(tr("捲動方向或範圍改變，已捨棄本次擷取。"));
        return;
    }
    m_requestedTop = top;
    m_settle.start();
    emit changed();
}

void ReviewModel::append()
{
    if (m_phase != Capturing || m_pending) return;
    const int previous = m_accepted.bottom() + 1 - m_frameHeight;
    const int shift = m_requestedTop - previous;
    if (!shift) return;
    if (shift <= 0 || shift >= m_frameHeight / 2) {
        reject(tr("捲動過快，請重新選取並縮短每次捲動距離。"));
        return;
    }
    const auto step = m_session.beginStep(m_attempt);
    if (!step) {
        reject(tr("已達擷取次數上限。"));
        return;
    }
    const QRect frame(m_accepted.x(), previous, m_accepted.width(), m_frameHeight);
    auto* watcher = new QFutureWatcher<QString>(this);
    m_pending = true;
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, step, shift] {
        watcher->deleteLater();
        if (!m_session.completeStep(*step)) return;
        m_pending = false;
        if (!watcher->result().isEmpty()) {
            reject(tr("無法核對接縫，已停止擷取。") + " (" + watcher->result() + ")");
            return;
        }
        m_accepted.setHeight(m_accepted.height() + shift);
        if (!m_settle.isActive()) append();
        emit changed();
    });
    watcher->setFuture(QtConcurrent::run([source=m_source, stream=m_stream, frame, shift, step]() -> QString {
        if (step->attempt.cancelled()) return QStringLiteral("cancelled");
        const auto before = source.copy(frame);
        const auto after = source.copy(frame.translated(0, shift));
        ShiftEstimatorOptions options;
        options.minMatchRatio = 1.0;
        const auto visual = estimateVerticalShift(computeRowHashes(before), computeRowHashes(after), options);
        if (visual.status != ShiftEstimate::Status::Found || visual.shift != shift)
            return QStringLiteral("unverified_motion");
        return stream->add({before, after, shift});
    }));
}

void ReviewModel::finish()
{
    if (!canFinish() || !m_session.beginFinalization(m_attempt)) return;
    m_phase = Checking;
    emit changed();
    auto* watcher = new QFutureWatcher<ScrollContentResult>(this);
    connect(watcher, &QFutureWatcher<ScrollContentResult>::finished, this, [this, watcher, attempt=m_attempt] {
        watcher->deleteLater();
        if (attempt.cancelled()) return;
        const auto result = watcher->result();
        if (!result.ok()) {
            reject(tr("末幀或內容核對失敗，沒有產生長圖。"));
            return;
        }
        // Commit only the in-memory review, never a file or clipboard.
        if (!attempt.beginCommit() || !m_session.finish(attempt, true)) return;
        m_result = result.image;
        m_stream.reset();
        m_phase = Reviewing;
        emit changed();
        emit sourceChanged();
    });
    watcher->setFuture(QtConcurrent::run([stream=m_stream, attempt=m_attempt, source=m_source, region=m_accepted] {
        auto result = stream->finish([&] { return attempt.cancelled(); });
        if (result.ok() && result.image != source.copy(region))
            return ScrollContentResult{QStringLiteral("reference_changed"), {}, {}};
        return result;
    }));
}
} // namespace SnapTray
