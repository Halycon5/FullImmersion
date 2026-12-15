// Boards: big signs standing in the city that show what's going on beyond the room. The bank shows Milk's
// balances, this month's money in and out, and her recurring payments; the task board shows the work under way.
//
// Where the data comes from (nothing secret is ever in the repo, and the app holds no keys):
//   - A boards folder on her PC: %APPDATA%\FullImmersion\boards, and local\boards in the repo (kept out of git).
//     A scheduled job (a Claude task with her Era Context connector) writes into it:
//       era\accounts.json   the Era accounts list, as Era answered it (accounts__list_financial_accounts)
//       era\recurring.json  the Era recurring payments (transactions__list_recurring_charges, outflow)
//       era\cashflow.json   this month's money in and out (insights__get_cash_flow_summary, month_to_date)
//       finance\bank.json   the whole bank board in board_to_json's shape, built from Claude's Personal Finance;
//                           when present it is used instead of the era\ files
//       tasks.json          {"as_of", "tasks": [{"title", "state", "detail"?, "who"?}]}
//       <id>.board.json     any board ready-made, in the shape board_to_json writes
//       places.json         where boards stand, by id: {"bank": {"x", "y", "z", "yaw", "width"}, ...}
//   - Agents through the door: POST /board {id, title, sections, ...} (a board in that same shape).
// The app reads the folder every few seconds, and shows how old each board's data is, so a board that stopped
// being refreshed says so rather than looking current.
//
// No platform, no GPU: tested on its own.
#pragma once
#include "core/json.h"
#include "core/vec.h"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fi {

enum class Tone { Plain, Good, Bad, Warn, Dim };

struct BoardRow {
  std::string label, value, note;  // note: small text under the label
  Tone tone = Tone::Plain;         // colours the value
};

struct BoardSection {
  std::string heading;
  std::vector<BoardRow> rows;
};

// Where a board stands: its middle in the room's space (metres; the desk is the origin, eyes at y = 0) and the way
// its face looks, in degrees like the camera's yaw (0 looks towards -z, 90 towards +x; 180 looks back at the desk
// from straight ahead).
struct BoardPlace {
  float x = 0, y = 0, z = 0, yaw = 0;
  float width = 2.4f;
};

struct Board {
  std::string id;     // "bank", "tasks", ...
  std::string title;  // "Bank"
  std::string subtitle;
  std::string as_of;   // ISO 8601: when the data was true
  std::string source;  // "Era Context"
  uint32_t accent = 0x7FE0A0;
  std::vector<std::string> warnings;
  std::vector<BoardSection> sections;
  std::optional<BoardPlace> place;
  double stale_after_s = 6 * 3600;  // older data than this is flagged
};

bool board_from_json(const json::Value& v, Board& out, std::string& err);
bool board_from_json(const std::string& text, Board& out, std::string& err);
std::string board_to_json(const Board& b);

// The bank, from Era Context's own answers (any may be null: what's missing is left off the board).
Board bank_from_era(const json::Value* accounts, const json::Value* recurring, const json::Value* cashflow);

// The task board: tasks from a snapshot ({"as_of", "tasks": [...]}, may be null) and the agents in the room now.
struct LiveAgent {
  std::string name, state, says;
};
Board tasks_board(const json::Value* snapshot, const std::vector<LiveAgent>& agents, const std::string& now_iso);

// Money as people write it: "$1,234.56", "-$12.00", "1,234.56 EUR".
std::string money(double amount, const std::string& currency = "USD");
// Seconds since 1970 from ISO 8601 ("2026-11-29T17:55:59.0000000+00:00", "2026-11-30", "...Z"); -1 if unreadable.
int64_t parse_iso(const std::string& s);
std::string iso_utc(int64_t secs);  // "2026-11-30T20:25:00Z"
// "just now", "12 min ago", "3 h ago", "2 days ago".
std::string age_text(int64_t seconds);
// "Nov 30" for a date; empty if unreadable.
std::string short_date(const std::string& iso);
// A bank's shouting merchant line made readable: "WITHDRAWAL TRANSFER TO LOAN 0001" -> "Transfer to loan 0001".
std::string tidy_merchant(const std::string& raw);

// The default spots round the desk, if neither places.json nor the board says: in City 8's neon hall the bank
// hangs on the glass shop's front and the task board on its side, along the street.
BoardPlace default_place(const std::string& id, int index);

}  // namespace fi
