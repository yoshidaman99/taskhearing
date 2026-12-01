// Tasks/calendar/alarm tests that need no GPU: due-date phrases, repeating events, the
// Inbox -> task -> calendar -> alarm flow, snooze, persistent alarms, .ics round trips, JSON.

#include <windows.h>

#include <cstdio>
#include <string>

#include <map>

#include "gcal/gcal.h"
#include "tasks/dates.h"
#include "tasks/json.h"
#include "tasks/planner.h"
#include "tasks/recurrence.h"

using namespace th::tasks;
using namespace std::chrono;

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

static LocalTime at(const char* s) { return *parse_local(s); }
static const LocalTime kNow = at("2026-11-26 14:00");  // a Thursday afternoon

static void test_dates() {
    std::printf("dates: spoken phrases -> date and time\n");
    // The Phase 0 reference cases from bakeoff/dates.py (dates only).
    const char* cases[][2] = {{"by Friday", "2026-11-27"},           {"tomorrow morning", "2026-11-27 09:00"},
                              {"on the fifth", "2026-12-05"},        {"Thursday", "2026-12-03"},
                              {"Monday at ten thirty", "2026-11-30 10:30"}, {"end of the month", "2026-11-30"},
                              {"before Wednesday", "2026-12-02"},    {"by next Tuesday", "2026-12-01"},
                              {"the twenty-third", "2026-12-23"},    {"Dec 5th", "2026-12-05"},
                              {"in two weeks", "2026-12-10"},        {"that Friday afternoon", "2026-11-27 14:00"},
                              {"tomorrow at nine", "2026-11-27 09:00"}, {"Friday at 3:30 pm", "2026-11-27 15:30"},
                              {"at 3", "2026-11-26 15:00"},          {"at 9am", "2026-11-27 09:00"},
                              {"tonight", "2026-11-26 20:00"},       {"end of day", "2026-11-26 17:00"},
                              {"in two hours", "2026-11-26 16:00"},  {"in 30 minutes", "2026-11-26 14:30"},
                              {"noon tomorrow", "2026-11-27 12:00"}, {"next week Monday", "2026-12-07"},
                              {"day after tomorrow", "2026-11-28"},  {"march 3", "2027-03-03"}};
    for (const auto& c : cases) {
        const auto got = resolve_due(c[0], kNow);
        CHECK(got && format_local(*got) == c[1], "'%s' -> %s (want %s)", c[0], got ? format_local(*got).c_str() : "none", c[1]);
    }
    // 24-hour times with a colon (the app shows 24-hour times, so people type them back).
    const char* clock24[][2] = {{"tomorrow 14:00", "2026-11-27 14:00"}, {"friday 9:15", "2026-11-27 09:15"},
                                {"14:30", "2026-11-26 14:30"}, {"13:00", "2026-11-27 13:00"},
                                {"Friday at 3:30 pm", "2026-11-27 15:30"}, {"tomorrow 0:05", "2026-11-27 00:05"}};
    for (const auto& c : clock24) {
        const auto got = resolve_due(c[0], kNow);
        CHECK(got && format_local(*got) == c[1], "'%s' -> %s (want %s)", c[0], got ? format_local(*got).c_str() : "none", c[1]);
    }
    CHECK(!resolve_due("next week", kNow), "vague phrase should give nothing");
    // Typed into a date field: numbers it can't use make it unreadable (not an all-day date).
    CHECK(!resolve_typed("tomorrow 10amn", kNow), "'tomorrow 10amn' is unreadable");
    CHECK(!resolve_typed("friday 99", kNow), "'friday 99' is unreadable");
    for (const char* ok : {"tomorrow 14:00", "march 3", "Dec 5th", "tomorrow", "at 9am", "in 30 minutes"})
        CHECK(resolve_typed(ok, kNow) && format_local(*resolve_typed(ok, kNow)) == format_local(*resolve_due(ok, kNow)), "typed '%s' reads as spoken", ok);
    CHECK(!resolve_due("", kNow), "empty");
    CHECK(friendly(at("2026-11-27 09:00"), kNow) == "tomorrow 09:00", "%s", friendly(at("2026-11-27 09:00"), kNow).c_str());
    CHECK(format_local(add_minutes(at("2026-11-30 23:50"), 20)) == "2026-12-01 00:10", "day rollover");
    CHECK(format_local(snooze_target("5", kNow)) == "2026-11-26 14:05", "snooze 5");
    CHECK(format_local(snooze_target("60", kNow)) == "2026-11-26 15:00", "snooze 60");
    CHECK(format_local(snooze_target("tonight", kNow)) == "2026-11-26 20:00", "snooze tonight");
    CHECK(format_local(snooze_target("tonight", at("2026-11-26 21:30"))) == "2026-11-26 22:30", "tonight when late");
    CHECK(format_local(snooze_target("tomorrow", kNow)) == "2026-11-27 09:00", "snooze tomorrow");
    CHECK(format_local(snooze_target("junk", kNow)) == "2026-11-26 14:15", "unknown = 15 min");
}

