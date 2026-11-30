// RZ Engine: a body's pieces, each coloured on its own (Milk, 2026-11-15: "click onto parts and color them
// individually"); see avatar_pieces.h.
#include "avatar_pieces.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <tuple>

#include "avatar_choices.h"
#include "body_parts.h"

namespace rz {

namespace {

std::string lowered(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// a material with no pieces: its zone's colour all over (hair, fur, eyes, glass)
bool unpieced(const std::string& material) {
    const std::string n = lowered(material);
    return !n.rfind("hair", 0) || !n.rfind("fur", 0) || n.find("eye") != std::string::npos || n.find("glass") != std::string::npos;
}

// a vertex's side, by its strongest bone's name: 1 left, 2 right, 0 neither
int side_of(const Model& m, const ModelVertex& v) {
    int most = 0;
    for (int k = 1; k < 4; k++)
        if (v.weights[k] > v.weights[most]) most = k;
    if (v.joints[most] >= m.joints.size()) return 0;
    const std::string n = lowered(m.nodes[(size_t)m.joints[v.joints[most]].node].name);
    if (n.size() > 2 && (n.compare(n.size() - 2, 2, "_l") == 0 || n.compare(n.size() - 2, 2, ".l") == 0) ) return 1;
    if (n.size() > 2 && (n.compare(n.size() - 2, 2, "_r") == 0 || n.compare(n.size() - 2, 2, ".r") == 0)) return 2;
    if (n.find("left") != std::string::npos) return 1;
    if (n.find("right") != std::string::npos) return 2;
    return 0;
}

// a part's name as its pieces know it: its choices left off, and a cut's ", ..." (a face plate's every cut one piece)
std::string piece_base(const std::string& part) {
    std::string b = avatar_part_base(part);
    if (b.empty()) b = part;
    const size_t comma = b.find(", ");
    if (comma != std::string::npos) b = b.substr(0, comma);
    // (a part made a side each, "upper arm core l": its side's said by its bones, so both sides one base)
    if (b.size() > 2 && b[b.size() - 2] == ' ' && (b.back() == 'l' || b.back() == 'r')) b.resize(b.size() - 2);
    return b;
}

// a material's colour: its name, a tip's " tip" left off (the sleek tail's "chassis tip" is its "chassis" fading to its
// tip, the same colour's)
std::string colour_of(const std::string& material) {
    std::string n = lowered(material);
    if (n.size() > 4 && n.compare(n.size() - 4, 4, " tip") == 0) n.resize(n.size() - 4);
    return n;
}

}  // namespace

int avatar_pieces(Model* mp) {
    Model& m = *mp;
    m.pieces.clear();
    const bool numbered = !m.vertex_piece.empty();
    if (numbered) m.vertex_piece.resize(m.vertices.size(), 0);
    // a model with no numbers of its own, and no bones to tell its sides (a level's piece): no pieces
    if (!numbered && m.bone(HumanBone::Hips) < 0) return 0;
    // (a piece is its part's, its number's, its side's and its colour's: a part modelled in one piece with two colours, the
    // sleek tail's rings in the joints' colour on its tail's, is two pieces, each painted on its own; Milk, 2026-11-16:
    // "Every part that has its own slot must take its own paint")
    std::map<std::tuple<std::string, int, int, std::string>, int> made;
    std::map<std::string, std::vector<int>> by_base;  // (each base's pieces' numbers, as met: the labels' order)
    std::map<std::pair<std::string, int>, std::vector<std::string>> colours_of;  // (each base's number's colours, as met)
    std::vector<char> seen(m.vertices.size(), 0);
    std::vector<Vec3> sum;
    std::vector<int> count;
    for (const ModelPart& p : m.parts) {
        const bool none = p.material < 0 || p.material >= (int)m.materials.size() || unpieced(m.materials[(size_t)p.material].name);
        const std::string base = piece_base(p.name);
        const std::string colour = none ? std::string() : colour_of(m.materials[(size_t)p.material].name);
        for (uint32_t i = 0; i < p.index_count; i++) {
            const uint32_t vi = m.indices[p.first_index + i];
            if (vi >= m.vertices.size() || seen[vi]) continue;
            seen[vi] = 1;
            ModelVertex& v = m.vertices[vi];
            const int part = mark_part(v);
            if (none) {
                mark_set(v, part, 0);
                continue;
            }
            const int local = numbered ? (int)m.vertex_piece[vi] : 0, side = side_of(m, v);
            const auto key = std::make_tuple(base, local, side, colour);
            auto it = made.find(key);
            if (it == made.end()) {
                if ((int)m.pieces.size() >= kMaxPieces) {
                    mark_set(v, part, 0);
                    continue;
                }
                ModelPiece pc;
                // (the first colour met keeps the key it always had, so a look painted before keeps its paint; another's
                // key and label say its material's name)
                auto& mats = colours_of[{base, local}];
                if (std::find(mats.begin(), mats.end(), colour) == mats.end()) mats.push_back(colour);
                const bool other_colour = mats.front() != colour;
                pc.key = base + "#" + std::to_string(local) + (other_colour ? "~" + colour : "") + (side == 1 ? "l" : side == 2 ? "r" : "");
                pc.side = side;
                auto& order = by_base[base];
                if (std::find(order.begin(), order.end(), local) == order.end()) order.push_back(local);
                const size_t nth = (size_t)(std::find(order.begin(), order.end(), local) - order.begin());
                pc.label = base + (nth > 0 || numbered ? " " + std::to_string(nth + 1) : "") + (other_colour ? ", " + colour : "") +
                           (side == 1 ? " (left)" : side == 2 ? " (right)" : "");
                it = made.emplace(key, (int)m.pieces.size()).first;
                m.pieces.push_back(pc);
                sum.push_back(Vec3{}), count.push_back(0);
            }
            mark_set(v, part, it->second + 1);
            sum[(size_t)it->second] = sum[(size_t)it->second] + Vec3{v.pos[0], v.pos[1], v.pos[2]};
            count[(size_t)it->second]++;
        }
    }
    for (size_t i = 0; i < m.pieces.size(); i++) m.pieces[i].mid = count[i] ? sum[i] * (1.0f / (float)count[i]) : Vec3{};
    // (a piece's other side: the same base and number, the other side)
    for (const auto& [key, at] : made) {
        if (std::get<2>(key) == 0) continue;
        const auto other = made.find(std::make_tuple(std::get<0>(key), std::get<1>(key), 3 - std::get<2>(key), std::get<3>(key)));
        if (other != made.end()) m.pieces[(size_t)at].mirror = other->second;
    }
    // (a piece down the middle's bones made in two halves, her Paneled chest's A and B: each other's when one's middle is
    // the other's mirrored, the same part's, within a little ✎)
    const float near_enough = 0.02f * std::max(1e-3f, m.max.y - m.min.y);
    for (size_t i = 0; i < m.pieces.size(); i++) {
        ModelPiece& a = m.pieces[i];
        if (a.side != 0 || a.mirror >= 0 || std::fabs(a.mid.x) < near_enough) continue;
        const std::string base = a.key.substr(0, a.key.rfind('#'));
        const auto colour_tag = [](const std::string& k) {
            const size_t t = k.find('~', k.rfind('#'));
            return t == std::string::npos ? std::string() : k.substr(t);
        };
        for (size_t j = 0; j < m.pieces.size(); j++) {
            ModelPiece& b = m.pieces[j];
            if (j == i || b.side != 0 || b.mirror >= 0 || b.key.compare(0, base.size() + 1, base + "#") != 0) continue;
            if (colour_tag(b.key) != colour_tag(a.key)) continue;  // (a colour's half, its own colour's other)
            if (length(Vec3{-b.mid.x, b.mid.y, b.mid.z} - a.mid) < near_enough) {
                a.mirror = (int)j, b.mirror = (int)i;
                break;
            }
        }
    }
    m.vertex_piece.clear();
    m.vertex_piece.shrink_to_fit();
    return (int)m.pieces.size();
}

int avatar_piece_of(const Model& m, const std::string& key) {
    for (size_t i = 0; i < m.pieces.size(); i++)
        if (m.pieces[i].key == key) return (int)i;
    return -1;
}

}  // namespace rz
