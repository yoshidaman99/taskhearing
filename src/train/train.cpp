#include "train/train.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <share.h>
#include <fstream>
#include <set>
#include <cctype>
#include <sstream>
#include <thread>

#include "engine/llm_qwen.h"
#include "laya/files.h"
#include "laya/laya.h"
#include "laya/text.h"
#include "tasks/dates.h"
#include "tasks/extractor.h"

namespace th::train {

namespace {

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

fs::path find_python() {
    wchar_t buf[MAX_PATH * 2];
    if (GetEnvironmentVariableW(L"TH_PYTHON", buf, MAX_PATH * 2)) return buf;
    // On PATH first (where torch was installed), but not the Microsoft Store stub.
    if (SearchPathW(nullptr, L"python.exe", nullptr, MAX_PATH * 2, buf, nullptr)) {
        const fs::path p = buf;
        if (p.wstring().find(L"WindowsApps") == std::wstring::npos) return p;
    }
    std::vector<fs::path> tries;
    for (const char* v : {"Python314", "Python313", "Python312"}) tries.push_back(fs::path("C:\\") / v / "python.exe");
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH * 2))
        for (const char* v : {"Python314", "Python313", "Python312"}) tries.push_back(fs::path(buf) / "Programs" / "Python" / v / "python.exe");
    for (const auto& t : tries)
        if (fs::exists(t)) return t;
    return {};
}

std::string norm(const std::string& s) { return laya::join(laya::norm_words(s)); }

std::set<std::string> holdout_texts(const Paths& p) {
    std::set<std::string> out;
    for (const tasks::Json& c : load_jsonl(p.holdout)) {
        out.insert(norm(c.text("raw")));
        out.insert(norm(c.text("clean_ref")));
    }
    out.erase("");
    return out;
}

std::string laya_prompt(const std::string& raw, bool thinking) {
    return engine::Llm::format_prompt(laya::Laya::system_prompt(laya::Recall{}), raw, thinking);
}

void write_row(std::FILE* f, const std::string& prompt, const std::string& completion, int weight) {
    std::fprintf(f, "{\"prompt\":%s,\"completion\":%s,\"weight\":%d}\n", json_escape(prompt).c_str(),
                 json_escape(completion).c_str(), weight);
}

struct TaskOut {
    std::string title, when, owner, priority, quote;
};

std::string tasks_completion(const std::vector<TaskOut>& ts) {
    std::string s = "{\"tasks\": [";
    for (std::size_t i = 0; i < ts.size(); ++i) {
        const TaskOut& t = ts[i];
        if (i) s += ", ";
        s += "{\"title\": " + json_escape(t.title) + ", \"when\": " + (t.when.empty() ? "null" : json_escape(t.when)) +
             ", \"owner\": " + json_escape(t.owner == "other" ? "other" : "me") + ", \"priority\": " +
             json_escape(t.priority.empty() ? "normal" : t.priority) + ", \"quote\": " + json_escape(t.quote) + "}";
    }
    return s + "]}";
}

std::FILE* open_out(const fs::path& out, std::string& error) {
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    std::FILE* f = nullptr;
    if (_wfopen_s(&f, out.c_str(), L"wb") != 0 || !f) {
        error = "cannot write " + laya::path_utf8(out);
        return nullptr;
    }
    return f;
}

}  // namespace

Paths train_paths(const laya::AppPaths& a) {
    Paths p;
    p.adapters = a.adapters;
    p.work = a.data / "train";
    p.python = find_python();
    p.worker = a.project / "trainer" / "train_lora.py";
    p.seed_dir = a.project / "trainer" / "seed";
    p.holdout = a.project / "bakeoff" / "data" / "llm_cases.jsonl";
    p.llama_cpp = a.project / "third_party" / "src" / "llama.cpp";
    p.base_hf = a.data / "models" / "train" / "Qwen3.5-4B-small";
    if (!fs::exists(p.base_hf / "config.json")) p.base_hf = a.project / "models" / "train" / "Qwen3.5-4B-small";
    return p;
}

