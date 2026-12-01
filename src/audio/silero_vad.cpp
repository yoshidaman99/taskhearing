#include "audio/silero_vad.h"

#include <algorithm>
#include <cstring>

#include "audio/onnx_session.h"

namespace th::audio {

struct SileroVad::Tensors {
    Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Value in[3] = {Ort::Value{nullptr}, Ort::Value{nullptr}, Ort::Value{nullptr}};  // input, state, sr
    Ort::Value out[2] = {Ort::Value{nullptr}, Ort::Value{nullptr}};                     // output, stateN
};

std::unique_ptr<SileroVad> SileroVad::load(const std::filesystem::path& model, std::string& error) {
    try {
        std::unique_ptr<SileroVad> v(new SileroVad());
        std::string note;
        v->session_ = make_session(model, Device::Cpu, 1, note);
        v->t_ = std::make_unique<Tensors>();
        auto& t = *v->t_;
        const std::int64_t in_shape[] = {1, static_cast<std::int64_t>(v->input_.size())};
        const std::int64_t st_shape[] = {2, 1, 128};
        const std::int64_t prob_shape[] = {1, 1};
        t.in[0] = Ort::Value::CreateTensor<float>(t.mem, v->input_.data(), v->input_.size(), in_shape, 2);
        t.in[1] = Ort::Value::CreateTensor<float>(t.mem, v->state_.data(), v->state_.size(), st_shape, 3);
        t.in[2] = Ort::Value::CreateTensor<std::int64_t>(t.mem, &v->sr_, 1, nullptr, 0);
        t.out[0] = Ort::Value::CreateTensor<float>(t.mem, v->prob_.data(), v->prob_.size(), prob_shape, 2);
        t.out[1] = Ort::Value::CreateTensor<float>(t.mem, v->state_out_.data(), v->state_out_.size(), st_shape, 3);
        return v;
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

SileroVad::~SileroVad() = default;

float SileroVad::speech_probability(const float* frame) noexcept {
    // input = [last 64 samples of previous frame | this frame]
    std::memcpy(input_.data() + kContext, frame, kVadFrame * sizeof(float));
    static const char* in_names[] = {"input", "state", "sr"};
    static const char* out_names[] = {"output", "stateN"};
    float p = 0.0f;
    try {
        session_->Run(Ort::RunOptions{nullptr}, in_names, t_->in, 3, out_names, t_->out, 2);
        p = std::clamp(prob_[0], 0.0f, 1.0f);
        state_ = state_out_;
    } catch (...) {
        p = 0.0f;  // a failed frame counts as silence; never throw on the audio path
    }
    std::memcpy(input_.data(), frame + kVadFrame - kContext, kContext * sizeof(float));
    return p;
}

void SileroVad::reset() noexcept {
    input_.fill(0.0f);
    state_.fill(0.0f);
}

std::unique_ptr<Vad> make_best_vad(const std::filesystem::path& silero_model, std::string& which) {
    std::error_code ec;
    if (!silero_model.empty() && std::filesystem::exists(silero_model, ec)) {
        std::string err;
        if (auto v = SileroVad::load(silero_model, err)) {
            which = "Silero VAD";
            return v;
        }
        which = "energy VAD (Silero failed to load: " + err + ")";
        return make_energy_vad();
    }
    which = "energy VAD (Silero model not found)";
    return make_energy_vad();
}

}  // namespace th::audio
