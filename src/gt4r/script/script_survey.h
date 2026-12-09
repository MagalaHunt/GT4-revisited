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
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace gt4r::script {

// The disc's folders in the log: how many files each holds, and what lies in the ones the sound system and the car database read
// from (sound/, music/, specdb/), with the files the sound system asks for first and whether the disc has them. Written for the
// builds whose sound is silent: the log says which of the names the game looks for are not the ones the disc has.
template <class Volume>
void survey_files(Volume& volume) {
    constexpr size_t kPerLine = 8, kMaxNames = 160;
    std::map<std::string, size_t> top, sub; // folder -> files below it
    std::vector<std::string> sound_files, music_files, db_files, engine_names, sound_gt_files, carsound_files, matches;
    std::map<std::string, size_t> carsound_sub; // a car's folder in carsound/ -> files
    std::set<std::string> have;
    for (const auto& e : volume.entries()) {
        const std::string& p = e.path;
        have.insert(p);
        // Where the files the sound system names are, whatever the folder: by the words of their names.
        if (matches.size() < 80)
            for (const char* word : {"gt4se", "sdvol", "roadnoiz", "mid.inf", "bgm", ".sqt", ".ins", "engine", ".ads", ".ss2", ".adx", ".vag", ".sbk"})
                if (p.find(word) != std::string::npos) {
                    matches.push_back(p);
                    break;
                }
        const size_t s1 = p.find('/');
        ++top[s1 == std::string::npos ? std::string("(root)") : p.substr(0, s1)];
        if (s1 == std::string::npos) continue;
        const std::string first = p.substr(0, s1);
        if (first == "sound_gt" && sound_gt_files.size() < 300) sound_gt_files.push_back(p.substr(s1 + 1));
        if (first == "carsound") {
            if (carsound_files.size() < 40) carsound_files.push_back(p.substr(s1 + 1));
            const size_t c2 = p.find('/', s1 + 1);
            if (c2 != std::string::npos) ++carsound_sub[p.substr(s1 + 1, c2 - s1 - 1)];
        }
        if (first != "sound" && first != "music" && first != "specdb") continue;
        const size_t s2 = p.find('/', s1 + 1);
        std::vector<std::string>& names = first == "sound" ? sound_files : first == "music" ? music_files : db_files;
        if (s2 == std::string::npos) {
            if (names.size() < kMaxNames) names.push_back(p.substr(s1 + 1));
            continue;
        }
        ++sub[p.substr(0, s2)];
        if (first == "sound" && p.compare(0, 13, "sound/engine/") == 0 && engine_names.size() < 24) engine_names.push_back(p.substr(13));
        // (music/<region>/<file>, specdb/<set>/<file>: one folder down)
        if (first != "sound" && p.find('/', s2 + 1) == std::string::npos && names.size() < kMaxNames) names.push_back(p.substr(s1 + 1));
    }
    auto lines = [&](const char* what, const std::vector<std::string>& names) {
        for (size_t i = 0; i < names.size(); i += kPerLine) {
            std::string line;
            for (size_t j = i; j < names.size() && j < i + kPerLine; ++j) line += (line.empty() ? "" : "  ") + names[j];
            LOG_INFO("survey: %s %s", what, line.c_str());
        }
    };
    std::string folders;
    for (const auto& [name, n] : top) folders += (folders.empty() ? "" : ", ") + name + " " + std::to_string(n);
    LOG_INFO("survey: folders (files): %s", folders.c_str());
    for (const auto& [name, n] : sub)
        if (name.compare(0, 6, "sound/") == 0 || name.compare(0, 6, "music/") == 0 || name.compare(0, 7, "specdb/") == 0) LOG_INFO("survey: %s: %zu files", name.c_str(), n);
    lines("sound_gt/ holds:", sound_gt_files);
    lines("carsound/ starts with:", carsound_files);
    {
        size_t shown = 0;
        for (const auto& [name, n] : carsound_sub)
            if (shown++ < 12) LOG_INFO("survey: carsound/%s: %zu files", name.c_str(), n);
        LOG_INFO("survey: carsound/ has %zu folders", carsound_sub.size());
    }
    lines("files named like sound:", matches);
    lines("sound/ holds:", sound_files);
    lines("sound/engine/ starts with:", engine_names);
    lines("music/ holds:", music_files);
    lines("specdb/ holds:", db_files);
    for (const char* f : {"sound/gt4se.inf", "sound/sdvol.dat", "sound/roadnoiz.es", "music/us/mid.inf", "music/us/bgmmid.inf", "music/uk/mid.inf",
                          "music/eu/mid.inf", "music/jp/mid.inf"})
        LOG_INFO("survey: %s is %s", f, have.count(f) ? "on the disc" : "NOT on the disc");
}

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

    // The functions that name the game's sound options (menu_bgm, race_bgm, ...): where the Sound Settings page reads and writes them.
    // Their instructions, as text, go to script_options.txt beside the log.
    std::string option_text;
    size_t option_frames = 0;
    auto names_option = [](const std::string& n) { return n.find("race_bgm") != std::string::npos || n.find("menu_bgm") != std::string::npos || n.find("race_se") != std::string::npos; };
    std::function<void(const Code&, const std::string&, const std::string&)> walk_options = [&](const Code& code, const std::string& path, const std::string& trail) {
        bool mentions = false;
        for (const Instruction& in : code.instructions) {
            if (names_option(in.text)) mentions = true;
            for (const std::string& n : in.symbols)
                if (names_option(n)) mentions = true;
        }
        if (mentions && option_frames < 24 && option_text.size() < 300000) {
            option_text += "== " + path + " :: " + (trail.empty() ? std::string("(the file's top level)") : trail) + "\n" + disassemble(code) + "\n";
            ++option_frames;
        }
        for (const Instruction& in : code.instructions)
            if (in.body) walk_options(*in.body, path, trail + "/" + in.text);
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
            walk_options(s.code, p, "");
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

    survey_files(volume);
    if (!option_text.empty() && !dir.empty()) {
        const std::string file = dir + "script_options.txt";
        if (gt3r::write_host_file(file, Bytes(option_text.begin(), option_text.end()))) LOG_INFO("survey: %zu functions that name the sound options are in %s", option_frames, file.c_str());
        else LOG_WARN("survey: %s could not be written", file.c_str());
    }

    if (dumped && !dir.empty()) {
        for (int i = 0; i < 4; ++i) dump[8 + size_t(i)] = u8(u32(dumped) >> (8 * i));
        const std::string file = dir + "script_survey.bin";
        if (gt3r::write_host_file(file, dump)) LOG_INFO("survey: the first bytes of %zu scripts (the ones that do not parse, and a few that read) are in %s", dumped, file.c_str());
        else LOG_WARN("survey: %s could not be written", file.c_str());
    }
}

} // namespace gt4r::script
