// runtime/plan_log.cpp on made-up log lines: what a test plan's `log:<regex>` condition sees. No game, no window.
// Built and run by tests/plan_log_test.py.
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "plan_log.h"

static int g_fail;

#define CHECK(c)                                                          \
    do {                                                                  \
        if (!(c)) {                                                       \
            printf("FAIL line %d: %s\n", __LINE__, #c);                   \
            g_fail++;                                                     \
        }                                                                 \
    } while (0)

static void feed(const char *s) { test_plan_log_feed(s, strlen(s)); }

int main(void) {
    // nothing armed: no line is kept, nothing holds
    feed("[host] foo\n");
    CHECK(!plan_log_hit("foo"));

    // a line from before the wait cannot satisfy it; one written after does, and keeps holding until the wait ends
    feed("[host] foo happened\n");
    plan_log_arm("log:foo");
    CHECK(!plan_log_hit("foo"));
    feed("[host] something else\n");
    CHECK(!plan_log_hit("foo"));
    feed("[host] foo again\n");
    CHECK(plan_log_hit("foo"));
    feed("[host] unrelated\n");
    CHECK(plan_log_hit("foo"));
    CHECK(!plan_log_hit("bar"));   // a regex that was not armed never holds
    plan_log_disarm();
    CHECK(!plan_log_hit("foo"));
    feed("[host] foo\n");
    CHECK(!plan_log_hit("foo"));

    // a new wait starts clean, with the same text again
    plan_log_arm("log:foo");
    CHECK(!plan_log_hit("foo"));
    plan_log_disarm();

    // a line counts once it is complete: pieces of one line (rt_logf) and several lines in one write
    plan_log_arm("log:^\\[host\\] coop:\\sleft$");
    feed("[host] coop:");
    feed(" left");
    CHECK(!plan_log_hit("^\\[host\\] coop:\\sleft$"));
    feed("\n");
    CHECK(plan_log_hit("^\\[host\\] coop:\\sleft$"));   // whole line, prefix included, newline not
    plan_log_arm("log:two");
    feed("[host] one\n[host] two\n[host] thr");
    CHECK(plan_log_hit("two"));
    feed("[host] thr");
    plan_log_arm("log:three");
    feed("ee\n");
    CHECK(!plan_log_hit("three"));   // half of it was written before the wait began: not a line written after it
    feed("[host] three\n");
    CHECK(plan_log_hit("three"));
    plan_log_disarm();

    // several terms: each is its own regex, the trailing /<n> is no part of one, other kinds of term are not log terms
    plan_log_arm("log:alpha|event==0|log:beta\\x7cgamma/45");
    CHECK(plan_log_terms("log:alpha|event==0|log:beta\\x7cgamma/45") == 2);
    feed("[host] gamma\n");
    CHECK(!plan_log_hit("beta\\x7cgamma"));   // \x7c is a literal '|' inside the regex, not an alternation
    feed("[host] beta|gamma\n");
    CHECK(!plan_log_hit("alpha"));
    CHECK(plan_log_hit("beta\\x7cgamma"));
    feed("[host] alpha\n");
    CHECK(plan_log_hit("alpha"));
    plan_log_disarm();
    plan_log_arm("log:a\\x2fb/10");
    feed("[host] a/b\n");
    CHECK(plan_log_hit("a\\x2fb"));
    plan_log_disarm();

    // matching is a search (anywhere in the line) and is case sensitive
    plan_log_arm("log:Leave");
    feed("[host] the host pressed leave\n");
    CHECK(!plan_log_hit("Leave"));
    feed("[host] the host pressed Leave now\n");
    CHECK(plan_log_hit("Leave"));
    plan_log_disarm();

    // a line over the cap is matched by its start, and the next line is not lost
    std::string big = "start" + std::string(10000, 'x') + "\n";
    plan_log_arm("log:^start");
    test_plan_log_feed(big.data(), big.size());
    CHECK(plan_log_hit("^start"));
    plan_log_disarm();
    plan_log_arm("log:after");
    test_plan_log_feed(big.data(), big.size());
    CHECK(!plan_log_hit("after"));
    feed("[host] after\n");
    CHECK(plan_log_hit("after"));
    plan_log_disarm();

    // what the plan's parse accepts
    CHECK(plan_log_term_check("log:foo"));
    CHECK(plan_log_term_check("log:^\\[host\\]\\s+card\\s.*left$"));
    CHECK(!plan_log_term_check("log:"));                 // nothing to look for
    CHECK(!plan_log_term_check("log:(unclosed"));        // not a regex
    CHECK(!plan_log_term_check("log:[a-"));
    CHECK(!plan_log_term_check("flag:2:5==1"));          // not a log term
    CHECK(!plan_log_term_check("event==0"));
    CHECK(!plan_log_term_check("foo"));
    CHECK(plan_log_term_check(("log:" + std::string(100, 'a')).c_str()));
    CHECK(!plan_log_term_check(("log:" + std::string(101, 'a')).c_str()));
    CHECK(plan_log_terms("flag:2:5==1|event>=2") == 0);
    CHECK(plan_log_terms("log:a|log:b|log:c/5") == 3);

    // a regex that does not compile is left out of the watch, never a crash
    plan_log_arm("log:(bad|log:good");
    feed("[host] good\n");
    CHECK(plan_log_hit("good"));
    plan_log_disarm();

    // lines from several threads while the plan's thread asks: nothing lost, nothing torn
    plan_log_arm("log:^\\[host\\] t([0-3]) line 1999$");
    std::vector<std::thread> th;
    for (int t = 0; t < 4; t++)
        th.emplace_back([t] {
            for (int i = 0; i < 2000; i++) {
                char buf[64];
                int n = snprintf(buf, sizeof buf, "[host] t%d line %d\n", t, i);
                test_plan_log_feed(buf, (size_t)n);
            }
        });
    for (int i = 0; i < 1000; i++) (void)plan_log_hit("^\\[host\\] t([0-3]) line 1999$");
    for (auto &x : th) x.join();
    CHECK(plan_log_hit("^\\[host\\] t([0-3]) line 1999$"));
    plan_log_disarm();

    printf(g_fail ? "plan_log_check: %d failed\n" : "plan_log_check: all passed\n", g_fail);
    return g_fail != 0;
}