static void test_recurrence() {
    std::printf("recurrence: weekly, monthly, count, until\n");
    auto w = expand_rrule(at("2026-11-23 10:00"), "FREQ=WEEKLY;BYDAY=MO,WE", year{2026} / 11 / 23, year{2026} / 12 / 6);
    CHECK(w.size() == 4 && format_local(w[1]) == "2026-11-25 10:00" && format_local(w[3]) == "2026-12-02 10:00", "weekly %zu", w.size());
    auto c = expand_rrule(at("2026-11-26"), "FREQ=DAILY;COUNT=3", year{2026} / 11 / 1, year{2026} / 12 / 31);
    CHECK(c.size() == 3, "count %zu", c.size());
    auto m = expand_rrule(at("2026-01-31"), "FREQ=MONTHLY", year{2026} / 1 / 1, year{2026} / 4 / 30);
    CHECK(m.size() == 2, "the 31st only in months that have one: %zu", m.size());
    auto u = expand_rrule(at("2026-11-26 08:00"), "FREQ=DAILY;UNTIL=20261128T235959Z", year{2026} / 11 / 1, year{2026} / 12 / 31);
    CHECK(u.size() == 3, "until %zu", u.size());
    CHECK(describe_rrule("FREQ=WEEKLY;BYDAY=MO,WE") == "every week on Mon, Wed", "%s", describe_rrule("FREQ=WEEKLY;BYDAY=MO,WE").c_str());
    CHECK(!rrule_supported("FREQ=MONTHLY;BYSETPOS=-1;BYDAY=FR"), "unsupported rule detected");
}

