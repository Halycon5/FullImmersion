// RZ Engine: an avatar's choices (asset/avatar_choices.h)
#include "avatar_choices.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#include "../core/rng.h"
#include "../core/text.h"
#include "avatar_cuts.h"

namespace rz {

namespace {
std::string trimmed(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}
bool same(const std::string& a, const std::string& b) {  // (case aside)
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
    return true;
}
std::vector<std::string> split(const std::string& s, char sep) {  // (each piece trimmed; empty ones dropped)
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string piece;
    while (std::getline(ss, piece, sep)) {
        piece = trimmed(piece);
        if (!piece.empty()) out.push_back(piece);
    }
    return out;
}
// (where a part's name has its choices: in its last [...], or the whole name if it has an = and no [)
bool spec_span(const std::string& name, size_t* from, size_t* to) {
    const size_t open = name.rfind('[');
    if (open != std::string::npos) {
        const size_t close = name.find(']', open);
        if (close == std::string::npos || name.find('=', open) > close) return false;
        *from = open + 1, *to = close;
        return true;
    }
    if (name.find('=') == std::string::npos) return false;
    *from = 0, *to = name.size();
    return true;
}
}  // namespace

std::vector<AvatarSpecClause> avatar_part_spec(const std::string& name) {
    std::vector<AvatarSpecClause> out;
    size_t from = 0, to = 0;
    if (!spec_span(name, &from, &to)) return out;
    for (const std::string& clause : split(name.substr(from, to - from), '&')) {
        const size_t eq = clause.find('=');
        if (eq == std::string::npos) continue;
        AvatarSpecClause c;
        c.choice = trimmed(clause.substr(0, eq));
        c.options = split(clause.substr(eq + 1), '|');
        if (!c.choice.empty() && !c.options.empty()) out.push_back(c);
    }
    return out;
}

std::string avatar_part_base(const std::string& name) {
    size_t from = 0, to = 0;
    if (!spec_span(name, &from, &to)) return name;
    return from == 0 ? std::string() : trimmed(name.substr(0, from - 1));
}

AvatarRules avatar_rules_parse(const std::string& text) {
    AvatarRules r;
    std::stringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        line = trimmed(line);
        if (line.empty() || line[0] == '#') continue;
        const size_t sp = line.find_first_of(" \t");
        if (sp == std::string::npos) continue;
        const std::string key = line.substr(0, sp), rest = trimmed(line.substr(sp + 1));
        if (key == "none") {
            for (const std::string& c : split(rest, ',')) r.none.push_back(c);
        } else if (key == "gibs") {
            // gibs <blow>: its body comes apart from a killing blow this many of its whole healths (game/gibs.h)
            r.gibs = std::max(0.0f, std::strtof(rest.c_str(), nullptr));
        } else if (key == "pattern" || key == "paint") {
            // pattern <Choice> on <material>, <material> = <Label> <texture> [scale] | ... (paint: the same, its own colour)
            const size_t eq = rest.find('='), on = rest.find(" on ");
            if (eq == std::string::npos || on == std::string::npos || on > eq) continue;
            AvatarPattern pt;
            pt.paint = key == "paint";
            pt.choice = trimmed(rest.substr(0, on));
            pt.materials = split(rest.substr(on + 4, eq - on - 4), ',');
            for (const std::string& opt : split(rest.substr(eq + 1), '|')) {
                std::vector<std::string> w;
                std::stringstream ws(opt);
                for (std::string x; ws >> x;) w.push_back(x);
                AvatarPatternOption o;
                if (w.size() >= 3) {
                    char* end = nullptr;
                    const float sc = std::strtof(w.back().c_str(), &end);
                    if (end && *end == 0 && sc > 0) o.scale = sc, w.pop_back();
                }
                if (w.size() < 2) continue;
                o.texture = w.back();
                w.pop_back();
                for (const std::string& x : w) o.label += (o.label.empty() ? "" : " ") + x;
                pt.options.push_back(o);
            }
            if (!pt.choice.empty() && !pt.materials.empty() && !pt.options.empty()) r.patterns.push_back(pt);
        } else if (key == "colour") {
            // colour <Choice> on <material> [share], ... = <Label> [<r> <g> <b> | @<name>] | ...
            const size_t eq = rest.find('='), on = rest.find(" on ");
            if (eq == std::string::npos || on == std::string::npos || on > eq) continue;
            AvatarColour cl;
            cl.choice = trimmed(rest.substr(0, on));
            for (const std::string& mat : split(rest.substr(on + 4, eq - on - 4), ',')) {
                const size_t last = mat.find_last_of(' ');
                float share = 1;
                if (last != std::string::npos && parse_float(mat.substr(last + 1), &share)) cl.materials.emplace_back(trimmed(mat.substr(0, last)), share);
                else cl.materials.emplace_back(mat, 1.0f);
            }
            for (const std::string& opt : split(rest.substr(eq + 1), '|')) {
                std::vector<std::string> w;
                std::stringstream ws(opt);
                for (std::string x; ws >> x;) w.push_back(x);
                AvatarColourOption o;
                float c[3];
                if (w.size() >= 2 && w.back().size() > 1 && w.back()[0] == '@') {
                    o.own = false, o.named = w.back().substr(1);
                    w.pop_back();
                } else if (w.size() >= 4 && parse_float(w[w.size() - 3], &c[0]) && parse_float(w[w.size() - 2], &c[1]) && parse_float(w[w.size() - 1], &c[2])) {
                    o.own = false, o.rgb = Vec3{c[0], c[1], c[2]};
                    w.resize(w.size() - 3);
                }
                for (const std::string& x : w) o.label += (o.label.empty() ? "" : " ") + x;
                if (!o.label.empty()) cl.options.push_back(o);
            }
            if (!cl.choice.empty() && !cl.materials.empty() && !cl.options.empty()) r.colours.push_back(cl);
        } else if (key == "spot") {
            // spot <name> <x y z> <out x y z> <size> [<up x y z>]
            std::vector<std::string> w;
            std::stringstream ws(rest);
            for (std::string x; ws >> x;) w.push_back(x);
            float f[10] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0};
            const size_t nums = w.size() >= 11 ? 10 : 7;
            bool ok = w.size() >= 8;
            for (size_t k = 0; ok && k < nums; k++) ok = parse_float(w[k + 1], &f[k]);
            const Vec3 out{f[3], f[4], f[5]}, up{f[7], f[8], f[9]};
            if (!ok || length(out) < 1e-6f || !(f[6] > 0) || length(cross(out, up)) < 1e-6f) continue;
            r.spots.push_back(AvatarSpot{w[0], Vec3{f[0], f[1], f[2]}, normalize(out), normalize(up), f[6]});
        } else if (key == "decal") {
            // decal <Choice> at <spot>, <spot> = <Label> <picture> [<r> <g> <b>] | ...
            const size_t eq = rest.find('='), at = rest.find(" at ");
            if (eq == std::string::npos || at == std::string::npos || at > eq) continue;
            AvatarDecal d;
            d.choice = trimmed(rest.substr(0, at));
            d.spots = split(rest.substr(at + 4, eq - at - 4), ',');
            for (const std::string& opt : split(rest.substr(eq + 1), '|')) {
                std::vector<std::string> w;
                std::stringstream ws(opt);
                for (std::string x; ws >> x;) w.push_back(x);
                AvatarDecalOption o;
                float c[3];
                if (w.size() >= 5 && parse_float(w[w.size() - 3], &c[0]) && parse_float(w[w.size() - 2], &c[1]) && parse_float(w[w.size() - 1], &c[2])) {
                    o.tint = Vec3{c[0], c[1], c[2]};
                    w.resize(w.size() - 3);
                }
                if (w.size() < 2) continue;
                o.image = w.back();
                w.pop_back();
                for (const std::string& x : w) o.label += (o.label.empty() ? "" : " ") + x;
                d.options.push_back(o);
            }
            if (!d.choice.empty() && !d.spots.empty() && !d.options.empty()) r.decals.push_back(d);
        } else if (key == "npc" || key == "group") {
            const size_t eq = rest.find('=');
            if (eq == std::string::npos) continue;
            const std::string name = trimmed(rest.substr(0, eq));
            if (name.empty()) continue;
            if (key == "npc") r.npc.emplace_back(name, split(rest.substr(eq + 1), '|'));
            else r.groups.push_back(AvatarGroup{name, split(rest.substr(eq + 1), ',')});
        }
    }
    return r;
}

