#pragma once
// Spoken reminders ("Still on: write the report. Next: outline section 2.") with the voice built
// into Windows (SAPI, the same one Narrator offers). Nothing downloaded, nothing leaves the
// computer, about 1 MB of memory; it runs on its own thread so the app never waits on it.

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace th::notify {

class Speech {
public:
    Speech();
    ~Speech();
    Speech(const Speech&) = delete;
    Speech& operator=(const Speech&) = delete;

    // Says `text`, cutting off anything still being said. rate -10..10 (0 = normal),
    // volume 0..100. `done` runs on the speech thread when it finishes (or is cut off).
    void say(const std::string& text, int rate = 0, int volume = 100, std::function<void()> done = {});
    void stop();
    bool available() const;   // a Windows voice is installed
    bool speaking() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace th::notify
