#pragma once
// Tasks, calendar and alarms (PLAN.md 5.1-5.2), in the same database file as Laya's lines.
//
//   suggestions  tasks the AI found in a conversation. They wait in the Task Inbox until YOU
//                accept, edit or reject them; nothing reaches your list or calendar before that.
//   tasks        your list. A locked task is never changed by the AI.
//   events       calendar entries (one-off or repeating, RRULE subset), linked to a task if any
//   reminders    per event: fire `offset_min` before each occurrence; snooze; optional "keep
//                reminding until I acknowledge"
//
// Times are local wall-clock strings "YYYY-MM-DD HH:MM" (or "YYYY-MM-DD" for all-day), which
// sort correctly as text. Thread safe (SQLite serialized mode).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "tasks/dates.h"

struct sqlite3;

namespace th::tasks {

struct Suggestion {
    std::int64_t id = 0;
    std::string created, session;
    std::int64_t line_from = 0, line_to = 0;  // the sentences it came from (Laya's lines table)
    std::string title;
    std::string owner = "me";      // me | other
    std::string when_text;         // the words that were said ("by Friday")
    std::string due;               // resolved local time, "" if none
    std::string priority = "normal";  // low | normal | high
    std::string quote;             // the sentence, for context in the Inbox
    std::string status = "pending";   // pending | accepted | rejected
    std::int64_t task_id = 0;
};

struct Task {
    std::int64_t id = 0;
    std::string created, title, notes;
    std::string due;                   // local time or date, "" if none
    std::string priority = "normal";
    std::string status = "open";       // open | done
    bool locked = false;               // "don't let the AI change this"
    std::string session;               // where it was said (empty if typed)
    std::int64_t line_id = 0, suggestion_id = 0, event_id = 0;
    std::string done_at;
};

struct Event {
    std::int64_t id = 0;
    std::string uid;                   // stable id for .ics round trips
    std::string title, notes;
    std::string start, end;            // local; date only = all-day
    std::string rrule;                 // "" or e.g. "FREQ=WEEKLY;BYDAY=MO,WE;COUNT=10"
    std::int64_t task_id = 0;
    bool all_day() const { return start.size() == 10; }
};

struct Occurrence {
    Event event;
    LocalTime start, end;
};

struct Reminder {
    std::int64_t id = 0, event_id = 0;
    int offset_min = 0;                // before the start; all-day events count from 09:00
    bool persistent = false;           // re-alert every 2 minutes until acknowledged
};

struct Alarm {                         // a reminder that is due now
    std::int64_t reminder_id = 0, event_id = 0, task_id = 0;
    std::string title;
    LocalTime start;                   // the occurrence it is for
    int offset_min = 0;
    bool repeat = false;               // a snooze or a persistent re-alert
};

// Default reminders: timed = 1 day, 1 hour and 10 minutes before; all-day = the day before and
// the morning of (PLAN.md 5.2: "1 day, 1 hour and 10 minutes before").
std::vector<int> default_offsets(bool all_day);

class Planner {
public:
    Planner() = default;
    ~Planner();
    Planner(const Planner&) = delete;
    Planner& operator=(const Planner&) = delete;

    bool open(const std::filesystem::path& file, std::string& error);  // ":memory:" for tests

    // Task Inbox
    std::int64_t add_suggestion(const Suggestion& s);
    std::vector<Suggestion> suggestions(const std::string& status = "pending");
    std::optional<Suggestion> suggestion(std::int64_t id);
    // Accept as-is or with your edits: creates the task, plus a calendar event with the default
    // reminders if it has a due date. Returns the task id (0 on failure).
    std::int64_t accept(std::int64_t suggestion_id, const std::optional<Suggestion>& edited = std::nullopt);
    bool reject(std::int64_t suggestion_id);
    // Is a similar task already suggested, accepted or on the list? (avoids repeats every 2 min)
    bool is_known(const std::string& title, const std::string& session);

    // Tasks
    std::int64_t add_task(const Task& t, bool with_event = true);
    std::vector<Task> tasks(bool include_done = false);
    std::optional<Task> task(std::int64_t id);
    bool update_task(const Task& t);   // title/notes/due/priority/locked; moves its event too
    bool set_done(std::int64_t id, bool done);
    bool delete_task(std::int64_t id);

    // Calendar
    std::int64_t add_event(const Event& e, const std::vector<int>& reminder_offsets);
    bool update_event(const Event& e);
    bool delete_event(std::int64_t id);
    std::optional<Event> event(std::int64_t id);
    std::vector<Occurrence> occurrences(const std::chrono::year_month_day& from, const std::chrono::year_month_day& to);
    std::vector<Reminder> reminders(std::int64_t event_id);
    bool set_reminders(std::int64_t event_id, const std::vector<int>& offsets, bool persistent);

    // Alarms: everything due at `now` that hasn't fired (missed ones up to 12 h old included).
    // Marks them fired; call once per tick from one thread.
    std::vector<Alarm> due_alarms(const LocalTime& now);
    bool snooze(std::int64_t reminder_id, const LocalTime& until);
    bool acknowledge(std::int64_t reminder_id);

    // .ics files (no account, no sync, no network)
    std::string export_ics();
    int import_ics(const std::string& text, std::string* note = nullptr);  // returns events added

    std::int64_t revision();  // changes on every write: the UI refreshes when it moves
    void touch() { bump(); }  // for other stores in the same file (focus, settings)
    sqlite3* handle() { return db_; }
    // The clock used for "reminder created at" (tests set a fixed one).
    void set_clock(std::function<LocalTime()> clock) { clock_ = std::move(clock); }

private:
    bool exec(const char* sql);
    void bump();
    void make_event_for_task(Task& t);

    sqlite3* db_ = nullptr;
    std::function<LocalTime()> clock_ = now_local_time;
};

}  // namespace th::tasks