const AvatarRules& avatar_rules(const AvatarPack& pack) {
    static std::map<std::string, AvatarRules> read;  // (by folder)
    const auto it = read.find(pack.dir);
    if (it != read.end()) return it->second;
    std::string text;
    if (!pack.dir.empty()) read_text_file(pack.dir + "avatar.txt", &text);
    return read.emplace(pack.dir, avatar_rules_parse(text)).first->second;
}

void avatar_choices_extend(const Model& m, AvatarPack* pack, const AvatarRules& rules) {
    std::unordered_set<std::string> seen;  // (a part of several materials is several parts of one name)
    // (its parts as the file has them once cut, read or not (only the pieces worn are: asset/avatar_load.h), in that
    // order, so an option is the same option however much of the model's read; then any it was given since (armour))
    std::vector<std::string> names = m.file_parts.empty() ? std::vector<std::string>{} : avatar_names_once_cut(m.file_parts);
    for (const ModelPart& p : m.parts)
        if (std::find(names.begin(), names.end(), p.name) == names.end()) names.push_back(p.name);
    for (const std::string& pname : names) {
        const ModelPart p{pname};
        if (!seen.insert(p.name).second) continue;
        for (const AvatarSpecClause& cl : avatar_part_spec(p.name)) {
            size_t ci = 0;
            while (ci < pack->choices.size() && !same(pack->choices[ci].name, cl.choice)) ci++;
            if (ci == pack->choices.size()) {
                AvatarChoice c;
                c.name = cl.choice;
                pack->choices.push_back(c);
            }
            AvatarChoice& c = pack->choices[ci];
            for (const std::string& opt : cl.options) {
                size_t o = 0;
                while (o < c.labels.size() && !same(c.labels[o], opt)) o++;
                if (o == c.labels.size()) c.labels.push_back(opt), c.parts.emplace_back();
                if (std::find(c.parts[o].begin(), c.parts[o].end(), p.name) == c.parts[o].end()) c.parts[o].push_back(p.name);
            }
        }
    }
    // (a pattern's choice: None first, then its options, after any the pack's own choice line has)
    for (const AvatarPattern& pt : rules.patterns) {
        size_t ci = 0;
        while (ci < pack->choices.size() && !same(pack->choices[ci].name, pt.choice)) ci++;
        if (ci == pack->choices.size()) {
            AvatarChoice c;
            c.name = pt.choice;
            c.labels.push_back("None"), c.parts.emplace_back();
            pack->choices.push_back(c);
        }
        AvatarChoice& c = pack->choices[ci];
        for (const AvatarPatternOption& o : pt.options) {
            bool has = false;
            for (const std::string& l : c.labels) has = has || same(l, o.label);
            if (!has) c.labels.push_back(o.label), c.parts.emplace_back();
        }
    }
    // (a decal's choice: None first, then its options, as a pattern's)
    for (const AvatarDecal& d : rules.decals) {
        size_t ci = 0;
        while (ci < pack->choices.size() && !same(pack->choices[ci].name, d.choice)) ci++;
        if (ci == pack->choices.size()) {
            AvatarChoice c;
            c.name = d.choice;
            c.labels.push_back("None"), c.parts.emplace_back();
            pack->choices.push_back(c);
        }
        AvatarChoice& c = pack->choices[ci];
        for (const AvatarDecalOption& o : d.options) {
            bool has = false;
            for (const std::string& l : c.labels) has = has || same(l, o.label);
            if (!has) c.labels.push_back(o.label), c.parts.emplace_back();
        }
    }
    // (a colour's choice: its options, in order, the model's own first as the line has it)
    for (const AvatarColour& cl : rules.colours) {
        size_t ci = 0;
        while (ci < pack->choices.size() && !same(pack->choices[ci].name, cl.choice)) ci++;
        if (ci == pack->choices.size()) {
            AvatarChoice c;
            c.name = cl.choice;
            pack->choices.push_back(c);
        }
        AvatarChoice& c = pack->choices[ci];
        for (const AvatarColourOption& o : cl.options) {
            bool has = false;
            for (const std::string& l : c.labels) has = has || same(l, o.label);
            if (!has) c.labels.push_back(o.label), c.parts.emplace_back();
        }
    }
    for (const std::string& n : rules.none)
        for (AvatarChoice& c : pack->choices) {
            if (!same(c.name, n)) continue;
            bool has = false;
            for (const std::string& l : c.labels) has = has || same(l, "None");
            if (!has) c.labels.push_back("None"), c.parts.emplace_back();
        }
}

