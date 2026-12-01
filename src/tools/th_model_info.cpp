// Prints an ONNX model's inputs, outputs and metadata (developer tool; reads a local file only).
#include <cstdio>
#include <string>

#include "audio/onnx_session.h"

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::printf("usage: th_model_info <model.onnx>\n");
        return 2;
    }
    std::string note;
    auto s = th::audio::make_session(argv[1], th::audio::Device::Cpu, 1, note);
    if (!s) {
        std::printf("couldn't load: %s\n", note.c_str());
        return 1;
    }
    Ort::AllocatorWithDefaultOptions a;
    auto shape = [](const Ort::TypeInfo& t) {
        std::string out = "[";
        for (auto d : t.GetTensorTypeAndShapeInfo().GetShape()) out += std::to_string(d) + ",";
        return out + "]";
    };
    for (size_t i = 0; i < s->GetInputCount(); ++i)
        std::printf("in  %s %s\n", s->GetInputNameAllocated(i, a).get(), shape(s->GetInputTypeInfo(i)).c_str());
    for (size_t i = 0; i < s->GetOutputCount(); ++i)
        std::printf("out %s %s\n", s->GetOutputNameAllocated(i, a).get(), shape(s->GetOutputTypeInfo(i)).c_str());
    auto meta = s->GetModelMetadata();
    for (auto& k : meta.GetCustomMetadataMapKeysAllocated(a)) {
        auto v = meta.LookupCustomMetadataMapAllocated(k.get(), a);
        std::printf("meta %s = %s\n", k.get(), v ? v.get() : "");
    }
    return 0;
}