static void test_flow() {
    std::printf("planner: suggestion -> accept -> task + calendar event + reminders -> alarms\n");
    Planner p;
    std::string err;
    CHECK(p.open(":memory:", err), "%s", err.c_str());
    LocalTime clock = kNow;
    p.set_clock([&] { return clock; });

    Suggestion s;
    s.session = "meeting-1";
    s.title = "Send the contract to legal";
    s.when_text = "tomorrow at nine";
    s.due = format_local(*resolve_due(s.when_text, kNow));
    s.quote = "Remind me to send the contract to legal tomorrow at nine.";
    const auto sid = p.add_suggestion(s);
    CHECK(sid > 0 && p.suggestions().size() == 1, "inbox");
    CHECK(p.tasks().empty(), "nothing on the list before you accept");
    CHECK(p.is_known("send contract to legal", "meeting-1"), "repeat detection");
    CHECK(p.is_known("send contract to legal", "meeting-2"), "still in the inbox from another meeting");
    CHECK(!p.is_known("book the venue", "meeting-1"), "different task");

    const auto tid = p.accept(sid);
    CHECK(tid > 0 && p.suggestions().empty(), "accepted");
    const auto t = p.task(tid);
    CHECK(t && t->due == "2026-11-27 09:00" && t->event_id > 0, "task with due + event");
    const auto occ = p.occurrences(year{2026} / 11 / 27, year{2026} / 11 / 27);
    CHECK(occ.size() == 1 && occ[0].event.title == "Send the contract to legal", "on the calendar (%zu)", occ.size());
    CHECK(p.reminders(t->event_id).size() == 3, "1 day, 1 hour, 10 min reminders");

    // Alarms: nothing now; 1-day reminder at 09:00 today already passed before the reminder was
    // created (at 14:00), so it must NOT fire; the 1-hour one fires at 08:00 tomorrow.
    CHECK(p.due_alarms(kNow).empty(), "no stale alarm at creation");
    auto a = p.due_alarms(at("2026-11-27 08:00"));
    CHECK(a.size() == 1 && a[0].offset_min == 60 && a[0].task_id == tid, "1-hour alarm (%zu)", a.size());
    CHECK(p.due_alarms(at("2026-11-27 08:01")).empty(), "fires once");
    // Snooze 5 minutes.
    CHECK(p.snooze(a[0].reminder_id, at("2026-11-27 08:06")), "snooze");
    CHECK(p.due_alarms(at("2026-11-27 08:05")).empty(), "still snoozed");
    a = p.due_alarms(at("2026-11-27 08:06"));
    CHECK(a.size() == 1 && a[0].repeat, "snooze ran out");
    a = p.due_alarms(at("2026-11-27 08:50"));
    CHECK(a.size() == 1 && a[0].offset_min == 10, "10-minute alarm");

    // Finishing the task stops its alarms.
    CHECK(p.set_done(tid, true), "done");
    CHECK(p.reminders(t->event_id).empty() && p.tasks().empty() && p.tasks(true).size() == 1, "done task quiet");

    // Persistent alarm: re-alerts every 2 minutes until acknowledged.
    Event e;
    e.title = "Take meds";
    e.start = "2026-11-26 15:00";
    const auto eid = p.add_event(e, {0});
    p.set_reminders(eid, {0}, true);
    a = p.due_alarms(at("2026-11-26 15:00"));
    CHECK(a.size() == 1 && !a[0].repeat, "first alert");
    CHECK(p.due_alarms(at("2026-11-26 15:01")).empty(), "not yet");
    a = p.due_alarms(at("2026-11-26 15:02"));
    CHECK(a.size() == 1 && a[0].repeat, "re-alert");
    p.acknowledge(a[0].reminder_id);
    CHECK(p.due_alarms(at("2026-11-26 15:10")).empty(), "quiet after acknowledge");

    // Moving a task's due date moves its event.
    Task t2;
    t2.title = "Call the dentist";
    t2.due = "2026-11-28";
    const auto t2id = p.add_task(t2);
    auto got = p.task(t2id);
    CHECK(got && got->event_id && p.event(got->event_id)->all_day(), "all-day event");
    got->due = "2026-11-29 10:00";
    p.update_task(*got);
    CHECK(p.event(got->event_id)->start == "2026-11-29 10:00", "event moved");

    // Rejected suggestions don't come back.
    Suggestion r;
    r.session = "meeting-1";
    r.title = "Buy snacks";
    const auto rid = p.add_suggestion(r);
    CHECK(p.reject(rid) && p.is_known("buy snacks", "meeting-1"), "rejected stays known");
}