std::string check_ready(const Paths& p) {
    if (p.python.empty()) return "Python not found (set TH_PYTHON to python.exe with torch, peft and bitsandbytes)";
    if (!fs::exists(p.worker)) return "trainer\\train_lora.py is missing";
    if (!fs::exists(p.base_hf / "config.json"))
        return "the training copy of the base model is missing (models\\train\\Qwen3.5-4B-small, made by trainer\\prepare_base.py)";
    if (!fs::exists(p.llama_cpp / "convert_lora_to_gguf.py")) return "llama.cpp's convert_lora_to_gguf.py is missing";
    if (!fs::exists(p.holdout)) return "the held-out test cases (bakeoff\\data\\llm_cases.jsonl) are missing";
    return {};
}

std::string json_escape(const std::string& s) {
    std::string o = "\"";
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\t': o += "\\t"; break;
            case '\r': o += "\\r"; break;
            case '\b': o += "\\b"; break;
            case '\f': o += "\\f"; break;
            default:
                if (c < 0x20 || c == 0x7F) o += ' ';  // the app's grammars allow no other escapes
                else o += ch;
        }
    }
    return o + "\"";
}

std::vector<tasks::Json> load_jsonl(const fs::path& file) {
    std::vector<tasks::Json> out;
    std::ifstream in(file, std::ios::binary);
    for (std::string line; std::getline(in, line);) {
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line.erase(0, 3);
        tasks::Json j;
        if (line.find('{') != std::string::npos && tasks::parse_json(line, j)) out.push_back(std::move(j));
    }
    return out;
}

bool export_laya(laya::Store& store, const Paths& p, const fs::path& out, ExportStats& st, std::string& error) {
    st = {};
    const std::set<std::string> held = holdout_texts(p);
    std::FILE* f = open_out(out, error);
    if (!f) return false;
    auto add = [&](const std::string& raw, const std::string& clean, int weight, bool user) {
        if (held.count(norm(raw)) || held.count(norm(clean))) {
            ++st.skipped_holdout;
            return;
        }
        write_row(f, laya_prompt(raw, true), "{\"clean\": " + json_escape(clean) + "}", weight);
        (user ? st.user : st.seed) += 1;
        st.weighted += weight;
    };
    for (const tasks::Json& j : load_jsonl(p.seed_dir / "laya_seed.jsonl")) add(j.text("raw"), j.text("clean"), 1, false);
    for (const laya::Line& l : store.corrections()) add(l.raw, l.fixed, 10, true);
    for (const laya::Line& l : store.recent(1000000))
        if (l.status == "ok" && !l.clean.empty()) add(l.raw, l.clean, 1, true);
    std::fclose(f);
    if (st.seed + st.user == 0) {
        error = "no training examples";
        return false;
    }
    return true;
}

