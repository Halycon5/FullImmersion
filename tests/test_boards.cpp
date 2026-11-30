// The boards' core: Era's answers made into the bank, tasks grouped, money and times written as people read them.
#include "core/boards.h"
#include <cstdio>
#include <cstring>

using namespace fi;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      ++g_failed;                                                 \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                             \
  } while (0)

static const BoardSection* section(const Board& b, const std::string& start) {
  for (auto& s : b.sections)
    if (s.heading.rfind(start, 0) == 0) return &s;
  return nullptr;
}

static void test_money() {
  CHECK(money(1234.5) == "$1,234.50");
  CHECK(money(-12) == "-$12.00");
  CHECK(money(0.004) == "$0.00");
  CHECK(money(1000000) == "$1,000,000.00");
  CHECK(money(5.5, "CAD") == "5.50 CAD");
}

static void test_times() {
  CHECK(parse_iso("1970-01-01") == 0);
  CHECK(parse_iso("2026-11-30T20:25:00Z") == parse_iso("2026-11-30T12:25:00-08:00"));
  CHECK(parse_iso("2026-11-29T17:55:59.0000000+00:00") > 0);
  CHECK(parse_iso("nonsense") == -1);
  CHECK(iso_utc(parse_iso("2026-11-30T20:25:07Z")) == "2026-11-30T20:25:07Z");
  CHECK(age_text(30) == "just now");
  CHECK(age_text(12 * 60) == "12 min ago");
  CHECK(age_text(3 * 3600 + 5) == "3 h ago");
  CHECK(age_text(3 * 86400) == "3 days ago");
  CHECK(short_date("2026-12-24") == "Dec 24");
}

static void test_merchants() {
  CHECK(tidy_merchant("WITHDRAWAL TRANSFER TO LOAN 0001") == "Transfer to loan 0001");
  CHECK(tidy_merchant("SMITHS FOOD #4370 LAS VEGAS NV LOAN ADVANCE CREDIT CARD") == "Smiths Food");
  CHECK(tidy_merchant("AMAZON MKTPL*5H28J2630 AMZN.COM/BILL WA LOAN ADVANCE CREDIT CARD") == "Amazon Mktpl");
  CHECK(tidy_merchant("Netflix") == "Netflix");
}

// Shaped like Era's own answers (made-up numbers).
static const char* kAccounts = R"({"warnings":["Data from Chase may be out of date — Refresh the connection with x.",
 "Data from Unknown Institution may be out of date \u2014 Refresh it.",
 "8 account(s) are visible; Upgrade to Automate to show them."],
 "accounts":[
  {"name":"CHECKING","institution":"Test CU","type":"Checking","account_mask":"1111",
   "balance":{"current":250.5,"available":200,"currency":"USD"},"balance_as_of":"2026-11-29T17:55:59+00:00",
   "archive":{"archived":false},"simulation_mode":"live"},
  {"name":"SAVINGS","institution":"Test CU","type":"Savings","account_mask":"2222",
   "balance":{"current":0,"currency":"USD"},"archive":{"archived":false},"simulation_mode":"live"},
  {"name":"CARD","institution":"Test CU","type":"CreditCard","account_mask":"3333",
   "balance":{"current":100.25,"currency":"USD"},"archive":{"archived":false},"simulation_mode":"live"},
  {"name":"OLD CARD","institution":"Chase","type":"CreditCard","account_mask":"4444",
   "balance":{"current":900,"currency":"USD"},"archive":{"archived":true}},
  {"name":"HIDDEN","type":"Checking","balance":{"currency":"USD"},"visibility":"user_excluded"},
  {"name":"EMPTY","type":"Savings","balance":{"current":0,"currency":"USD"},"simulation_mode":"live"},
  {"name":"PRACTICE","type":"Brokerage","balance":{"current":5000,"currency":"USD"},"simulation_mode":"paper"}
 ],"as_of":"2026-11-30T20:26:06+00:00"})";

static const char* kRecurring = R"({"recurring":[
  {"merchant":"WITHDRAWAL TRANSFER TO LOAN 0001","estimated_amount":{"amount":50,"currency_code":"USD"},
   "frequency":"irregular","last_seen":"2026-11-22","direction":"outflow","account_name":"CHECKING"},
  {"merchant":"STREAMING CO","estimated_amount":{"amount":9.99,"currency_code":"USD"},"frequency":"monthly",
   "next_expected":"2026-12-24","status":"on_schedule","direction":"outflow","account_name":"CARD"},
  {"merchant":"GYM","estimated_amount":{"amount":20,"currency_code":"USD"},"frequency":"monthly",
   "next_expected":"2026-12-02","status":"late","direction":"outflow"},
  {"merchant":"PAYROLL","estimated_amount":{"amount":900,"currency_code":"USD"},"frequency":"biweekly",
   "direction":"inflow"}],
 "monthly_totals":{"subscriptions":[{"amount":29.99,"currency_code":"USD"}],"bills":[],"income":[]}})";

static const char* kCashflow = R"({"period":{"label":"November 2026"},
 "income":{"total":{"amount":1500,"currency_code":"USD"}},"expense":{"total":{"amount":1200.5,"currency_code":"USD"}}})";

