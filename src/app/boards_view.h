// The boards standing in the city (see core/boards.h for what they show and where their data comes from): read
// from the boards folders every few seconds, painted with GDI into textures, and handed to the renderer as bare
// panels, like the agents' cards. Agents can put up a board of their own through the door (POST /board).
#pragma once
#include "common/desktop.h"
#include "core/agents.h"
#include "core/boards.h"
#include "core/room.h"
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace fi {

class BoardsView {
 public:
  // `dirs`: the folders boards are read from, first wins (agents' boards are saved into the first).
  void init(ID3D11Device* device, std::vector<std::wstring> dirs);
  // Once a frame: reads the folders now and then, and adds each board as a panel and its picture.
  void frame(double now_ms, const std::vector<Agent>& agents, std::vector<Panel>& panels,
             std::vector<ID3D11ShaderResourceView*>& pictures);
  // The door's board routes; nullopt if the request isn't one of them.
  //   GET  /boards                 the boards up now (ids, titles, how old)
  //   POST /board   {id, title, sections, ...}   put up or replace a board (core/boards.h's shape); it is saved
  //                                as <id>.board.json in the first folder, so it's still there next time
  //   POST /unboard {id}           take such a board down
  // The bank and the task board are made from their data only: agents can't replace them.
  std::optional<AgentReply> handle(const AgentRequest& req);
  const std::vector<std::wstring>& dirs() const { return dirs_; }
  // Carried by hand: the boards up last frame (ids and panels, in step), one moved live to a pose, then saved
  // into places.json where it was let go. While one is carried the folders aren't read again.
  const std::vector<std::string>& shown_ids() const { return shown_ids_; }
  const std::vector<Panel>& shown() const { return shown_; }
  void move_live(const std::string& id, Vec3 centre, Vec3 out);
  void let_go(const std::string& id);

 private:
  struct Painted {
    std::string key;  // what it was painted from: repainted when this changes
    winrt::com_ptr<ID3D11Texture2D> tex;
    winrt::com_ptr<ID3D11ShaderResourceView> srv;
    float aspect = 0.5f;
  };
  void reload();
  bool paint(const Board& b, int64_t now_s, Painted& out);
  ID3D11Device* device_ = nullptr;
  std::vector<std::wstring> dirs_;
  std::vector<Board> from_files_;          // the bank, any ready-made boards
  std::optional<json::Value> tasks_snap_;  // tasks.json
  std::map<std::string, Painted> painted_;
  std::map<std::string, BoardPlace> places_;  // places.json: where boards stand, by id
  std::string seen_;  // the folders' files and times when last read
  double next_read_ = 0;
  std::vector<std::string> ids_up_;
  std::vector<std::string> shown_ids_;
  std::vector<Panel> shown_;
  std::string carrying_;
};

}  // namespace fi
