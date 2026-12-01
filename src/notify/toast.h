#pragma once
// Windows toasts for alarms and reminders (PLAN.md 5.2), with Snooze and Done buttons.
//
// Unpackaged desktop app: the app id (AUMID) is registered under
// HKCU\Software\Classes\AppUserModelId\<id> (display name + icon) — per user, no admin, nothing
// installed system-wide. Button presses arrive through on_action while the app is running (it
// lives in the tray, so it always is when an alarm fires).

#include <functional>
#include <memory>
#include <string>

namespace th::notify {

struct ToastAction {
    std::string tag;     // which toast ("alarm:12")
    std::string action;  // "snooze" | "done" | "open" | "dismissed"
    std::string choice;  // snooze choice: "5", "15", "60", "tonight", "tomorrow"
};

struct ToastContent {
    std::string tag;            // unique per alarm; a new toast with the same tag replaces it
    std::string title, body;
    bool buttons = true;        // snooze choice + Snooze + Done
    bool insistent = false;     // alarm scenario: stays up with a looping sound until handled
};

class Toaster {
public:
    Toaster();
    ~Toaster();
    Toaster(const Toaster&) = delete;
    Toaster& operator=(const Toaster&) = delete;

    // Registers the app id (once per user) and makes this process use it.
    bool init(const std::wstring& app_id, const std::wstring& display_name, const std::wstring& icon_png, std::string& error);
    bool show(const ToastContent& c, std::string& error);
    void remove(const std::string& tag);
    bool enabled() const;          // false if the user turned our notifications off in Windows
    int shown_count() const;       // toasts of ours in the Action Center (for tests)

    std::function<void(const ToastAction&)> on_action;  // called on a WinRT thread

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace th::notify
