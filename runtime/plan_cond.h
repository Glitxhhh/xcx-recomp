// The conditions of the test plan's until, press and skipif lines (docs/testing.md, "Test plans"): what a condition's
// text says, and whether it holds now. The plan itself is in ui/menu.cpp, the log: term in plan_log.h. Test-hook code:
// called for a plan's lines only, from the plan's thread.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

int plan_count_ok(const char *w);       // a frame count in a plan line: digits only, 1 to 10000000
int plan_cond_ok(const char *cond);     // the text is a condition, its /<n> too (the plan's parse)
int plan_cond_now(const char *cond);    // it holds now; a value that cannot be read does not. The /<n> is the caller's

#ifdef __cplusplus
}
#endif
