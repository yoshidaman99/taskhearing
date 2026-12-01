#pragma once
// Small sounds made in code (nothing shipped or downloaded), played with waveOut:
//   chime()    a soft two-note "done" sound for finished tasks, steps and focus blocks
//   ambient    quiet brown noise for "study with me" focus sessions, looped until stopped

#include <memory>

namespace th::notify {

class Sounds {
public:
    Sounds();
    ~Sounds();
    Sounds(const Sounds&) = delete;
    Sounds& operator=(const Sounds&) = delete;

    void chime(bool gentle = false);   // gentle = quieter single note (time's up in flow mode)
    // Focus ending soon: a soft "ting" at 1 minute left; countdown = the short tick of the last 10 s.
    void ting(bool countdown = false);
    void set_ambient(bool on, float volume = 0.25f);
    bool ambient() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace th::notify