bool export_tasks(laya::Store& store, tasks::Planner& planner, const Paths& p, const fs::path& out, ExportStats& st,
                  std::string& error) {
    st = {};
    const std::set<std::string> held = holdout_texts(p);
    std::FILE* f = open_out(out, error);
    if (!f) return false;
    auto add = [&](const tasks::LocalTime& now, const std::vector<tasks::SpokenLine>& lines, const std::vector<TaskOut>& ts,
                   int weight, bool user) {
        for (const auto& l : lines)
            if (held.count(norm(l.text))) {
                ++st.skipped_holdout;
                return;
            }
        const std::string prompt =
            engine::Llm::format_prompt(tasks::Extractor::system_prompt(now), tasks::Extractor::conversation(lines), true);
        write_row(f, prompt, tasks_completion(ts), weight);
        (user ? st.user : st.seed) += 1;
        st.weighted += weight;
    };

    for (const tasks::Json& j : load_jsonl(p.seed_dir / "tasks_seed.jsonl")) {
        const auto now = tasks::parse_local(j.text("now"));
        if (!now) continue;
        std::vector<tasks::SpokenLine> lines;
        for (const tasks::Json& l : j["lines"].arr) lines.push_back({0, l.text("who"), l.text("text")});
        std::vector<TaskOut> ts;
        for (const tasks::Json& t : j["tasks"].arr)
            ts.push_back({t.text("title"), t.text("when"), t.text("owner"), t.text("priority"), t.text("quote")});
        add(*now, lines, ts, 1, false);
    }

    // Your reviews: every group of sentences the organizer read, once nothing in it is pending.
    // Accepted suggestions (as you edited them) are the answer; rejected ones are left out of it.
    std::map<std::pair<std::int64_t, std::int64_t>, std::vector<tasks::Suggestion>> groups;
    for (const char* status : {"accepted", "rejected", "pending"})
        for (const tasks::Suggestion& s : planner.suggestions(status))
            if (s.line_from > 0) groups[{s.line_from, s.line_to > 0 ? s.line_to : s.line_from}].push_back(s);
    for (const auto& [range, sugs] : groups) {
        if (std::any_of(sugs.begin(), sugs.end(), [](const tasks::Suggestion& s) { return s.status == "pending"; })) continue;
        std::vector<tasks::SpokenLine> lines;
        for (std::int64_t id = range.first; id <= range.second && id - range.first < 60; ++id)
            if (auto l = store.line(id)) {
                const std::string text = l->status == "fixed" ? l->fixed : (l->clean.empty() ? l->raw : l->clean);
                if (!text.empty()) lines.push_back({id, l->source == "me" ? "me" : "them", text});
            }
        if (lines.empty()) continue;
        const auto now = tasks::parse_local(sugs.front().created.substr(0, 16));
        if (!now) continue;
        std::vector<TaskOut> ts;
        for (const tasks::Suggestion& s : sugs) {
            if (s.status != "accepted") continue;
            TaskOut t{s.title, s.when_text, s.owner, s.priority, s.quote};
            if (s.task_id)
                if (auto task = planner.task(s.task_id)) {
                    t.title = task->title;
                    t.priority = task->priority;
                }
            ts.push_back(t);
        }
        add(*now, lines, ts, 3, true);
    }
    std::fclose(f);
    if (st.seed + st.user == 0) {
        error = "no training examples";
        return false;
    }
    return true;
}

int user_examples(laya::Store& store, tasks::Planner* planner, const std::string& slot) {
    if (slot == "laya") {
        int n = static_cast<int>(store.corrections().size());
        for (const laya::Line& l : store.recent(1000000)) n += l.status == "ok";
        return n;
    }
    if (!planner) return 0;
    return static_cast<int>(planner->suggestions("accepted").size() + planner->suggestions("rejected").size());
}

// ---- worker ----

void wipe_export(const fs::path& f) {
    std::error_code ec;
    const auto n = fs::file_size(f, ec);
    if (ec) return;
    {
        std::ofstream o(f, std::ios::binary | std::ios::in | std::ios::out);
        const std::string zeros(std::size_t{1} << 16, char{});
        for (std::uintmax_t done = 0; o && done < n; done += zeros.size())
            o.write(zeros.data(), static_cast<std::streamsize>(std::min<std::uintmax_t>(zeros.size(), n - done)));
    }
    fs::remove(f, ec);
}

void wipe_exports(const Paths& p) {
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(p.work, ec))
        if (e.path().extension() == ".jsonl" && e.path().stem().string().ends_with("_train")) wipe_export(e.path());
}

