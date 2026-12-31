// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#define WT_MOD_UNIT_TEST
// 2026-12-31 https://github.com/df-windows/windhawk/issues/1
#include "feature/layout_persistence/persistence_scheduler.hpp"
#include "support/assertions.hpp"
#include <cstdio>
namespace {
using namespace df::wt::feature::layout_persistence;
void TestConfigNormalization(df::wt::test::Assertions& a) {
	PersistenceConfig defCfg = NormalizeConfig(1800, 2000, 15, true);
	DF_CHECK(a, kDefaultPeriodicIntervalSeconds == defCfg.periodicIntervalSeconds);
	DF_CHECK(a, 1800 == defCfg.periodicIntervalSeconds);
	DF_CHECK(a, 2000 == defCfg.debounceMs);
	DF_CHECK(a, 15 == defCfg.startupGraceSeconds);
	DF_CHECK(a, defCfg.flushToDisk);
	PersistenceConfig lowClamped = NormalizeConfig(1, 50, -5, false);
	DF_CHECK(a, kMinPeriodicIntervalSeconds == lowClamped.periodicIntervalSeconds);
	DF_CHECK(a, kMinDebounceMs == lowClamped.debounceMs);
	DF_CHECK(a, 0 == lowClamped.startupGraceSeconds);
	DF_CHECK(a, !lowClamped.flushToDisk);
	PersistenceConfig highClamped = NormalizeConfig(999999, 999999, 500, true);
	DF_CHECK(a, kMaxPeriodicIntervalSeconds == highClamped.periodicIntervalSeconds);
	DF_CHECK(a, 86400 == highClamped.periodicIntervalSeconds);
	DF_CHECK(a, kMaxDebounceMs == highClamped.debounceMs);
	DF_CHECK(a, kMaxStartupGraceSeconds == highClamped.startupGraceSeconds);
	PersistenceConfig disabled = NormalizeConfig(0, 0, 0, false);
	DF_CHECK(a, 0 == disabled.periodicIntervalSeconds);
	DF_CHECK(a, 0 == disabled.debounceMs);
	DF_CHECK(a, 0 == disabled.startupGraceSeconds);
}
void TestColdStartGraceAndStartupRestore(df::wt::test::Assertions& a) {
	PersistenceScheduler s;
	s.Configure(NormalizeConfig(1800, 2000, 15, true));
	s.MarkAttached(1000, true);
	DF_CHECK(a, 1800000 == s.PeriodicTimerIntervalMs());
	uint32_t delayDuringGrace = s.OnLayoutChanged(3000);
	DF_CHECK(a, 13250 == delayDuringGrace);
	PersistDecision d1 = s.EvaluatePersist(false, 5000, 3, false);
	DF_CHECK(a, !d1.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kStartupGrace == d1.skipReason);
	DF_CHECK(a, d1.shouldScheduleRetry);
	DF_CHECK(a, 11250 == d1.retryDelayMs);
	s.BeginStartupRestore(12000);
	PersistDecision d2 = s.EvaluatePersist(false, 17000, 3, false);
	DF_CHECK(a, !d2.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kStartupGrace == d2.skipReason);
	DF_CHECK(a, d2.shouldScheduleRetry);
	DF_CHECK(a, 2000 == d2.retryDelayMs);
	DF_CHECK(a, s.EndStartupRestore());
	PersistDecision d3 = s.EvaluatePersist(false, 19000, 3, false);
	DF_CHECK(a, d3.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kNone == d3.skipReason);
	s.EnterPersist();
	PersistDecision reentrant = s.EvaluatePersist(false, 19010, 3, false);
	DF_CHECK(a, !reentrant.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kReentrancy == reentrant.skipReason);
	DF_CHECK(a, reentrant.shouldScheduleRetry);
	s.LeavePersist(19020, true);
	DF_CHECK(a, 1 == s.Stats().persistCount);
	PersistDecision tooSoonPeriodic = s.EvaluatePersist(true, 21000, 3, false);
	DF_CHECK(a, !tooSoonPeriodic.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kTooSoon == tooSoonPeriodic.skipReason);
	DF_CHECK(a, !tooSoonPeriodic.shouldScheduleRetry);
	PersistDecision readyPeriodic = s.EvaluatePersist(true, 1819020, 3, false);
	DF_CHECK(a, readyPeriodic.shouldPersist);
	s.EnterPersist();
	s.LeavePersist(1819025, true);
	DF_CHECK(a, 2 == s.Stats().persistCount);
}
void TestHotInjectInteractionAndShutdownGuards(df::wt::test::Assertions& a) {
	PersistenceScheduler s;
	s.Configure(NormalizeConfig(1800, 2000, 15, true));
	s.MarkAttached(100000, false);
	uint32_t delay = s.OnLayoutChanged(100100);
	DF_CHECK(a, 2000 == delay);
	PersistDecision noWin = s.EvaluatePersist(false, 102100, 0, false);
	DF_CHECK(a, !noWin.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kNoWindows == noWin.skipReason);
	DF_CHECK(a, !noWin.shouldScheduleRetry);
	PersistDecision dragging = s.EvaluatePersist(false, 102100, 2, true);
	DF_CHECK(a, !dragging.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kInteractionActive == dragging.skipReason);
	DF_CHECK(a, dragging.shouldScheduleRetry);
	DF_CHECK(a, 2000 == dragging.retryDelayMs);
	PersistDecision ok = s.EvaluatePersist(false, 104100, 2, false);
	DF_CHECK(a, ok.shouldPersist);
	s.EnterPersist();
	s.LeavePersist(104110, true);
	uint32_t dirtyEventDelay = s.OnLayoutChanged(105000);
	DF_CHECK(a, 2000 == dirtyEventDelay);
	PersistDecision dirtyPeriodic = s.EvaluatePersist(true, 105500, 2, false);
	DF_CHECK(a, dirtyPeriodic.shouldPersist);
	s.EnterPersist();
	s.LeavePersist(105510, true);
	s.SetSessionPersistenceEnabled(false);
	DF_CHECK(a, 0 == s.PeriodicTimerIntervalMs());
	DF_CHECK(a, 0 == s.OnLayoutChanged(106000));
	PersistDecision disabled = s.EvaluatePersist(true, 140000, 2, false);
	DF_CHECK(a, !disabled.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kDisabled == disabled.skipReason);
	s.SetSessionPersistenceEnabled(true);
	DF_CHECK(a, 1800000 == s.PeriodicTimerIntervalMs());
	s.MarkShuttingDown();
	DF_CHECK(a, s.IsShuttingDown());
	DF_CHECK(a, 0 == s.PeriodicTimerIntervalMs());
	DF_CHECK(a, 0 == s.OnLayoutChanged(141000));
	PersistDecision shut = s.EvaluatePersist(false, 142000, 2, false);
	DF_CHECK(a, !shut.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kDisabled == shut.skipReason);
}
void TestEventOnlyWithoutPeriodicTimer(df::wt::test::Assertions& a) {
	PersistenceScheduler s;
	s.Configure(NormalizeConfig(0, 2000, 15, true));
	s.MarkAttached(50000, false);
	DF_CHECK(a, 0 == s.PeriodicTimerIntervalMs());
	DF_CHECK(a, 2000 == s.OnLayoutChanged(50100));
	PersistDecision ev = s.EvaluatePersist(false, 52100, 4, false);
	DF_CHECK(a, ev.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kNone == ev.skipReason);
}
void TestStuckStartupRestoreSafetyCap(df::wt::test::Assertions& a) {
	PersistenceScheduler s;
	s.Configure(NormalizeConfig(1800, 2000, 10, true));
	s.MarkAttached(1000, true);
	s.BeginStartupRestore(2000);
	PersistDecision held = s.EvaluatePersist(true, 30000, 3, false);
	DF_CHECK(a, !held.shouldPersist);
	DF_CHECK(a, PersistSkipReason::kStartupGrace == held.skipReason);
	PersistDecision released = s.EvaluatePersist(true, 63000, 3, false);
	DF_CHECK(a, released.shouldPersist);
}
}
int main() {
	df::wt::test::Assertions a;
	TestConfigNormalization(a);
	TestColdStartGraceAndStartupRestore(a);
	TestHotInjectInteractionAndShutdownGuards(a);
	TestEventOnlyWithoutPeriodicTimer(a);
	TestStuckStartupRestoreSafetyCap(a);
	std::printf("LAYOUT_PERSISTENCE_TESTS_PASSED=%d\n", a.PassedCount());
	return 0;
}
