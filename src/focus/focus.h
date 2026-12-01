#pragma once
// Focus and ADHD tools (PLAN.md 5.3), stored next to the tasks in the same database:
//
//   Top 3 today     at most three tasks picked for a day; the rest stays hidden until asked for
//   steps           a task broken into 5-15 minute steps (by you or "Break it down"); step 1 is
//                   the "first 2 minutes" starter
//   estimates       your guess per task vs the minutes really spent in Focus Time, and the
//                   "you usually take 1.6x your estimate" hint
//   sessions        Focus Time and breaks (planned vs actual, flow mode)
//   parking lot     thoughts saved with Ctrl+Shift+D to deal with later
//   streak          active days (a task done or 5+ focus minutes). Missing a day or two pauses
//                   the streak; only 3 missed days in a row start a new one.
//   settings        small key/value settings (audio devices, focus defaults)
//
// Times are local "YYYY-MM-DD HH:MM" strings like the planner's. Thread safe (SQLite serialized).

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "tasks/planner.h"

namespace th::focus {

struct Step {
    std::int64_t id = 0, task_id = 0;
    int ord = 0;
    std::string title;
    int minutes = 10;
    bool done = false;
};

struct TaskPlan {
    int estimate_min = 0;       // 0 = no estimate
    std::string first_step;     // "When I sit down, I will open the doc" (empty = step 1)
};

struct Session {
    std::int64_t id = 0, task_id = 0;
    std::string kind = "focus";  // focus | break
    std::string start, end;      // end empty while running
    int planned_min = 25, actual_min = 0;
    bool flow = false;
};

struct Parked {
    std::int64_t id = 0;
    std::string created, text;
    std::string status = "open";  // open | done | tasked
};

struct Streak {
    int current = 0;      // active days in the current run
    int best = 0;
    bool paused = false;  // yesterday was missed but the run is still alive
    int this_week = 0;    // active days in the last 7 days (today included)
    bool today = false;   // today already counts
};

struct EstimateHint {
    int samples = 0;      // tasks with both an estimate and tracked time
    double ratio = 0;     // median actual / estimate
};

class Focus {
public:
    explicit Focus(tasks::Planner& p) : p_(p) {}
    bool init(std::string& error);   // creates the tables (planner must be open)

    // Top 3 for a date ("YYYY-MM-DD"), in order. Done tasks stay in their slot (and count).
    std::vector<std::int64_t> top3(const std::string& date);
    bool add_top3(const std::string& date, std::int64_t task_id);   // false if full (3) or already in
    bool remove_top3(const std::string& date, std::int64_t task_id);
    bool move_top3(const std::string& date, std::int64_t task_id, int new_index);

    TaskPlan plan(std::int64_t task_id);
    bool set_plan(std::int64_t task_id, const TaskPlan& plan);

    std::vector<Step> steps(std::int64_t task_id);
    bool set_steps(std::int64_t task_id, const std::vector<Step>& steps);  // replaces all
    std::int64_t add_step(std::int64_t task_id, const std::string& title, int minutes);
    bool set_step_done(std::int64_t step_id, bool done);
    bool delete_step(std::int64_t step_id);

    // Focus Time and breaks. Only one runs at a time: starting one ends the previous.
    std::int64_t start_session(std::int64_t task_id, const std::string& kind, int planned_min, bool flow, const std::string& start);
    bool end_session(std::int64_t id, const std::string& end, int actual_min);
    bool extend_session(std::int64_t id, int more_min);
    bool delete_session(std::int64_t id);   // a paused part, once the resumed block covers its time
    std::optional<Session> running();
    std::vector<Session> sessions(const std::string& from_date, const std::string& to_date);
    int minutes_spent(std::int64_t task_id);
    EstimateHint estimate_hint();

    // What the "Now" card shows: the task being focused on, else the first open Top 3 task.
    std::optional<std::int64_t> now_task(const std::string& date);

    std::int64_t park(const std::string& text);
    std::vector<Parked> parked(bool open_only = true);
    bool set_parked(std::int64_t id, const std::string& status);

    Streak streak(const std::string& today);

    // Remembers that something happened once (e.g. "transition:12:2026-12-01 15:00:10").
    // Returns true the first time only.
    bool once(const std::string& key);

    std::string setting(const std::string& key, const std::string& fallback = "");
    bool set_setting(const std::string& key, const std::string& value);

private:
    tasks::Planner& p_;
};

}  // namespace th::focus
