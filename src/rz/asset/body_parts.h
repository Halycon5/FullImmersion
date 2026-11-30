// RZ Engine: the parts of a body a marking runs along (P24 Sh1; Milk, 2026-11-11: "a system that creates more detailed
// effects on the player body, such as a fade on the leg between to colors, or the arms, that would allow for much deeper
// customization ... A similar thing can be done with the hair to make it alot better looking."). Every vertex of a body
// knows which part it's on and how far along it (ModelVertex::mark: the part, 1 + its place in Model::part_names, 0 none;
// along, 0 at the part's root to 1 at its tip), worked out once when the model is read (asset/model.cpp's load_model), so
// the skin's shader can fade one colour into another along a leg, an arm, an ear, a tail, a lock of hair
// (render/skin_marks.h, shaders/skin.frag).
//
// avatar.txt's `part` lines say what the parts are (docs/wiki/data-files.md):
//     part leg_l along upperleg_L > lowerleg_L > foot_L > toes_L
//                                 a chain of bones, root first: a node's name as the model has it, or a humanoid bone's
//                                 (leftUpperLeg; "upper leg l" reads the same). A vertex is on the part its strongest
//                                 bone is in (a bone outside every chain: its nearest parent's that is in one, so
//                                 fingers go with the hand), and its place along the chain's length at rest is its
//                                 along; the last bone reaches as far as what it holds does
//     part tail along tailfoxc1 > *
//                                 "*" last: on down the first children to the tip, however many
//     part tail along tailwolfc1 > *
//                                 a name again: another chain of the same part (every tail it can wear, one part)
//     part hair on hair, hair mid, hair under
//                                 by material (as a `pattern` line names them), over any chain: how far along comes with
//                                 the model, its second UV's x (TEXCOORD_1: the lock generator writes each lock's root 0
//                                 to its point 1); a model without one, 0 all over
// A part no `part` line names, a humanoid has of its own (body_parts_default): leg_l, leg_r, arm_l, arm_r, torso, head,
// and tail, ear_l, ear_r where its bones are named so ✎ ("tailfoxc1" off the hips, "earfox1_L" off the head).
#pragma once
#include <string>
#include <vector>

#include "model.h"

namespace rz {

// a `part` line's words after "part" → the rule (false: not one)
bool body_part_parse(const std::string& rest, ModelPartRule* out);
// the file's rules, then a humanoid's own parts for the names the file doesn't use (none without the bones)
std::vector<ModelPartRule> body_parts_default(const Model& m, const std::vector<ModelPartRule>& file = {});
// every vertex's part and along, by those rules, and the model's part_names (no rules: none, every mark 0)
void body_parts_mark(Model* m, const std::vector<ModelPartRule>& rules);
// A vertex's mark[0] holds its part and its piece together (asset/avatar_pieces.h): part + kMarkPieceStride * piece, part
// 0 none, piece 0 none (1 + its place in Model::pieces); shaders/skin.frag reads them the same way
constexpr int kMarkPieceStride = 256;
inline int mark_part(const ModelVertex& v) { return (int)(v.mark[0] + 0.5f) % kMarkPieceStride; }
inline int mark_piece(const ModelVertex& v) { return (int)(v.mark[0] + 0.5f) / kMarkPieceStride; }
inline void mark_set(ModelVertex& v, int part, int piece) { v.mark[0] = (float)(part + kMarkPieceStride * piece); }
// a part's number by its name, as a vertex's mark[0] has it (0: the model has none by that name)
int body_part_id(const Model& m, const std::string& name);
// the body area a part's on, as the customize screen's pages go (Milk, 2026-11-16: by body area): "Head", "Torso",
// "Arms", "Legs" or "Tail", by its name ("ear_l", "arm_r", "leg_l", "tail", "hair" ...; the rest the torso's)
const char* body_part_area(const std::string& name);
// how many vertices each part has ([0]: on none), and the least and most along among a part's
std::vector<int> body_part_counts(const Model& m);
void body_part_reach(const Model& m, int part, float* least, float* most);

}  // namespace rz
