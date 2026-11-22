// 2026-11-23 Dmitrii Fediuk https://github.com/dmitrii-fediuk
#pragma once
#include <cstdio>
#include <cstdlib>
namespace df::wt::test {
class Assertions {
public:
	void AssertTrue(bool cond, const char* expr, int line) {
		if (cond) {
			++m_passed;
		}
		else {
			std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
			std::exit(1);
		}
	}
	int PassedCount() const {
		return m_passed;
	}
private:
	int m_passed = 0;
};
}
#define DF_CHECK(assertions, expr) (assertions).AssertTrue(static_cast<bool>(expr), #expr, __LINE__)