void avatar_choices_extend(const Model& m, AvatarPack* pack) { avatar_choices_extend(m, pack, avatar_rules(*pack)); }

std::vector<int> avatar_picks(const AvatarPack& pack, const std::vector<std::pair<std::string, int>>& worn) {
    std::vector<int> out;
    out.reserve(pack.choices.size());
    for (const AvatarChoice& c : pack.choices) {
        int pick = 0;
        for (const auto& w : worn)
            if (w.first == c.name) {
                pick = w.second;
                break;
            }
        out.push_back(std::clamp(pick, 0, std::max(0, (int)c.parts.size() - 1)));
    }
    return out;
}

std::vector<int> avatar_npc_picks(const AvatarPack& pack, const AvatarRules& rules, const std::function<float()>& rand01) {
    std::vector<int> out;
    out.reserve(pack.choices.size());
    for (const AvatarChoice& c : pack.choices) {
        std::vector<int> may;
        for (const auto& line : rules.npc) {
            if (!same(line.first, c.name)) continue;
            for (const std::string& lab : line.second)
                for (size_t o = 0; o < c.labels.size(); o++)
                    if (lab == "*" || same(c.labels[o], lab)) may.push_back((int)o);  // (named twice: twice as likely)
        }
        if (may.empty())
            for (size_t o = 0; o < c.labels.size(); o++) may.push_back((int)o);
        int pick = may.empty() ? 0 : may[0];
        if (rand01 && may.size() > 1) pick = may[std::min(may.size() - 1, (size_t)(std::max(0.0f, rand01()) * (float)may.size()))];
        out.push_back(pick);
    }
    return out;
}

