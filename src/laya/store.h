#pragma once
// Laya's database (SQLite, encrypted: laya/db.h). One file in the user's
// data folder, never in the program folder, so app updates can't touch it.
//
//   lines   every transcribed sentence: raw (what Whisper heard, never thrown away), clean
//           (Laya's version), the correct/wrong flag, and what you did with it:
//           auto = not reviewed, ok = you accepted it, fixed = you sent a correction to Laya
//   rules   phrase fixes learned from your corrections ("heard 'eon', they said 'ion'")
//   vocab   words and names passed to Whisper as hints
//   meta    'rev' goes up on every change to what Laya has learned, so a running app (or another
//           process) can reload its memory before the next sentence
//
// SQLite in WAL mode with a busy timeout, so th_listen and th_laya can use it at the same time.
// Safe to share between threads (serialized mode).

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct sqlite3;

namespace th::laya {

struct Line {
    std::int64_t id = 0;
    std::string at;        // local time "2026-11-26 14:03:11"
    std::string source;    // "me", "them", "file", "manual"
    std::string session;   // one listening run
    double start_s = 0;    // seconds from the start of the session
    std::string raw, clean;
    bool was_correct = false;
    std::string status = "auto";  // auto | ok | fixed
    std::string fixed, note;      // your correction (status fixed)
    std::string adapter;          // Laya version that cleaned it ("none" before training)
    std::int64_t person_id = 0;   // who said it (People), 0 = not named
    std::string voice_tag;        // "Speaker 2": an unnamed voice in this run (voice recognition)
};

// Someone you named. Their voiceprint is the sum of the voice samples you confirmed (unit vectors),
// so its direction is their average voice; `samples` counts them. Empty = no voice remembered.
struct Person {
    std::int64_t id = 0;
    std::string name;
    std::vector<float> voice;
    int samples = 0;
    int lines = 0;   // lines labelled with them
};

// A line found by search (Live), with the speaker's name.
struct Found {
    Line line;
    std::string person;
};

struct Rule {
    std::int64_t id = 0;
    std::string kind;   // heard: Whisper wrote `wrong` for `right`;  keep: Laya changed `right` into `wrong`
    std::string wrong;  // normalized words
    std::string right;  // as you typed it ("Wednesday")
    std::string mode;   // hint (told to Laya) | always (also enforced) | off
    int sends = 0;      // how many of your corrections taught it
    int hits = 0;       // how many times it was used since
    std::int64_t from_line = 0;
};

// A line you marked as noise ("You." from a quiet room): the same words are never shown again.
struct NoisePhrase {
    std::string phrase;   // normalized words
    std::string example;  // as Whisper wrote it
    std::string note;     // what you said it is ("fan noise", "keyboard")
    int hits = 0;         // how many times it was ignored since
    std::string added;
};

// A meeting you started ("Start meeting"): when, how long, who spoke, and your saved notes.
// All-day listening is not a meeting; its lines have their own run id and stay on Live.
struct Meeting {
    std::string session;          // the meeting's start time, also its id (its lines carry it)
    std::string started, ended;   // when it started and ended ("" while it runs)
    bool running = false;         // started, not ended yet
    int lines = 0, me = 0, them = 0;
    double seconds = 0;           // length (last line's start)
    std::string title, summary;   // Laya's summary, or what you typed
    std::string points;           // key points, one per line
    std::string notes;            // your own notes
    std::string updated;
    std::string people;           // who was there ("Sam, Priya"), so Laya can put names to "Them"
};

struct VocabWord {
    std::string word, origin;  // origin: you | fix
};

class Store {
public:
    Store() = default;
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    // ":memory:" for a throwaway database (tests, eval).
    bool open(const std::filesystem::path& file, std::string& error);
    bool is_open() const { return db_ != nullptr; }

