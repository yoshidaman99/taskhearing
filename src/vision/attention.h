#pragma once
// Focus guard: are you looking at the screen? Pure logic, no camera (tested in th_focus_tests "guard").
//
//   Features    head turn, head tilt and where the irises sit in the eyes, from Face Mesh landmarks
//   GazeModel   your own "looking at the screen" (calibration: "Train it"), or a default
//   Tracker     looking / away over time: an alert after `grace_s` away, cleared after `back_s`
//               of looking back. Short glances (under `debounce_s`) don't count either way.

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace th::vision {

struct Features {
    float yaw = 0;      // nose vs. the middle of the face, -0.5..0.5 (0 = straight at the camera)
    float pitch = 0;    // nose below the eyes, as a share of face height
    float iris_x = 0;   // irises across the eyes, -0.5..0.5 (0 = centred)
    float iris_y = 0;   // irises up/down in the eyes, -0.5..0.5
    float open = 0;     // eye opening / eye width (about 0.25 open, under 0.1 closed)
    std::array<float, 4> v() const { return {yaw, pitch, iris_x, iris_y}; }
};

// 478 Face Mesh points (x, y, z each) in any pixel space. nullopt if the points are degenerate.
std::optional<Features> features_from_mesh(const float* xyz);

struct GazeModel {
    std::array<float, 4> mu{0.0f, 0.18f, 0.0f, 0.0f};
    std::array<float, 4> sd{0.12f, 0.08f, 0.14f, 0.22f};
    float threshold = 2.2f;   // RMS of the z-scores; above = looking away
    bool trained = false;
    int look_samples = 0, away_samples = 0;
    float accuracy = 0;       // on the calibration samples (0..1)

    float distance(const Features& f) const;
    bool looking(const Features& f) const;   // also false with eyes closed
    std::string to_string() const;           // saved in Settings
    static std::optional<GazeModel> from_string(const std::string& s);
};

// Fits your model: `look` = samples while you looked at the dots, `away` = while you looked away.
// Needs at least 15 looking samples; `note` says how well it separates the two.
std::optional<GazeModel> fit(const std::vector<Features>& look, const std::vector<Features>& away, std::string& note);

class Tracker {
public:
    enum class Event { None, Alert, Clear };
    double grace_s = 8.0;     // away this long -> alert
    double back_s = 5.0;      // looking back this long -> the alert closes
    double debounce_s = 0.6;  // shorter changes are ignored

    // `t` = seconds (any steady clock); looking = a face that looks at the screen.
    Event update(double t, bool looking);
    void reset();
    bool alerting() const { return alert_; }
    double away_for(double t) const { return away_since_ < 0 ? 0 : t - away_since_; }
    double back_for(double t) const { return back_since_ < 0 ? 0 : t - back_since_; }

private:
    bool alert_ = false;
    double away_since_ = -1;   // first not-looking moment of the current away spell
    double back_since_ = -1;   // first looking moment of the current looking spell
    double last_look_ = -1, last_away_ = -1;
};

}  // namespace th::vision