std::string avatar_npc_roll(const AvatarRules& rules, const std::string& name, const std::function<float()>& rand01) {
    for (const auto& line : rules.npc) {
        if (!same(line.first, name) || line.second.empty()) continue;
        const size_t n = line.second.size();
        const size_t k = rand01 ? std::min(n - 1, (size_t)(std::max(0.0f, rand01()) * (float)n)) : 0;
        return same(line.second[k], "none") ? std::string() : line.second[k];
    }
    return {};
}

bool avatar_new_look(const AvatarPack& pack, const AvatarRules& rules, uint32_t seed, std::vector<std::pair<std::string, int>>* worn) {
    if (!worn || !worn->empty() || pack.choices.empty()) return false;
    uint32_t s = stir_seed(seed) | 1u;  // (xorshift: never 0)
    const std::vector<int> picks = avatar_npc_picks(pack, rules, [&s] { return (float)(xorshift32(s) & 0xffffffu) / 16777216.0f; });
    for (size_t i = 0; i < pack.choices.size() && i < picks.size(); i++) worn->emplace_back(pack.choices[i].name, picks[i]);
    return true;
}

namespace {
// (a part whose material's name says glass)
bool glass_material(const Model& m, const ModelPart& p) {
    if (p.material < 0 || (size_t)p.material >= m.materials.size()) return false;
    std::string mt = m.materials[(size_t)p.material].name;
    for (char& ch : mt) ch = (char)std::tolower((unsigned char)ch);
    return mt.find("glass") != std::string::npos;
}
}  // namespace