static void test_ics() {
    std::printf("ics: export, import, round trip\n");
    Planner a, b;
    std::string err;
    a.open(":memory:", err);
    b.open(":memory:", err);
    Event e;
    e.title = "Standup, daily; with team";
    e.notes = "Line one\nLine two";
    e.start = "2026-11-30 09:30";
    e.end = "2026-11-30 09:45";
    e.rrule = "FREQ=WEEKLY;BYDAY=MO,TU,WE,TH,FR";
    a.add_event(e, {10});
    Event d;
    d.title = "Mum's birthday";
    d.start = "2026-12-12";
    a.add_event(d, default_offsets(true));
    const std::string ics = a.export_ics();
    CHECK(ics.find("SUMMARY:Standup\\, daily\\; with team") != std::string::npos, "escaping");
    CHECK(ics.find("DTSTART;VALUE=DATE:20261212") != std::string::npos && ics.find("DTEND;VALUE=DATE:20261213") != std::string::npos,
          "all-day end is exclusive");
    std::string note;
    CHECK(b.import_ics(ics, &note) == 2, "%s", note.c_str());
    CHECK(b.import_ics(ics, &note) == 0, "same UIDs not imported twice: %s", note.c_str());
    const auto occ = b.occurrences(year{2026} / 11 / 30, year{2026} / 12 / 13);
    CHECK(occ.size() == 11, "10 weekdays + birthday = %zu", occ.size());
    CHECK(!occ.empty() && occ[0].event.notes == "Line one\nLine two" && format_local(occ[0].end) == "2026-11-30 09:45", "fields");
    const auto bday = b.occurrences(year{2026} / 12 / 12, year{2026} / 12 / 12);
    CHECK(bday.size() == 1 && b.reminders(bday[0].event.id).size() == 2 && b.reminders(bday[0].event.id)[0].offset_min == 1440,
          "all-day reminders survive the round trip");

    // A typical Google export: UTC times, folded line, DURATION.
    const std::string google =
        "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:abc@google.com\r\nDTSTART:20261201T150000Z\r\nDURATION:PT1H30M\r\n"
        "SUMMARY:Dentist appointment with a very long title that goes past the seventy-five char\r\n"
        " acter limit\r\nBEGIN:VALARM\r\nTRIGGER:-P1D\r\nEND:VALARM\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
    Planner g;
    g.open(":memory:", err);
    CHECK(g.import_ics(google, &note) == 1, "%s", note.c_str());
    const auto go = g.occurrences(year{2026} / 11 / 30, year{2026} / 12 / 2);
    CHECK(go.size() == 1 && go[0].event.title.find("character limit") != std::string::npos, "unfolded title");
    CHECK(go.size() == 1 && minutes_between(go[0].start, go[0].end) == 90, "duration");
}

static void test_json() {
    std::printf("json: model output\n");
    Json j;
    const std::string text = R"({"tasks": [{"title": "Send \"deck\"", "when": null, "owner": "me", "priority": "high", "quote": "café"}]})";
    CHECK(parse_json(text, j), "parse");
    CHECK(j["tasks"].arr.size() == 1 && j["tasks"].arr[0].text("title") == "Send \"deck\"" && j["tasks"].arr[0]["when"].is_null(),
          "fields");
    CHECK(j["tasks"].arr[0].text("quote") == "caf\xC3\xA9", "unicode escape");
    CHECK(!parse_json("{\"tasks\": [", j), "truncated");
}

// A pretend Google Calendar in memory: token, events list with sync tokens, insert, patch, delete.
struct FakeGoogle {
    struct Ev {
        std::string body;
        bool cancelled = false;
        int ver = 0;
        std::string ical;
    };
    std::map<std::string, Ev> evs;
    int ver = 0, next_id = 1;
    bool offline = false;