static void test_bank() {
  json::Value a, r, c;
  CHECK(json::parse(kAccounts, a) && json::parse(kRecurring, r) && json::parse(kCashflow, c));
  Board b = bank_from_era(&a, &r, &c);
  CHECK(b.id == "bank" && b.as_of == "2026-11-30T20:26:06+00:00");
  // Warnings: the part for Milk only, and no sales pitch.
  CHECK(b.warnings.size() == 2 && b.warnings[0] == "Data from Chase may be out of date");
  CHECK(b.warnings.size() == 2 && b.warnings[1] == "Data from one of your banks may be out of date");

  auto* bal = section(b, "Balances");
  CHECK(bal && bal->rows.size() == 3);  // not the archived card, the withheld one, or the practice account
  CHECK(b.subtitle == "Balances as of Nov 29");
  if (bal && bal->rows.size() == 3) {
    CHECK(bal->rows[0].label == "Checking \xC2\xB7\xC2\xB7" "1111" && bal->rows[0].value == "$250.50");
    CHECK(bal->rows[0].note == "Test CU, $200.00 available" && bal->rows[0].tone == Tone::Good);
    CHECK(bal->rows[1].value == "$100.25 owed" && bal->rows[1].tone == Tone::Bad);
    CHECK(bal->rows[2].tone == Tone::Dim && bal->rows[2].label == "2 more accounts");  // the empty ones, folded
  }
  auto* all = section(b, "In all");
  CHECK(all && all->rows.size() == 3);
  if (all && all->rows.size() == 3) {
    CHECK(all->rows[0].value == "$250.50");
    CHECK(all->rows[1].value == "$100.25");
    CHECK(all->rows[2].label == "After cards" && all->rows[2].value == "$150.25");
  }
  auto* month = section(b, "November 2026");
  CHECK(month && month->rows.size() == 3 && month->rows[2].value == "$299.50");

  auto* rec = section(b, "Recurring payments");
  CHECK(rec && rec->heading == "Recurring payments, $29.99 a month");
  CHECK(rec && rec->rows.size() == 3);  // not the income
  if (rec && rec->rows.size() == 3) {
    CHECK(rec->rows[0].label == "Gym" && rec->rows[0].tone == Tone::Warn);  // soonest first, and it's late
    CHECK(rec->rows[0].note.find("late") != std::string::npos);
    CHECK(rec->rows[1].value == "$9.99/mo" && rec->rows[1].note.rfind("next Dec 24", 0) == 0);
    CHECK(rec->rows[2].value == "~$50.00" && rec->rows[2].tone == Tone::Dim);
  }
  // Nothing at all still makes a board, just an empty one.
  Board none = bank_from_era(nullptr, nullptr, nullptr);
  CHECK(none.id == "bank" && none.sections.empty());
}

static void test_tasks() {
  json::Value s;
  CHECK(json::parse(R"({"as_of":"2026-11-30T20:00:00Z","source":"Claude",
    "tasks":[{"title":"Build the bank","state":"working","who":"Claude"},
             {"title":"Pick a colour","state":"blocked","detail":"needs your answer"},
             {"title":"Old thing","state":"done"},{"title":"Odd","state":"paused"}]})", s));
  Board b = tasks_board(&s, {{"Claude", "working", "drawing the bank"}}, "2026-11-30T20:30:00Z");
  CHECK(b.as_of == "2026-11-30T20:00:00Z");
  CHECK(b.sections.size() == 5);
  if (b.sections.size() == 5) {
    CHECK(b.sections[0].heading == "In the room now" && b.sections[0].rows[0].value == "Working");
    CHECK(b.sections[1].heading == "Under way" && b.sections[1].rows[0].note == "Claude");
    CHECK(b.sections[2].heading == "Waiting on you" && b.sections[2].rows[0].tone == Tone::Warn);
    CHECK(b.sections[3].heading == "Done lately");
    CHECK(b.sections[4].heading == "Paused");
  }
  Board empty = tasks_board(nullptr, {}, "2026-11-30T20:30:00Z");
  CHECK(empty.sections.size() == 1 && empty.sections[0].rows[0].label == "Nothing under way");
}

static void test_round_trip() {
  Board b;
  b.id = "garden";
  b.title = "Garden \"plots\"";
  b.accent = 0x123ABC;
  b.warnings = {"one"};
  b.sections = {{"Beds", {{"Tomatoes", "3", "by the wall", Tone::Good}, {"Herbs", "", "", Tone::Plain}}}};
  b.place = BoardPlace{1, 2, -3, 90, 1.5f};
  Board c;
  std::string err;
  CHECK(board_from_json(board_to_json(b), c, err));
  CHECK(c.id == "garden" && c.title == b.title && c.accent == 0x123ABC && c.warnings == b.warnings);
  CHECK(c.sections.size() == 1 && c.sections[0].rows.size() == 2 && c.sections[0].rows[0].tone == Tone::Good);
  CHECK(c.place && c.place->z == -3 && c.place->yaw == 90 && c.place->width == 1.5f);
  CHECK(!board_from_json("[1,2]", c, err));
  CHECK(!board_from_json("{}", c, err));
  CHECK(board_from_json(R"({"title":"My Board"})", c, err) && c.id == "my-board");
}

static void test_default_places() {
  BoardPlace bank = default_place("bank", 0), other = default_place("garden", 0);
  CHECK(bank.z < 0 && bank.yaw == 180);
  // Others face the desk: their face points back towards the origin.
  float y = other.yaw * kPi / 180;
  Vec3 face{std::sin(y), 0, -std::cos(y)};
  CHECK(dot(face, normalize(Vec3{-other.x, 0, -other.z})) > 0.999f);
}

int main() {
  test_money();
  test_times();
  test_merchants();
  test_bank();
  test_tasks();
  test_round_trip();
  test_default_places();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
