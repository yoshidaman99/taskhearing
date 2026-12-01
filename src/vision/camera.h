#pragma once
// Webcam frames with Media Foundation (no Qt Multimedia). Frames live in memory only and are
// never written anywhere. Opening a camera turns on its light; close() (or the destructor)
// releases it.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace th::vision {

struct CameraInfo {
    std::wstring id;     // symbolic link, stable across runs
    std::string name;    // "Integrated Webcam"
};

struct Frame {
    int w = 0, h = 0;
    std::vector<std::uint8_t> bgra;   // top-down rows, 4 bytes per pixel
};

// Call on a thread that may use COM. Empty if there is no camera (or Media Foundation is missing).
std::vector<CameraInfo> list_cameras();

class Camera {
public:
    Camera();
    ~Camera();
    Camera(const Camera&) = delete;
    Camera& operator=(const Camera&) = delete;

    // id "" = the first camera. Picks a mode near 640x480 to keep the work small.
    bool open(const std::wstring& id, std::string& error);
    bool is_open() const;
    // Blocks until the next frame (at most a second or so). false = the camera stopped or was unplugged.
    bool read(Frame& out, std::string& error);
    void close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace th::vision