    static std::string item(const std::string& id, const Ev& e) {
        if (e.cancelled) return "{\"id\":\"" + id + "\",\"status\":\"cancelled\"}";
        return "{\"id\":\"" + id + "\",\"status\":\"confirmed\",\"iCalUID\":\"" + e.ical + "\"," + e.body.substr(1);
    }
    std::string add(const std::string& body) {
        const std::string id = "g" + std::to_string(next_id++);
        evs[id] = {body, false, ++ver, id + "@google.com"};
        return id;
    }
    void edit(const std::string& id, const std::string& body) {
        evs[id].body = body;
        evs[id].ver = ++ver;
    }
    th::gcal::HttpResponse call(const std::string& m, const std::string& url, const std::string& body) {
        if (offline) return {};
        if (url.find("oauth2.googleapis.com/token") != std::string::npos) return {200, "{\"access_token\":\"at\",\"expires_in\":3599}"};
        const std::string base = "https://www.googleapis.com/calendar/v3/calendars/primary/events";
        if (m == "GET") {
            int since = 0;
            if (const auto p = url.find("syncToken=v"); p != std::string::npos) since = std::atoi(url.c_str() + p + 11);
            std::string items;
            for (const auto& [id, e] : evs)
                if (e.ver > since && (since > 0 || !e.cancelled)) items += (items.empty() ? "" : ",") + item(id, e);
            return {200, "{\"summary\":\"me@example.com\",\"timeZone\":\"Asia/Manila\",\"items\":[" + items + "],\"nextSyncToken\":\"v" +
                             std::to_string(ver) + "\"}"};
        }
        if (m == "POST" && url == base) {
            const std::string id = add(body);
            return {200, item(id, evs[id])};
        }
        if (url.rfind(base + "/", 0) != 0) return {200, "{}"};  // e.g. the sign-out (revoke) call
        const std::string id = url.substr(base.size() + 1);
        auto it = evs.find(id);
        if (it == evs.end() || it->second.cancelled) return {404, "{}"};
        if (m == "PATCH") {
            edit(id, body);
            return {200, item(id, it->second)};
        }
        if (m == "DELETE") {
            it->second.cancelled = true;
            it->second.ver = ++ver;
            return {204, ""};
        }
        return {400, "{}"};
    }
};

