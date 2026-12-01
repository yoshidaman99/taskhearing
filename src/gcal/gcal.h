#pragma once
// Two-way sync between TaskHearing's calendar and your primary Google Calendar.
//
// Only th_gcal.exe uses this, so TaskHearing.exe (which hears your audio) stays blocked from the
// internet; th_gcal talks to accounts.google.com / oauth2.googleapis.com / www.googleapis.com and
// nothing else, and only calendar events cross: never audio, transcripts or tasks' notes.
//
// What is kept in the (encrypted) database, next to the calendar:
//   gcal_kv    client id/secret (your own Google Cloud OAuth client), refresh token, sync token,
//              calendar time zone, last sync time and result
//   gcal_map   local event id <-> Google event id, plus a fingerprint of the event as last synced
//
// One sync = pull then push:
//   pull  Google's changes since the last sync (sync token). New -> added here (default reminders,
//         or the event's own popup reminders); changed -> updated here unless you also changed it
//         here since the last sync (then yours wins and is pushed); cancelled -> deleted here.
//         The first sync skips events that ended more than 30 days ago. Changed single instances
//         of a repeating event are not synced (the series is).
//   push  events added here -> created on Google; changed here -> updated there; deleted here ->
//         deleted there.

#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "tasks/planner.h"

namespace th::gcal {

struct HttpResponse {
    int status = 0;          // 0 = couldn't connect
    std::string body;
};
// method, url (https://host/path?query), extra headers ("Name: value\r\n"...), body.
using Http = std::function<HttpResponse(const std::string& method, const std::string& url, const std::string& headers,
                                        const std::string& body)>;

struct SyncResult {
    bool ok = false;
    std::string error;
    int pulled_added = 0, pulled_updated = 0, pulled_deleted = 0;
    int pushed_added = 0, pushed_updated = 0, pushed_deleted = 0;
    int skipped = 0;
    std::string summary() const;  // "Google: 3 new here, 1 sent" / the error
};

class Sync {
public:
    Sync(tasks::Planner& planner, Http http);

    bool init(std::string& error);  // creates the gcal tables

    std::string get(const std::string& key);
    void set(const std::string& key, const std::string& value);
    bool connected();  // has a refresh token

    // OAuth: the URL to open in the browser, and the code it sends back to `redirect`.
    std::string auth_url(const std::string& redirect, const std::string& challenge, const std::string& state);
    bool finish_auth(const std::string& code, const std::string& verifier, const std::string& redirect, std::string& error);
    void disconnect();  // revokes the token at Google (best effort) and forgets everything synced

    SyncResult run();

    // Exposed for tests.
    static std::string fingerprint(const tasks::Event& e);
    static std::string to_rfc3339_utc(const std::string& local);          // "2026-11-27 10:00" -> "2026-11-27T02:00:00Z" (UTC+8)
    static std::string from_rfc3339(const std::string& t);                 // any offset -> local "YYYY-MM-DD HH:MM"

private:
    bool access_token(std::string& error);
    HttpResponse api(const std::string& method, const std::string& path, const std::string& body = "");
    bool pull(SyncResult& r);
    bool push(SyncResult& r);
    std::string event_json(const tasks::Event& e);

    tasks::Planner& planner_;
    Http http_;
    std::string token_;
};

std::string url_encode(const std::string& s);

}  // namespace th::gcal