namespace {
// (each part, shown or not by the picks alone)
// (each name, shown or not by what each choice may wear: of its options, `allowed`'s for it, its first if none)
std::vector<bool> picked_names(const std::vector<std::string>& names, const AvatarPack& pack, const std::vector<std::vector<int>>& allowed) {
    std::vector<bool> shown(names.size(), true);
    std::unordered_map<std::string, std::vector<size_t>> named;  // (each name's parts)
    for (size_t i = 0; i < names.size(); i++) named[names[i]].push_back(i);
    std::vector<char> worn(names.size(), 0), picked;
    for (size_t ci = 0; ci < pack.choices.size(); ci++) {
        const AvatarChoice& c = pack.choices[ci];
        if (c.parts.empty()) continue;
        picked.assign(c.parts.size(), 0);
        if (ci < allowed.size())
            for (int o : allowed[ci]) picked[(size_t)std::clamp(o, 0, (int)c.parts.size() - 1)] = 1;
        if (ci >= allowed.size() || allowed[ci].empty()) picked[0] = 1;
        // (of the parts this choice names: hidden unless an option picked names them too)
        std::fill(worn.begin(), worn.end(), char(0));
        for (size_t o = 0; o < c.parts.size(); o++) {
            if (!picked[o]) continue;
            for (const std::string& name : c.parts[o]) {
                const auto it = named.find(name);
                if (it != named.end())
                    for (size_t i : it->second) worn[i] = 1;
            }
        }
        for (size_t o = 0; o < c.parts.size(); o++) {
            if (picked[o]) continue;
            for (const std::string& name : c.parts[o]) {
                const auto it = named.find(name);
                if (it != named.end())
                    for (size_t i : it->second)
                        if (!worn[i]) shown[i] = false;
            }
        }
    }
    return shown;
}

std::vector<bool> picked_parts(const Model& m, const AvatarPack& pack, const std::vector<int>& picks) {
    std::vector<std::string> names;
    names.reserve(m.parts.size());
    for (const ModelPart& p : m.parts) names.push_back(p.name);
    std::vector<std::vector<int>> allowed;
    allowed.reserve(picks.size());
    for (int p : picks) allowed.push_back({p});
    return picked_names(names, pack, allowed);
}
}  // namespace

std::vector<bool> avatar_parts_shown(const Model& m, const AvatarPack& pack, const std::vector<int>& picks) {
    std::vector<bool> shown = picked_parts(m, pack, picks);
    // (the forge's own: the bare head and neck the armour forge builds on, never worn: game/armor_forge.cpp)
    for (size_t i = 0; i < m.parts.size(); i++)
        if (!m.parts[i].name.rfind("forge ", 0)) shown[i] = false;
    // (its plates as a look's seams cut them: shown only for that look, app/body_seams.cpp)
    for (size_t i = 0; i < m.parts.size(); i++)
        if (!m.parts[i].name.rfind("seams: ", 0)) shown[i] = false;
    // (its glass, the eyes' lenses: drawn as glass, after everything solid, never solid)
    for (size_t i = 0; i < m.parts.size(); i++)
        if (glass_material(m, m.parts[i])) shown[i] = false;
    return shown;
}

