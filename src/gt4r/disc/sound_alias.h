#pragma once

// Gran Turismo 4 Online's Public Beta (SCUS-97436), and the discs built from it, keep their sound under other folder names than
// Gran Turismo 4: the effects, their index and the volume table under sound_gt/sound/ (where Gran Turismo 4 has sound/, the index
// being "se.inf" where it is "gt4se.inf"), the menu music's sequences under sound_gt/spu/<region>/ (music/<region>/), the streamed
// music under sound_gt/ads/<region>/ (bgm/<region>/), and the cars' engine, exhaust, normal and turbo sounds under carsound/
// (sound/engine/, sound/exh0/, ...). The game's code reads them by Gran Turismo 4's names, so each is given those names too: the
// same file again, under a path of its own in the volume's table (a path already there is left as it is).

#include "base/log.h"

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace gt4r {

// `File`: a volume's file entry with a `path` (lower-case, '/' separated) and everything else a copy keeps.
template <class File>
void add_beta_sound_aliases(std::vector<File>& files) {
    auto starts = [](const std::string& p, std::string_view prefix) { return p.size() > prefix.size() && p.compare(0, prefix.size(), prefix) == 0; };
    std::set<std::string> have;
    bool beta_layout = false;
    for (const File& f : files) {
        have.insert(f.path);
        if (starts(f.path, "carsound/engine/") || starts(f.path, "sound_gt/sound/")) beta_layout = true;
    }
    if (!beta_layout) return;
    std::vector<File> aliases;
    auto add = [&](const File& f, std::string alias) {
        if (!have.insert(alias).second) return;
        aliases.push_back(f);
        aliases.back().path = std::move(alias);
    };
    for (const File& f : files) {
        const std::string& p = f.path;
        if (starts(p, "sound_gt/sound/")) add(f, p == "sound_gt/sound/se.inf" ? std::string("sound/gt4se.inf") : "sound/" + p.substr(15));
        else if (starts(p, "sound_gt/spu/")) add(f, "music/" + p.substr(13));
        else if (starts(p, "sound_gt/ads/")) add(f, "bgm/" + p.substr(13));
        else if (starts(p, "carsound/")) add(f, "sound/" + p.substr(9));
    }
    if (aliases.empty()) return;
    LOG_INFO("Sound: %zu files of sound_gt/ and carsound/ are also named as Gran Turismo 4's code reads them (sound/, music/, bgm/)", aliases.size());
    files.insert(files.end(), std::make_move_iterator(aliases.begin()), std::make_move_iterator(aliases.end()));
}

} // namespace gt4r
