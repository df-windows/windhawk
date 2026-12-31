// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#pragma once
#include <algorithm>
#include <cstdint>
namespace df::wt::feature::layout_persistence {
constexpr uint32_t kDefaultPeriodicIntervalSeconds = 1800;
constexpr uint32_t kMinPeriodicIntervalSeconds = 5;
constexpr uint32_t kMaxPeriodicIntervalSeconds = 86400;
constexpr uint32_t kDefaultDebounceMs = 2000;
constexpr uint32_t kMinDebounceMs = 250;
constexpr uint32_t kMaxDebounceMs = 30000;
constexpr uint32_t kDefaultStartupGraceSeconds = 15;
constexpr uint32_t kMaxStartupGraceSeconds = 120;
constexpr uint64_t kMaxStartupRestoreHoldMs = 60000;
constexpr uint32_t kStartupRetryPaddingMs = 250;
constexpr uint32_t kMinRetryDelayMs = 1000;
struct PersistenceConfig {
	uint32_t periodicIntervalSeconds = kDefaultPeriodicIntervalSeconds;
	uint32_t debounceMs = kDefaultDebounceMs;
	uint32_t startupGraceSeconds = kDefaultStartupGraceSeconds;
	bool flushToDisk = true;
};
enum class PersistSkipReason {
	kNone,
	kDisabled,
	kReentrancy,
	kStartupGrace,
	kNoWindows,
	kInteractionActive,
	kTooSoon,
};
struct PersistDecision {
	bool shouldPersist = false;
	bool shouldScheduleRetry = false;
	uint32_t retryDelayMs = 0;
	PersistSkipReason skipReason = PersistSkipReason::kNone;
};
struct PersistenceStats {
	uint64_t persistCount = 0;
	uint64_t periodicTriggerCount = 0;
	uint64_t eventTriggerCount = 0;
	uint64_t skippedCount = 0;
};
inline PersistenceConfig NormalizeConfig(int rawIntervalSec, int rawDebounceMs, int rawGraceSec, bool rawFlush) {
	PersistenceConfig r{};
	if (0 >= rawIntervalSec) {
		r.periodicIntervalSeconds = 0;
	}
	else {
		r.periodicIntervalSeconds = std::clamp(static_cast<uint32_t>(rawIntervalSec), kMinPeriodicIntervalSeconds, kMaxPeriodicIntervalSeconds);
	}
	if (0 >= rawDebounceMs) {
		r.debounceMs = 0;
	}
	else {
		r.debounceMs = std::clamp(static_cast<uint32_t>(rawDebounceMs), kMinDebounceMs, kMaxDebounceMs);
	}
	if (0 >= rawGraceSec) {
		r.startupGraceSeconds = 0;
	}
	else {
		r.startupGraceSeconds = std::min(static_cast<uint32_t>(rawGraceSec), kMaxStartupGraceSeconds);
	}
	r.flushToDisk = rawFlush;
	return r;
}
class PersistenceScheduler {
public:
	void BeginStartupRestore(uint64_t nowMs) {
		if (0 == m_activeStartupRestores) {
			m_startupRestoreStartedMs = nowMs;
		}
		++m_activeStartupRestores;
	}
	void Configure(const PersistenceConfig& config) {
		m_config = config;
	}
	PersistenceConfig Config() const {
		return m_config;
	}
	bool EndStartupRestore() {
		bool r = false;
		if (0 < m_activeStartupRestores) {
			--m_activeStartupRestores;
			if (0 == m_activeStartupRestores && m_dirty && !m_shuttingDown && m_sessionPersistenceEnabled && 0 < m_config.debounceMs) {
				r = true;
			}
		}
		return r;
	}
	void EnterPersist() {
		m_inPersist = true;
	}
	PersistDecision EvaluatePersist(bool isPeriodic, uint64_t nowMs, uint32_t windowCount, bool interactionActive) {
		PersistDecision r{};
		if (isPeriodic) {
			++m_stats.periodicTriggerCount;
		}
		if (m_shuttingDown || !m_sessionPersistenceEnabled) {
			r.skipReason = PersistSkipReason::kDisabled;
			++m_stats.skippedCount;
		}
		else if (m_inPersist) {
			r.skipReason = PersistSkipReason::kReentrancy;
			if (!isPeriodic || m_dirty) {
				r.shouldScheduleRetry = true;
				r.retryDelayMs = RetryDelayMs();
			}
			++m_stats.skippedCount;
		}
		else {
			uint64_t remainingGraceMs = RemainingStartupHoldMs(nowMs);
			if (0 < remainingGraceMs) {
				r.skipReason = PersistSkipReason::kStartupGrace;
				if (!isPeriodic || m_dirty) {
					r.shouldScheduleRetry = true;
					r.retryDelayMs = static_cast<uint32_t>(std::min<uint64_t>(remainingGraceMs, 125000ULL));
				}
				++m_stats.skippedCount;
			}
			else if (0 == windowCount) {
				r.skipReason = PersistSkipReason::kNoWindows;
				++m_stats.skippedCount;
			}
			else if (interactionActive) {
				r.skipReason = PersistSkipReason::kInteractionActive;
				r.shouldScheduleRetry = true;
				r.retryDelayMs = RetryDelayMs();
				++m_stats.skippedCount;
			}
			else if (isPeriodic && !m_dirty && m_hasPersisted && IsWithinPeriodicMinGap(nowMs)) {
				r.skipReason = PersistSkipReason::kTooSoon;
				++m_stats.skippedCount;
			}
			else {
				r.shouldPersist = true;
			}
		}
		return r;
	}
	bool IsShuttingDown() const {
		return m_shuttingDown;
	}
	void LeavePersist(uint64_t nowMs, bool succeeded) {
		m_inPersist = false;
		if (succeeded) {
			m_lastPersistMs = nowMs;
			m_hasPersisted = true;
			m_dirty = false;
			++m_stats.persistCount;
		}
	}
	void MarkAttached(uint64_t nowMs, bool isColdStart) {
		m_attachedAtMs = nowMs;
		m_isColdStart = isColdStart;
		m_shuttingDown = false;
	}
	void MarkShuttingDown() {
		m_shuttingDown = true;
	}
	uint32_t OnLayoutChanged(uint64_t nowMs) {
		uint32_t r = 0;
		++m_stats.eventTriggerCount;
		if (!m_shuttingDown && m_sessionPersistenceEnabled) {
			m_dirty = true;
			if (0 < m_config.debounceMs) {
				uint64_t remainingGraceMs = RemainingStartupHoldMs(nowMs);
				if (0 < remainingGraceMs) {
					uint64_t desired = std::max<uint64_t>(m_config.debounceMs, remainingGraceMs);
					r = static_cast<uint32_t>(std::min<uint64_t>(desired, 125000ULL));
				}
				else {
					r = m_config.debounceMs;
				}
			}
		}
		return r;
	}
	uint32_t PeriodicTimerIntervalMs() const {
		uint32_t r = 0;
		if (!m_shuttingDown && m_sessionPersistenceEnabled && 0 < m_config.periodicIntervalSeconds) {
			r = m_config.periodicIntervalSeconds * 1000U;
		}
		return r;
	}
	void SetSessionPersistenceEnabled(bool enabled) {
		m_sessionPersistenceEnabled = enabled;
		if (!enabled) {
			m_dirty = false;
		}
	}
	PersistenceStats Stats() const {
		return m_stats;
	}
private:
	bool IsWithinPeriodicMinGap(uint64_t nowMs) const {
		bool r = false;
		if (nowMs >= m_lastPersistMs && 0 < m_config.periodicIntervalSeconds) {
			uint64_t minGapMs = std::min<uint64_t>(static_cast<uint64_t>(m_config.periodicIntervalSeconds) * 500ULL, 5000ULL);
			r = (nowMs - m_lastPersistMs) < minGapMs;
		}
		return r;
	}
	uint64_t RemainingStartupHoldMs(uint64_t nowMs) const {
		uint64_t r = 0;
		if (m_isColdStart && 0 < m_config.startupGraceSeconds) {
			uint64_t graceMs = static_cast<uint64_t>(m_config.startupGraceSeconds) * 1000ULL;
			if (nowMs >= m_attachedAtMs && (nowMs - m_attachedAtMs) < graceMs) {
				r = (graceMs - (nowMs - m_attachedAtMs)) + kStartupRetryPaddingMs;
			}
		}
		if (0 < m_activeStartupRestores) {
			uint64_t holdLimitMs = std::max<uint64_t>(kMaxStartupRestoreHoldMs, static_cast<uint64_t>(m_config.startupGraceSeconds) * 1000ULL);
			if (nowMs >= m_startupRestoreStartedMs && (nowMs - m_startupRestoreStartedMs) < holdLimitMs) {
				uint64_t retryWait = RetryDelayMs();
				if (retryWait > r) {
					r = retryWait;
				}
			}
		}
		return r;
	}
	uint32_t RetryDelayMs() const {
		return std::max<uint32_t>(m_config.debounceMs, kMinRetryDelayMs);
	}
	PersistenceConfig m_config{};
	PersistenceStats m_stats{};
	uint64_t m_attachedAtMs = 0;
	uint64_t m_lastPersistMs = 0;
	uint64_t m_startupRestoreStartedMs = 0;
	int32_t m_activeStartupRestores = 0;
	bool m_isColdStart = false;
	bool m_hasPersisted = false;
	bool m_dirty = false;
	bool m_sessionPersistenceEnabled = true;
	bool m_shuttingDown = false;
	bool m_inPersist = false;
};
}