WorkerResult run_worker(const Paths& p, const fs::path& data, const fs::path& out, const WorkerOptions& o,
                        const std::function<void(const WorkerProgress&)>& progress, const std::atomic<bool>* cancel) {
    // The export is a plain-text copy of your transcripts: gone as soon as the trainer is done with it.
    struct Wipe {
        const fs::path& f;
        ~Wipe() { wipe_export(f); }
    } wipe{data};
    WorkerResult r;
    std::error_code ec;
    fs::remove_all(out, ec);
    fs::create_directories(out, ec);
    auto q = [](const fs::path& x) { return L"\"" + x.wstring() + L"\""; };
    std::wstring cmd = q(p.python) + L" -u " + q(p.worker) + L" --base " + q(p.base_hf) + L" --data " + q(data) + L" --out " +
                       q(out) + L" --llama-cpp " + q(p.llama_cpp) + L" --epochs " + std::to_wstring(o.epochs) + L" --rank " +
                       std::to_wstring(o.rank) + L" --vram-mb " + std::to_wstring(o.vram_mb);
    if (o.max_steps > 0) cmd += L" --max-steps " + std::to_wstring(o.max_steps);

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) {
        r.error = "couldn't create a pipe";
        return r;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    // Environment: UTF-8 output; everything else inherited.
    SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");
    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    // Killed together with the app: a training run never outlives it holding the GPU.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job) SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof(lim));
    std::wstring line = cmd;
    const BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                                   p.worker.parent_path().c_str(), &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        if (job) CloseHandle(job);
        r.error = "couldn't start Python (" + laya::path_utf8(p.python) + ")";
        return r;
    }
    if (job) AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    std::FILE* log = _wfsopen((out / "worker.log").c_str(), L"wb", _SH_DENYWR);  // readable while it runs
    std::atomic<bool> done{false};
    std::thread killer([&] {  // cancel watcher
        while (!done) {
            if (cancel && *cancel) {
                TerminateProcess(pi.hProcess, 1);
                return;
            }
            Sleep(200);
        }
    });
    std::string buf, last_error;
    char chunk[4096];
    DWORD n = 0;
    auto handle_line = [&](std::string l) {
        while (!l.empty() && (l.back() == '\r' || l.back() == '\n')) l.pop_back();
        if (log) {
            std::fprintf(log, "%s\n", l.c_str());
            std::fflush(log);
        }
        // tqdm redraws with \r: keep only the last part.
        if (auto cr = l.rfind('\r'); cr != std::string::npos) l = l.substr(cr + 1);
        WorkerProgress wp;
        if (l.rfind("STAGE ", 0) == 0) {
            wp.stage = l.substr(6);
            if (progress) progress(wp);
        } else if (l.rfind("PROGRESS ", 0) == 0) {
            std::istringstream is(l.substr(9));
            is >> wp.step >> wp.total >> wp.loss;
            wp.stage = "Training";
            if (progress) progress(wp);
        } else if (l.rfind("ERROR ", 0) == 0) {
            last_error = l.substr(6);
        }
    };
    while (ReadFile(rd, chunk, sizeof(chunk), &n, nullptr) && n > 0) {
        buf.append(chunk, n);
        for (std::size_t nl; (nl = buf.find('\n')) != std::string::npos;) {
            handle_line(buf.substr(0, nl));
            buf.erase(0, nl + 1);
        }
    }
    if (!buf.empty()) handle_line(buf);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    done = true;
    killer.join();
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    if (job) CloseHandle(job);
    if (log) std::fclose(log);

    std::ifstream rj(out / "result.json", std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(rj)), std::istreambuf_iterator<char>());
    tasks::parse_json(text, r.result);
    r.adapter = out / "adapter.gguf";
    if (cancel && *cancel) {
        r.error = "cancelled";
        return r;
    }
    r.ok = code == 0 && r.result["ok"].b && fs::exists(r.adapter);
    if (!r.ok) {
        r.error = r.result.text("error");
        if (r.error.empty()) r.error = last_error.empty() ? "the trainer stopped (exit " + std::to_string(code) + "); see worker.log" : last_error;
    }
    return r;
}

// ---- registry ----

