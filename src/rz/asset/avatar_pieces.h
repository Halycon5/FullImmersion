// RZ Engine: a body's pieces, each coloured on its own (Milk, 2026-11-15: "when players go into the color tab, they can
// click onto parts and color them individually ... some that have clearly separated parts visually but that use the
// same color slot. To allow for finer detail, i'd like to make that more fine-grain so players can individually color
// every visual part"; she chose every separately modelled piece, left and right linked until unlinked).
// - A piece is what's modelled apart, a side each: a core, a plate, a ring of a segmented plate, her body plate sets'
//   each piece. tools/avatar numbers them in the model (glTF's `_PIECE` per point: her object's name, its side left
//   out, so a piece's two sides share it); a part with none is one piece a side. Hair, fur, eyes and glass have none
//   (their colours are their zones'). A piece in two colours (its part's two materials: the sleek tail's rings in the
//   joints') is two pieces, the second's key and label naming its material (Milk, 2026-11-16). A cut face plate (asset/avatar_cuts.h) is its plate's piece, whatever's cut.
// - Made as the model's read (asset/model.cpp's load_model), after the cuts: Model::pieces, and each vertex's in its
//   mark[0] (body_parts.h's mark_piece), which shaders/skin.frag reads to colour it by the slot its piece is on.
// - A piece's key (ModelPiece::key) is what a look keeps: its part's name, its number, its side, the same every time the
//   same model is read.
#pragma once
#include <string>

#include "model.h"

namespace rz {

constexpr int kMaxPieces = 1024;  // (the most a body has, as shaders/skin.frag's table holds them ✎)

// Model::pieces made, and every vertex's piece written into its mark (none for a model whose file numbers none and
// that isn't a body: a level's piece) -> how many
int avatar_pieces(Model* m);
// a piece's place in Model::pieces by its key (-1: none)
int avatar_piece_of(const Model& m, const std::string& key);

}  // namespace rz