static void test_gcal() {
    std::printf("gcal: two-way Google Calendar sync against a fake Google\n");
    using th::gcal::Sync;
    CHECK(Sync::from_rfc3339(Sync::to_rfc3339_utc("2026-11-27 10:00")) == "2026-11-27 10:00", "rfc3339 round trip");
    CHECK(Sync::from_rfc3339("2026-11-27T10:00:00Z") == Sync::from_rfc3339("2026-11-27T12:00:00+02:00"), "offsets");

    Planner p;
    std::string err;
    CHECK(p.open(":memory:", err), "%s", err.c_str());
    FakeGoogle g;
    auto http = [&g](const std::string& m, const std::string& u, const std::string&, const std::string& b) { return g.call(m, u, b); };
    Sync sync(p, http);
    CHECK(sync.init(err), "%s", err.c_str());
    const auto today = now_local_time().date;
    const auto day = [today](int n) { return format_date(year_month_day{sys_days{today} + days{n}}); };
    const auto find = [&p, today](const std::string& title) -> std::optional<Event> {
        for (const auto& o : p.occurrences(year_month_day{sys_days{today} - days{90}}, year_month_day{sys_days{today} + days{90}}))
            if (o.event.title == title) return o.event;
        return std::nullopt;
    };
    const auto timed = [](const std::string& title, const std::string& from, const std::string& to) {
        return "{\"summary\":\"" + title + "\",\"start\":{\"dateTime\":\"" + Sync::to_rfc3339_utc(from) + "\"},\"end\":{\"dateTime\":\"" +
               Sync::to_rfc3339_utc(to) + "\"},\"reminders\":{\"useDefault\":true}}";
    };
    const auto allday = [](const std::string& title, const std::string& from, const std::string& to_excl) {
        return "{\"summary\":\"" + title + "\",\"start\":{\"date\":\"" + from + "\"},\"end\":{\"date\":\"" + to_excl + "\"}," +
               "\"reminders\":{\"useDefault\":false,\"overrides\":[{\"method\":\"popup\",\"minutes\":60}]}}";
    };

    CHECK(!sync.run().ok, "not connected yet");
    sync.set("client_id", "id");
    sync.set("client_secret", "secret");
    sync.set("refresh_token", "rt");

    const std::string a = g.add(timed("Dentist", day(2) + " 10:00", day(2) + " 11:00"));
    g.add(allday("Old trip", day(-60), day(-59)));
    const std::string c = g.add(allday("Conference", day(5), day(8)));
    g.add("{\"summary\":\"Moved standup\",\"recurringEventId\":\"x\",\"start\":{\"dateTime\":\"" + Sync::to_rfc3339_utc(day(1) + " 09:00") + "\"}}");
    Event mine;
    mine.title = "Pay rent";
    mine.start = day(3) + " 09:00";
    const auto mine_id = p.add_event(mine, default_offsets(false));

    auto r = sync.run();
    CHECK(r.ok, "%s", r.error.c_str());
    CHECK(r.pulled_added == 2 && r.pushed_added == 1 && r.skipped == 1, "first sync: +%d here, +%d there, %d skipped", r.pulled_added,
          r.pushed_added, r.skipped);
    const auto dentist = find("Dentist");
    CHECK(dentist && dentist->start == day(2) + " 10:00" && dentist->end == day(2) + " 11:00", "timed event times");
    const auto conf = find("Conference");
    CHECK(conf && conf->start == day(5) && conf->end == day(7), "all-day end is the last day here (exclusive there)");
    CHECK(conf && p.reminders(conf->id).size() == 1 && p.reminders(conf->id)[0].offset_min == 60 + 9 * 60, "popup reminder kept");
    CHECK(!find("Old trip"), "events that ended over 30 days ago are left out");
    CHECK(sync.get("time_zone") == "Asia/Manila" && sync.get("account") == "me@example.com", "calendar info");
    CHECK(g.evs.size() == 5, "Pay rent is on Google (%zu)", g.evs.size());

    r = sync.run();
    CHECK(r.ok && r.summary() == "Google Calendar: up to date", "second sync changes nothing: %s", r.summary().c_str());

    Event d = *dentist;
    d.title = "Dentist (Dr. Cruz)";
    p.update_event(d);
    r = sync.run();
    CHECK(r.pushed_updated == 1 && g.evs[a].body.find("Dr. Cruz") != std::string::npos, "local edit pushed");

    g.edit(c, allday("Conference (Day 1-3)", day(5), day(8)));
    r = sync.run();
    CHECK(r.pulled_updated == 1 && find("Conference (Day 1-3)"), "Google edit pulled");

    Event cf = *find("Conference (Day 1-3)");
    cf.title = "Conference (mine)";
    p.update_event(cf);
    g.edit(c, allday("Conference (theirs)", day(5), day(8)));
    r = sync.run();
    CHECK(find("Conference (mine)") && g.evs[c].body.find("(mine)") != std::string::npos, "conflict: the change made here wins");

    g.evs[a].cancelled = true;
    g.evs[a].ver = ++g.ver;
    p.delete_event(mine_id);
    r = sync.run();
    CHECK(r.ok && r.pulled_deleted == 1 && r.pushed_deleted == 1 && !find("Dentist (Dr. Cruz)"), "deletes both ways: %s", r.summary().c_str());

    r = sync.run();
    CHECK(r.ok && r.summary() == "Google Calendar: up to date", "settled: %s", r.summary().c_str());

    g.offline = true;
    Sync fresh(p, http);  // no cached access token
    r = fresh.run();
    CHECK(!r.ok && r.error.find("reach Google") != std::string::npos, "offline error: %s", r.error.c_str());
    g.offline = false;
    fresh.disconnect();
    CHECK(!fresh.connected() && find("Conference (mine)"), "disconnect keeps the events here");
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetEnvironmentVariableW(L"TH_KEY_REGISTRY", L"off");  // test keys stay out of the registry
    test_dates();
    test_recurrence();
    test_flow();
    test_ics();
    test_json();
    test_gcal();
    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