std::map<std::string, std::string> read_info(const fs::path& file) {
    std::map<std::string, std::string> m;
    std::ifstream in(file, std::ios::binary);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto eq = line.find('=');
        if (eq != std::string::npos) m[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return m;
}

namespace {
bool write_info(const fs::path& file, const std::map<std::string, std::string>& m) {
    const fs::path tmp = file.string() + ".tmp";
    {
        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
        if (!o) return false;
        // base_sha256 first: files.cpp reads it.
        if (auto it = m.find("base_sha256"); it != m.end()) o << "base_sha256=" << it->second << "\n";
        for (const auto& [k, v] : m)
            if (k != "base_sha256") o << k << "=" << v << "\n";
    }
    std::error_code ec;
    fs::rename(tmp, file, ec);
    return !ec;
}
}  // namespace

std::string active_version(const fs::path& adapters, const std::string& slot) {
    std::ifstream in(adapters / slot / "active.txt");
    std::string v;
    if (!(in >> v) || v.empty()) return "none";
    return v;
}

std::vector<Version> versions(const fs::path& adapters, const std::string& slot) {
    std::vector<Version> out;
    const std::string act = active_version(adapters, slot);
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(adapters / slot, ec)) {
        const std::string n = e.path().filename().string();
        if (!e.is_directory() || n.size() < 2 || n[0] != 'v' || !std::isdigit(static_cast<unsigned char>(n[1]))) continue;
        Version v;
        v.name = n;
        v.active = n == act;
        v.info = read_info(e.path() / "info.txt");
        out.push_back(std::move(v));
    }
    std::sort(out.begin(), out.end(), [](const Version& a, const Version& b) { return a.name > b.name; });
    return out;
}

std::string next_version(const fs::path& adapters, const std::string& slot) {
    int hi = 0;
    for (const Version& v : versions(adapters, slot)) hi = std::max(hi, std::atoi(v.name.c_str() + 1));
    char b[16];
    std::snprintf(b, sizeof(b), "v%03d", hi + 1);
    return b;
}

fs::path adapter_file(const fs::path& adapters, const std::string& slot, const std::string& version) {
    if (version.empty() || version == "none") return {};
    return adapters / slot / version / "adapter.gguf";
}

bool install(const fs::path& adapters, const std::string& slot, const std::string& version, const fs::path& worker_out,
             const std::map<std::string, std::string>& info, std::string& error) {
    const fs::path dir = adapters / slot / version;
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::copy_file(worker_out / "adapter.gguf", dir / "adapter.gguf", fs::copy_options::overwrite_existing, ec);
    if (ec) {
        error = "couldn't copy the adapter: " + ec.message();
        return false;
    }
    for (const char* f : {"result.json", "worker.log", "convert.log"})
        fs::copy_file(worker_out / f, dir / f, fs::copy_options::overwrite_existing, ec);
    if (!write_info(dir / "info.txt", info)) {
        error = "couldn't write info.txt";
        return false;
    }
    return true;
}

bool set_info(const fs::path& adapters, const std::string& slot, const std::string& version, const std::string& key,
              const std::string& value) {
    const fs::path file = adapters / slot / version / "info.txt";
    auto m = read_info(file);
    m[key] = value;
    return write_info(file, m);
}

bool set_active(const fs::path& adapters, const std::string& slot, const std::string& version, const std::string& reason,
                std::string& error) {
    const fs::path dir = adapters / slot;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (version != "none" && !fs::exists(dir / version / "adapter.gguf")) {
        error = version + " has no adapter file";
        return false;
    }
    const std::string before = active_version(adapters, slot);
    {
        std::ofstream o(dir / "active.txt.tmp", std::ios::binary | std::ios::trunc);
        o << version << "\n";
    }
    fs::rename(dir / "active.txt.tmp", dir / "active.txt", ec);
    if (ec) {
        error = "couldn't write active.txt: " + ec.message();
        return false;
    }
    std::ofstream h(dir / "history.tsv", std::ios::binary | std::ios::app);
    h << laya::now_local() << "\t" << before << "\t" << version << "\t" << reason << "\n";
    return true;
}

}  // namespace th::train