std::vector<std::vector<int>> avatar_npc_allowed(const AvatarPack& pack, const AvatarRules& rules) {
    std::vector<std::vector<int>> out;
    for (const AvatarChoice& c : pack.choices) {
        std::vector<int> may;
        for (const auto& line : rules.npc) {
            if (!same(line.first, c.name)) continue;
            for (const std::string& lab : line.second)
                for (size_t o = 0; o < c.labels.size(); o++)
                    if ((lab == "*" || same(c.labels[o], lab)) && std::find(may.begin(), may.end(), (int)o) == may.end()) may.push_back((int)o);
        }
        if (may.empty())
            for (size_t o = 0; o < c.labels.size(); o++) may.push_back((int)o);
        out.push_back(may);
    }
    return out;
}

std::unordered_set<std::string> avatar_parts_to_read(const std::vector<std::string>& file_parts, const AvatarPack& pack,
                                                     const std::vector<std::vector<int>>& allowed) {
    // (the parts it'll have once read and cut: those shown for what may be worn; a cut one, its part and its cutter)
    const std::vector<std::string> whole = avatar_names_once_cut(file_parts);
    std::unordered_map<std::string, std::pair<std::string, std::string>> made;
    for (const AvatarCutName& c : avatar_cut_names(file_parts)) made[c.name] = {c.part, c.cutter};
    const std::vector<bool> shown = picked_names(whole, pack, allowed);
    std::unordered_set<std::string> out;
    for (size_t i = 0; i < whole.size(); i++) {
        if (!shown[i]) continue;
        const auto it = made.find(whole[i]);
        if (it == made.end()) out.insert(whole[i]);
        else out.insert(it->second.first), out.insert(it->second.second);
    }
    return out;
}

bool avatar_look_unread(const Model& m, const AvatarPack& pack, const std::vector<int>& picks) {
    if (m.unread_parts.empty()) return false;
    std::vector<std::vector<int>> allowed;
    for (int p : picks) allowed.push_back({p});
    for (bool s : picked_names(m.unread_parts, pack, allowed))
        if (s) return true;
    return false;
}

std::vector<bool> avatar_glass_parts(const Model& m) {
    std::vector<bool> out(m.parts.size(), false);
    for (size_t i = 0; i < m.parts.size(); i++) out[i] = glass_material(m, m.parts[i]);
    return out;
}

std::vector<bool> avatar_glass_parts(const Model& m, const AvatarPack& pack, const std::vector<int>& picks) {
    std::vector<bool> out = picked_parts(m, pack, picks);
    for (size_t i = 0; i < m.parts.size(); i++) out[i] = out[i] && glass_material(m, m.parts[i]);
    return out;
}

int avatar_eye_part(const Model& m, const std::vector<bool>& shown) {
    for (size_t i = 0; i < m.parts.size(); i++) {
        if (i < shown.size() && !shown[i]) continue;
        const ModelPart& p = m.parts[i];
        std::string nm = avatar_part_base(p.name), mt = p.material >= 0 && (size_t)p.material < m.materials.size() ? m.materials[(size_t)p.material].name : "";
        for (char& ch : nm) ch = (char)std::tolower((unsigned char)ch);
        for (char& ch : mt) ch = (char)std::tolower((unsigned char)ch);
        if (mt.find("glass") != std::string::npos) continue;  // (the lens over it: not its glow)
        if (nm == "eys" || nm.find("eye") != std::string::npos || mt.find("eye") != std::string::npos) return (int)i;
    }
    return -1;
}

bool avatar_material_is(const std::string& material, const std::string& named) {
    if (same(material, named)) return true;
    // (her own colour of it: "plate c0392b", core_kit.py's tri_mats)
    if (material.size() != named.size() + 7 || material[named.size()] != ' ' || !same(material.substr(0, named.size()), named)) return false;
    for (size_t i = named.size() + 1; i < material.size(); i++)
        if (!std::isxdigit((unsigned char)material[i])) return false;
    return true;
}

