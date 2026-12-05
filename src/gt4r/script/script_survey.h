#pragma once

// A look at every script and every menu layout of a disc the game was not written for (Gran Turismo 4 Online's Public Beta, and
// the discs built from it): which of them are read, and why the others are not. Written for the one who makes the reader read
// them: the log has each reason (and the first bytes of the first script that fails), and the first bytes of the scripts that
// fail, with a few that are read and use bytecode 7's own instructions, go to script_survey.bin beside the log, to be sent with it.
//
// script_survey.bin: "GT4RSURV", u32 count, then for each script: u32 length + path, u32 length + the reason ("reads" for one
// that is read), u32 the script's size, u32 the bytes that follow (its first), those bytes. All little endian.

#include "gt4r/base/types.h"
#include "gt4r/menu/layout.h"
#include "gt4r/script/adc.h"

#include "base/file.h"
#include "base/log.h"
#include "base/log_file.h"

#include <cstdio>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace gt4r::script {

// `volume`: the disc's volume (entries(), each with a path; read(entry)). Once in a process.
template <class Volume>
void survey_scripts(Volume& volume) {
    static bool done = false;
    if (done) return;
    done = true;
    constexpr size_t kLogged = 24, kDumped = 16, kPerReason = 3, kBytes = 6144, kSamples = 4, kSampleBytes = 2048;

    std::string dir = gt3r::log_file::path(); // the data folder: the log's
    {
        const size_t cut = dir.find_last_of("/\\");
        dir = cut == std::string::npos ? std::string() : dir.substr(0, cut + 1);
    }

    std::map<int, size_t> versions;                          // bytecode version -> scripts
    std::map<std::string, std::vector<std::string>> reasons; // why a script is not read -> those scripts
    size_t read = 0, parsed = 0, logged = 0, dumped = 0, samples = 0, layouts = 0, layouts_failed = 0;
    Bytes dump = {'G', 'T', '4', 'R', 'S', 'U', 'R', 'V', 0, 0, 0, 0};
    auto put32 = [&dump](u32 v) {
        for (int i = 0; i < 4; ++i) dump.push_back(u8(v >> (8 * i)));
    };
    auto put_text = [&](const std::string& s) {
        put32(u32(s.size()));
        dump.insert(dump.end(), s.begin(), s.end());
    };

    auto hex_log = [](const Bytes& d, size_t n) { // 16 bytes a line, with the text they spell
        for (size_t at = 0; at < n && at < d.size(); at += 16) {
            std::string h, t;
            for (size_t i = at; i < at + 16; ++i) {
                char b[4];
                if (i < d.size()) std::snprintf(b, sizeof b, "%02X ", unsigned(d[i])), h += b, t += d[i] >= 32 && d[i] < 127 ? char(d[i]) : '.';
                else h += "   ";
            }
            LOG_WARN("    %04zX  %s %s", at, h.c_str(), t.c_str());
        }
    };
    // The scripts the game starts from come first among the dumped ones whatever else fails the same way.
    auto boot_script = [](const std::string& p) { return p == "projects/gt4application.adc" || p == "config/config-main.adc"; };

    for (const auto& e : volume.entries()) {
        const std::string& p = e.path;
        const bool adc = p.size() > 4 && p.compare(p.size() - 4, 4, ".adc") == 0;
        const bool mproject = p.size() > 9 && p.compare(p.size() - 9, 9, ".mproject") == 0;
        if (!adc && !mproject) continue;
        Bytes data;
        try {
            data = volume.read(e);
        } catch (const std::exception& ex) {
            LOG_WARN("survey: %s cannot be read: %s", p.c_str(), ex.what());
            continue;
        }
        if (mproject) {
            ++layouts;
            try {
                menu::parse_layout(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
            } catch (const std::exception& ex) {
                if (++layouts_failed <= 8) LOG_WARN("layout %s: %s", p.c_str(), ex.what());
            }
            continue;
        }
        const int version = Script::version_of(data);
        ++versions[version];
        if (version != 5 && version != 6 && version != 7) continue;
        ++read;
        try {
            const Script s = Script::parse(data);
            ++parsed;
            bool new_instructions = false; // bytecode 7's own, in the script's first frame
            for (const Instruction& in : s.code.instructions)
                if (in.op == Op::AttributeEval || in.op == Op::VariableEval || in.op == Op::SourceFile) new_instructions = true;
            if (new_instructions && samples < kSamples) {
                const size_t n = data.size() < kSampleBytes ? data.size() : kSampleBytes;
                put_text(p), put_text("reads"), put32(u32(data.size())), put32(u32(n));
                dump.insert(dump.end(), data.begin(), data.begin() + std::ptrdiff_t(n));
                ++samples, ++dumped;
            }
        } catch (const std::exception& ex) {
            std::string why = ex.what();
            if (const size_t at = why.find(" (bytecode version"); at != std::string::npos) why.resize(at);
            std::vector<std::string>& list = reasons[why];
            list.push_back(p);
            if (++logged <= kLogged) LOG_WARN("script %s (version %d, %zu bytes): %s", p.c_str(), version, data.size(), ex.what());
            if (logged == 1 || boot_script(p)) hex_log(data, 320); // (the first bytes, for a log read alone)
            if ((list.size() <= kPerReason && dumped < kDumped) || boot_script(p)) {
                const size_t n = data.size() < kBytes ? data.size() : kBytes;
                put_text(p), put_text(ex.what()), put32(u32(data.size())), put32(u32(n));
                dump.insert(dump.end(), data.begin(), data.begin() + std::ptrdiff_t(n));
                ++dumped;
            }
        }
    }

    std::string by_version;
    for (const auto& [v, n] : versions) by_version += (by_version.empty() ? "" : ", ") + std::string("version ") + std::to_string(v) + ": " + std::to_string(n);
    LOG_INFO("survey: scripts by bytecode version (%s); %zu read, %zu parse; menu layouts %zu, %zu do not parse", by_version.c_str(), read, parsed, layouts, layouts_failed);
    for (const auto& [why, list] : reasons) LOG_WARN("survey: %zu scripts: %s (the first: %s)", list.size(), why.c_str(), list.front().c_str());

    if (dumped && !dir.empty()) {
        for (int i = 0; i < 4; ++i) dump[8 + size_t(i)] = u8(u32(dumped) >> (8 * i));
        const std::string file = dir + "script_survey.bin";
        if (gt3r::write_host_file(file, dump)) LOG_INFO("survey: the first bytes of %zu scripts (the ones that do not parse, and a few that read) are in %s", dumped, file.c_str());
        else LOG_WARN("survey: %s could not be written", file.c_str());
    }
}

} // namespace gt4r::script
