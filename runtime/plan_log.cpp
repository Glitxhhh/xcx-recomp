// The test plan's log-line condition (plan_log.h): the regexes a waiting `until` / `press` line watches for, and the
// lines of the log they are matched against.
#include "plan_log.h"

#include <atomic>
#include <string.h>
#include <mutex>
#include <regex>
#include <string>
#include <vector>

namespace {

enum { REGEX_MAX = 100, LINE_MAX_BYTES = 4096 };

struct Watch {
    std::string text;   // the regex as the plan wrote it, what plan_log_hit is asked by
    std::regex re;
    bool hit;
};

std::mutex g_mu;                   // the watches and the line being gathered: the plan's thread arms and asks, any
                                   // thread that logs feeds; held only for the regex work, which never logs
std::vector<Watch> g_watch;        // armed watches (g_mu)
std::string g_line;                // the line being written, up to its newline (g_mu)
std::atomic<int> g_armed;          // g_watch is not empty: the one thing a log write reads when nothing is armed

bool compile(const std::string &text, std::regex *out) {
    if (text.empty() || text.size() > REGEX_MAX) return false;
    try {
        *out = std::regex(text, std::regex::ECMAScript | std::regex::nosubs);
        return true;
    } catch (const std::regex_error &) {
        return false;
    }
}

// The terms of a condition that are log terms, each as its regex. The condition is read as plan_cond_now reads it: a
// trailing /<n> is cut at the last '/' (a regex cannot hold one: \x2f), the rest is split at '|' (\x7c).
std::vector<std::string> log_terms(const char *cond) {
    std::string c = cond;
    size_t slash = c.rfind('/');
    if (slash != std::string::npos) c.erase(slash);
    std::vector<std::string> out;
    for (size_t at = 0; at <= c.size();) {
        size_t bar = c.find('|', at);
        if (bar == std::string::npos) bar = c.size();
        std::string term = c.substr(at, bar - at);
        if (!term.compare(0, 4, "log:")) out.push_back(term.substr(4));
        at = bar + 1;
    }
    return out;
}

}  // namespace

extern "C" int plan_log_term_check(const char *term) {
    if (strncmp(term, "log:", 4)) return 0;
    std::regex re;
    return compile(term + 4, &re);
}

extern "C" int plan_log_terms(const char *cond) { return (int)log_terms(cond).size(); }

extern "C" void plan_log_arm(const char *cond) {
    std::vector<Watch> w;
    for (const std::string &t : log_terms(cond)) {
        Watch one{t, std::regex(), false};
        if (w.size() < PLAN_LOG_TERMS && compile(t, &one.re)) w.push_back(std::move(one));
    }
    std::lock_guard<std::mutex> lk(g_mu);
    g_watch = std::move(w);
    g_line.clear();   // half a line from before the wait is not one written after it began
    g_armed.store(!g_watch.empty(), std::memory_order_release);
}

extern "C" int plan_log_hit(const char *regex) {
    if (!g_armed.load(std::memory_order_acquire)) return 0;
    std::lock_guard<std::mutex> lk(g_mu);
    for (const Watch &w : g_watch)
        if (w.text == regex) return w.hit;
    return 0;
}

extern "C" void plan_log_disarm(void) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_watch.clear();
    g_line.clear();
    g_armed.store(0, std::memory_order_release);
}

extern "C" void test_plan_log_feed(const char *p, size_t n) {
    if (!g_armed.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lk(g_mu);
    for (size_t i = 0; i < n; i++) {
        if (p[i] != '\n') {
            if (g_line.size() < LINE_MAX_BYTES) g_line.push_back(p[i]);   // a longer line is matched by its start
            continue;
        }
        for (Watch &w : g_watch) {
            if (w.hit) continue;
            try {
                w.hit = std::regex_search(g_line, w.re);
            } catch (const std::regex_error &) {   // the matcher gave up (too complex): this line does not count
            }
        }
        g_line.clear();
    }
}