std::vector<AvatarWear> avatar_wears(const Model& m, const AvatarPack& pack, const AvatarRules& rules, const std::vector<int>& picks) {
    std::vector<AvatarWear> out;
    for (const AvatarPattern& pt : rules.patterns) {
        size_t ci = 0;
        while (ci < pack.choices.size() && !same(pack.choices[ci].name, pt.choice)) ci++;
        if (ci == pack.choices.size() || ci >= picks.size()) continue;
        const AvatarChoice& c = pack.choices[ci];
        const int pick = picks[ci];
        if (pick < 0 || pick >= (int)c.labels.size()) continue;
        const AvatarPatternOption* o = nullptr;
        for (const AvatarPatternOption& x : pt.options)
            if (same(x.label, c.labels[(size_t)pick])) o = &x;
        if (!o) continue;  // (its None)
        for (size_t mi = 0; mi < m.materials.size(); mi++)
            for (const std::string& named : pt.materials)
                if (avatar_material_is(m.materials[mi].name, named)) {
                    // (a material an earlier line had: this one's in its place, as a Dipstick over the plates' pattern)
                    std::erase_if(out, [&](const AvatarWear& w) { return w.material == (int)mi; });
                    out.push_back(AvatarWear{(int)mi, o->texture, o->scale, pt.paint});
                    break;
                }
    }
    return out;
}

std::vector<AvatarTint> avatar_colours(const Model& m, const AvatarPack& pack, const AvatarRules& rules, const std::vector<int>& picks,
                                       const std::function<const Vec3*(const std::string&)>& named, const AvatarZoneColour& zone) {
    std::vector<AvatarTint> out;
    for (const AvatarColour& cl : rules.colours) {
        size_t ci = 0;
        while (ci < pack.choices.size() && !same(pack.choices[ci].name, cl.choice)) ci++;
        if (ci == pack.choices.size() || ci >= picks.size()) continue;
        const AvatarChoice& c = pack.choices[ci];
        const int pick = picks[ci];
        if (pick < 0 || pick >= (int)c.labels.size()) continue;
        const Vec3* z = zone ? zone(cl.choice) : nullptr;  // (P24 D2: the zone on its palette slot)
        const AvatarColourOption* o = nullptr;
        for (const AvatarColourOption& x : cl.options)
            if (same(x.label, c.labels[(size_t)pick])) o = &x;
        if (!z && (!o || o->own)) continue;  // (the model's own; a zone on a slot, the slot's)
        Vec3 rgb = z ? *z : o->rgb;
        if (!z && !o->named.empty()) {
            const Vec3* v = named ? named(o->named) : nullptr;
            if (!v) continue;
            rgb = *v;
        }
        for (size_t mi = 0; mi < m.materials.size(); mi++)
            for (const auto& [mat, share] : cl.materials)
                if (avatar_material_is(m.materials[mi].name, mat)) {
                    std::erase_if(out, [&](const AvatarTint& t) { return t.material == (int)mi; });
                    out.push_back(AvatarTint{(int)mi, rgb * share});
                    break;
                }
    }
    return out;
}

std::vector<std::pair<std::string, const AvatarColourOption*>> avatar_colours_worn(const AvatarPack& pack, const AvatarRules& rules, const std::vector<int>& picks) {
    std::vector<std::pair<std::string, const AvatarColourOption*>> out;
    for (const AvatarColour& cl : rules.colours) {
        const AvatarColourOption* o = nullptr;
        for (size_t ci = 0; ci < pack.choices.size() && ci < picks.size(); ci++) {
            if (!same(pack.choices[ci].name, cl.choice)) continue;
            const AvatarChoice& c = pack.choices[ci];
            if (picks[ci] >= 0 && picks[ci] < (int)c.labels.size())
                for (const AvatarColourOption& x : cl.options)
                    if (same(x.label, c.labels[(size_t)picks[ci]])) o = &x;
            break;
        }
        out.emplace_back(cl.choice, o);
    }
    return out;
}

