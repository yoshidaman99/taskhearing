// Meeting summary pieces that need no model: splitting a meeting into parts, and the focus
// instructions (who and what matters, your rewrites) Laya reads with every summary.

#include <windows.h>

#include <cstdio>
#include <string>

#include "focus/summary.h"

using namespace th::focus;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond, ...)                                                  \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) {                                                    \
            ++g_failures;                                                 \
            std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                                     \
            std::printf("\n");                                            \
        }                                                                 \
    } while (0)

int main() {
    SetConsoleOutputCP(CP_UTF8);

    std::printf("parts\n");
    std::vector<SaidLine> lines;
    for (int i = 0; i < 300; ++i) lines.push_back({i % 2 ? "me" : "them", "Line number " + std::to_string(i) + " of the meeting."});
    const auto parts = meeting_parts(lines, 2000);
    CHECK(parts.size() > 3, "%zu parts", parts.size());
    bool fits = true, ordered = true;
    for (const auto& p : parts) fits = fits && p.size() <= 2000;
    CHECK(fits, "every part fits");
    CHECK(parts.front().rfind("Them: Line number 0 ", 0) == 0, "starts at the start");
    CHECK(parts.back().find("Line number 299 ") != std::string::npos, "ends at the end");
    // In order: each part starts after the previous one's last line.
    auto first_no = [](const std::string& p) { return std::stoi(p.substr(p.find("number ") + 7)); };
    for (std::size_t i = 1; i < parts.size(); ++i) ordered = ordered && first_no(parts[i - 1]) < first_no(parts[i]);
    CHECK(ordered, "in order");
    CHECK(meeting_parts({}).empty(), "nothing said, no parts");
    CHECK(meeting_parts({{"me", ""}}).empty(), "empty lines skipped");

    std::printf("guide\n");
    SummaryGuide g;
    CHECK(g.empty() && guide_text(g, true).empty(), "no guide, no extra instructions");
    g.people = "Sam (my manager)";
    g.focus = "deadlines";
    g.attendees = "Sam, Priya";
    g.examples = {{"Laya long version", "Short version"}, {"older", "older mine"}, {"oldest", "oldest mine"}};
    const std::string t = guide_text(g, true);
    CHECK(t.find("Sam (my manager)") != std::string::npos, "people");
    CHECK(t.find("deadlines") != std::string::npos && t.find("never leave them out") != std::string::npos, "focus first");
    CHECK(t.find("Sam, Priya") != std::string::npos, "attendees");
    CHECK(t.find("Short version") != std::string::npos && t.find("older mine") != std::string::npos, "two newest rewrites");
    CHECK(t.find("oldest mine") == std::string::npos, "only two rewrites");
    CHECK(guide_text(g, false).find("Short version") == std::string::npos, "parts get no examples");
    g.people = std::string(1000, 'x');
    CHECK(guide_text(g, false).size() < 1000, "long text is clipped");

    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
