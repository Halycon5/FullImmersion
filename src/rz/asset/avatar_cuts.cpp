// RZ Engine: an avatar's parts cut into one another as its model's read (Milk, 2026-11-15: "one model for each
// faceplate, and one model for each eye hole, and they would just dynamically cut into whatever faceplate you were
// using"); see avatar_cuts.h.
#include "avatar_cuts.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>

#include "../core/csg.h"
#include "../core/jobs.h"
#include "../core/text.h"
#include "avatar_choices.h"

namespace rz {

namespace {

// a part's triangles as polygons: each corner its vertex's place, normal, uv and marking (and the vertex itself)
std::vector<CsgPoly> polys_of(const Model& m, const std::vector<int>& parts) {
    std::vector<CsgPoly> out;
    for (int pi : parts) {
        const ModelPart& p = m.parts[(size_t)pi];
        for (uint32_t i = 0; i + 2 < p.index_count; i += 3) {
            CsgPoly q;
            q.tag = pi;
            for (int k = 0; k < 3; k++) {
                const uint32_t vi = m.indices[p.first_index + i + (uint32_t)k];
                const ModelVertex& v = m.vertices[vi];
                CsgCorner c;
                c.pos = {v.pos[0], v.pos[1], v.pos[2]}, c.normal = {v.normal[0], v.normal[1], v.normal[2]};
                c.extra[0] = v.uv[0], c.extra[1] = v.uv[1], c.extra[2] = v.mark[0], c.extra[3] = v.mark[1];
                c.ref = (int)vi;
                q.corners.push_back(c);
            }
            out.push_back(std::move(q));
        }
    }
    return out;
}

std::string clauses_text(const std::vector<AvatarSpecClause>& cl) {
    std::string s;
    for (const AvatarSpecClause& c : cl) {
        if (!s.empty()) s += " & ";
        s += c.choice + " =";
        for (size_t o = 0; o < c.options.size(); o++) s += (o ? " | " : " ") + c.options[o];
    }
    return s;
}

// the polygons as one part a material: a corner that's its vertex as it was, that vertex; else a new one (shared within
// the part where it's the same)
void append(Model* m, const std::string& name, const std::vector<CsgPoly>& polys, const std::vector<int>& order) {
    for (int tag : order) {
        ModelPart part;
        part.name = name, part.material = m->parts[(size_t)tag].material;
        part.first_index = (uint32_t)m->indices.size();
        std::map<std::tuple<float, float, float, float, float, float, float, float>, uint32_t> made;
        for (const CsgPoly& q : polys) {
            if (q.tag != tag) continue;
            std::vector<uint32_t> ids;
            for (const CsgCorner& c : q.corners) {
                const ModelVertex& was = m->vertices[(size_t)c.ref];
                if (was.pos[0] == c.pos.x && was.pos[1] == c.pos.y && was.pos[2] == c.pos.z && was.normal[0] == c.normal.x &&
                    was.normal[1] == c.normal.y && was.normal[2] == c.normal.z) {
                    ids.push_back((uint32_t)c.ref);
                    continue;
                }
                const auto key = std::make_tuple(c.pos.x, c.pos.y, c.pos.z, c.normal.x, c.normal.y, c.normal.z, c.extra[0], c.extra[1]);
                auto it = made.find(key);
                if (it == made.end()) {
                    ModelVertex v = was;  // (its joints and weights: the nearest corner's)
                    v.pos[0] = c.pos.x, v.pos[1] = c.pos.y, v.pos[2] = c.pos.z;
                    v.normal[0] = c.normal.x, v.normal[1] = c.normal.y, v.normal[2] = c.normal.z;
                    v.uv[0] = c.extra[0], v.uv[1] = c.extra[1], v.mark[0] = c.extra[2], v.mark[1] = c.extra[3];
                    it = made.emplace(key, (uint32_t)m->vertices.size()).first;
                    m->vertices.push_back(v);
                    if (!m->vertex_piece.empty()) m->vertex_piece.push_back(m->vertex_piece[(size_t)c.ref]);  // (its piece too)
                }
                ids.push_back(it->second);
            }
            for (size_t k = 1; k + 1 < ids.size(); k++) {
                if (ids[0] == ids[k] || ids[k] == ids[k + 1] || ids[0] == ids[k + 1]) continue;
                m->indices.push_back(ids[0]), m->indices.push_back(ids[k]), m->indices.push_back(ids[k + 1]);
            }
        }
        part.index_count = (uint32_t)m->indices.size() - part.first_index;
        if (part.index_count) m->parts.push_back(part);
    }
}

}  // namespace

bool avatar_cutter_name(const std::string& part_name, std::string* cuts, std::string* own) {
    const std::string base = avatar_part_base(part_name);
    const size_t colon = base.find(':');
    if (!starts_with(lower(base), "cut ") || colon == std::string::npos) return false;
    *cuts = lower(trim(base.substr(4, colon - 4)));
    *own = trim(base.substr(colon + 1));
    return !cuts->empty();
}

std::vector<AvatarCutName> avatar_cut_names(const std::vector<std::string>& names) {
    std::vector<std::pair<std::string, std::pair<std::string, std::string>>> cutters;  // (its name; what it cuts, its own name)
    for (const std::string& n : names) {
        std::string cuts, own;
        if (avatar_cutter_name(n, &cuts, &own)) cutters.push_back({n, {cuts, own}});
    }
    std::vector<AvatarCutName> out;
    for (const std::string& n : names) {
        std::string cuts, own;
        if (avatar_cutter_name(n, &cuts, &own)) continue;
        for (const auto& [cname, c] : cutters) {
            if (!starts_with(lower(avatar_part_base(n)), c.first.c_str())) continue;
            std::vector<AvatarSpecClause> cl = avatar_part_spec(n);
            for (const AvatarSpecClause& k : avatar_part_spec(cname)) cl.push_back(k);
            out.push_back({avatar_part_base(n) + ", " + c.second + " [" + clauses_text(cl) + "]", n, cname});
        }
    }
    return out;
}

std::vector<std::string> avatar_names_once_cut(const std::vector<std::string>& names) {
    std::vector<std::string> out, made, cut;
    for (const AvatarCutName& c : avatar_cut_names(names)) made.push_back(c.name), cut.push_back(c.part), cut.push_back(c.cutter);
    for (const std::string& n : names)
        if (std::find(cut.begin(), cut.end(), n) == cut.end()) out.push_back(n);
    out.insert(out.end(), made.begin(), made.end());
    return out;
}

int avatar_cut_parts(Model* m) {
    // the parts by name (a part of several materials is several, one name), in order
    std::vector<std::string> names;
    std::map<std::string, std::vector<int>> of;
    for (size_t i = 0; i < m->parts.size(); i++) {
        auto& v = of[m->parts[i].name];
        if (v.empty()) names.push_back(m->parts[i].name);
        v.push_back((int)i);
    }
    struct Cutter {
        std::string name, cuts, own;
        std::vector<std::vector<CsgPoly>> pieces;
    };
    std::vector<Cutter> cutters;
    for (const std::string& n : names) {
        Cutter c;
        if (!avatar_cutter_name(n, &c.cuts, &c.own)) continue;
        c.name = n;
        c.pieces = csg_pieces(polys_of(*m, of[n]));
        cutters.push_back(std::move(c));
    }
    m->cutters.clear();
    for (const Cutter& c : cutters) m->cutters.push_back({lower(c.own), c.pieces});  // (kept: asset/plate_seams.h)
    if (cutters.empty()) return 0;
    // each part a cutter cuts, with each cutter: a job each (avatar_cut_names: what each makes, in order)
    struct Job {
        std::string part, made;
        const Cutter* cutter;
        std::vector<CsgPoly> got;
    };
    std::vector<Job> jobs;
    std::vector<std::string> cut_parts;
    for (const AvatarCutName& cn : avatar_cut_names(names)) {
        const Cutter* c = nullptr;
        for (const Cutter& k : cutters)
            if (k.name == cn.cutter) c = &k;
        jobs.push_back({cn.part, cn.name, c, {}});
        if (std::find(cut_parts.begin(), cut_parts.end(), cn.part) == cut_parts.end()) cut_parts.push_back(cn.part);
    }
    std::map<std::string, std::vector<CsgPoly>> source;
    for (const std::string& n : cut_parts) source[n] = polys_of(*m, of[n]);
    parallel_for((int)jobs.size(), [&](int j) {
        Job& job = jobs[(size_t)j];
        job.got = source.at(job.part);
        for (const std::vector<CsgPoly>& piece : job.cutter->pieces) job.got = csg_subtract(job.got, piece);
    });
    // the made parts, in order; then the cutters and what they cut taken out of the parts
    for (const Job& job : jobs) {
        std::vector<int> order = of[job.part];
        for (int t : of[job.cutter->name]) order.push_back(t);
        append(m, job.made, job.got, order);
    }
    std::vector<ModelPart> kept;
    for (const ModelPart& p : m->parts) {
        std::string cuts, own;
        if (avatar_cutter_name(p.name, &cuts, &own) || std::find(cut_parts.begin(), cut_parts.end(), p.name) != cut_parts.end()) continue;
        kept.push_back(p);
    }
    m->parts = std::move(kept);
    return (int)jobs.size();
}

}  // namespace rz