std::vector<AvatarDecalOn> avatar_decals(const AvatarPack& pack, const AvatarRules& rules, const std::vector<int>& picks,
                                         const std::function<const Vec3*(const std::string&)>& named, const AvatarZoneColour& zone) {
    // (the label worn of a choice: null, none, or not picked)
    auto worn = [&](const std::string& choice) -> const std::string* {
        for (size_t ci = 0; ci < pack.choices.size() && ci < picks.size(); ci++)
            if (same(pack.choices[ci].name, choice)) {
                const AvatarChoice& c = pack.choices[ci];
                return picks[ci] >= 0 && picks[ci] < (int)c.labels.size() ? &c.labels[(size_t)picks[ci]] : nullptr;
            }
        return nullptr;
    };
    // (every decal's tint: a `colour` line on "decals", its option picked; the model's own, none)
    Vec3 all{1, 1, 1};
    for (const AvatarColour& cl : rules.colours) {
        bool on = false;
        for (const auto& [mat, share] : cl.materials) on = on || same(mat, "decals");
        if (const Vec3* z = on && zone ? zone(cl.choice) : nullptr) {  // (P24 D2: the decals' zone on its slot)
            all = *z;
            continue;
        }
        const std::string* label = on ? worn(cl.choice) : nullptr;
        if (!label) continue;
        for (const AvatarColourOption& o : cl.options) {
            if (!same(o.label, *label) || o.own) continue;
            const Vec3* v = o.named.empty() ? &o.rgb : named ? named(o.named) : nullptr;
            if (v) all = *v;
        }
    }
    std::vector<AvatarDecalOn> out;
    for (const AvatarDecal& d : rules.decals) {
        const std::string* label = worn(d.choice);
        if (!label) continue;
        const AvatarDecalOption* o = nullptr;
        for (const AvatarDecalOption& x : d.options)
            if (same(x.label, *label)) o = &x;
        if (!o) continue;  // (its None)
        for (const std::string& name : d.spots)
            for (const AvatarSpot& sp : rules.spots) {
                if (!same(sp.name, name)) continue;
                // (across it: to the right, seen from outside; up it: the spot's up, square to its way out)
                AvatarDecalOn on;
                on.image = o->image;
                on.at = sp.at, on.out = sp.out, on.size = sp.size;
                on.across = normalize(cross(sp.up, sp.out));
                on.up = cross(sp.out, on.across);
                on.tint = Vec3{o->tint.x * all.x, o->tint.y * all.y, o->tint.z * all.z};
                out.push_back(on);
                break;
            }
    }
    return out;
}

std::vector<AvatarPage> avatar_pages(const AvatarPack& pack, const AvatarRules& rules) {
    std::vector<AvatarPage> pages;
    std::vector<char> placed(pack.choices.size(), 0);
    for (const AvatarGroup& g : rules.groups) {
        AvatarPage p;
        p.name = g.name;
        for (const std::string& n : g.choices)
            for (size_t ci = 0; ci < pack.choices.size(); ci++)
                if (!placed[ci] && same(pack.choices[ci].name, n)) p.choices.push_back((int)ci), placed[ci] = 1;
        if (!p.choices.empty()) pages.push_back(p);
    }
    // (with no groups, one page of them all; with groups, a choice in none isn't offered: no "More" (Milk, 2026-11-16:
    // "Remove the 'More' section and every asset not meant for use"))
    if (!pages.empty()) return pages;
    AvatarPage rest;
    for (size_t ci = 0; ci < pack.choices.size(); ci++)
        if (!placed[ci]) rest.choices.push_back((int)ci);
    if (!rest.choices.empty()) pages.push_back(rest);
    return pages;
}

}  // namespace rz