    std::int64_t add_line(const Line& l);  // returns the new id (0 on failure)
    bool set_clean(std::int64_t id, const std::string& clean, bool was_correct, const std::string& adapter);
    bool set_ok(std::int64_t id);
    bool set_fixed(std::int64_t id, const std::string& fixed, const std::string& note);
    // Marks the line as noise (status 'noise', your note) and remembers its words, so every line
    // with exactly those words, earlier or later, is left out: not shown, not cleaned, not used
    // for tasks or training.
    bool set_noise(std::int64_t id, const std::string& note);
    std::vector<NoisePhrase> noise();
    bool remove_noise(const std::string& phrase);
    bool add_noise_hit(const std::string& phrase);
    std::optional<Line> line(std::int64_t id);
    std::vector<Line> recent(int n);
    std::vector<Line> corrections();  // every line you fixed, oldest first

    std::vector<Rule> rules();
    // Adds the rule, or if the same (kind, wrong, right) exists counts one more send. Returns it.
    Rule add_rule(const Rule& r);
    bool set_rule_mode(std::int64_t id, const std::string& mode);
    bool add_rule_hits(std::int64_t id, int n);

    std::vector<VocabWord> vocab();
    bool add_vocab(const std::string& word, const std::string& origin);
    bool remove_vocab(const std::string& word);

    // People and voices (who said what among "Them").
    std::vector<Person> people();
    std::int64_t person_id(const std::string& name, bool create);   // 0 if not found / empty name
    bool rename_person(std::int64_t id, const std::string& name);
    bool delete_person(std::int64_t id);       // their lines go back to "Them"
    bool forget_voice(std::int64_t id);        // keep the name, drop the voiceprint
    bool add_voice(std::int64_t id, const std::vector<float>& unit_embedding);
    bool set_line_voice(std::int64_t line_id, const std::vector<float>& embedding, const std::string& tag,
                        std::int64_t person_id);
    std::vector<float> line_voice(std::int64_t line_id);
    bool set_line_person(std::int64_t line_id, std::int64_t person_id);
    // Every "them" line of a run with this voice tag ("" tag = every "them" line of the run).
    std::vector<std::int64_t> run_lines(const std::string& session, const std::string& tag);
    // Words heard, all days, newest first. person: -1 anyone, 0 = me, >0 that person.
    std::vector<Found> search_lines(const std::string& words, std::int64_t person, int limit = 200);
    std::vector<Line> lines_around(std::int64_t line_id, int before, int after);
    // A day of listening ("YYYY-MM-DD"): lines heard (not noise) and roughly how long, in seconds
    // (per run: its first to its last line that day).
    struct DayHeard { int lines = 0; double seconds = 0; };
    DayHeard day_heard(const std::string& date);

    // Meetings you started, newest first (all-day listening runs are not listed).
    std::vector<Meeting> meetings(int limit = 200);
    // Start / end a meeting. `session` is its id (its start time); lines heard during it carry it.
    bool start_meeting(const std::string& session, const std::string& title);
    bool end_meeting(const std::string& session, const std::string& ended);
    std::optional<Meeting> running_meeting();
    // When it started and ended, as you corrected them (Edit).
    bool set_meeting_times(const std::string& session, const std::string& started, const std::string& ended);
    std::optional<Meeting> meeting(const std::string& session);
    std::vector<Line> session_lines(const std::string& session);   // in the order they were said
    bool save_meeting(const Meeting& m);                            // title, summary, points, notes
    // Forgets a meeting: its notes and its lines, except lines you reviewed or fixed (Laya keeps
    // learning from those).
    bool delete_meeting(const std::string& session);
    // Summaries you rewrote: what Laya wrote and what you changed it to. Laya reads the newest
    // ones with every summary, so it learns how you want them. Kept when a meeting is deleted.
    bool add_summary_lesson(const std::string& session, const std::string& before, const std::string& after);
    std::vector<std::pair<std::string, std::string>> summary_lessons(int n);   // newest first
    int summary_lesson_count();

    std::int64_t revision();  // changes whenever lessons (fixes, rules, vocab) change
    // Training data for Phase 7: one JSON line per reviewed or cleaned sentence with its weight
    // (your corrections 10, everything else 1). Returns lines written, -1 on error.
    int export_training(const std::filesystem::path& file);

    std::string last_error() const;

private:
    bool exec(const char* sql);
    void bump_revision();

    sqlite3* db_ = nullptr;
};

std::string now_local();

}  // namespace th::laya
