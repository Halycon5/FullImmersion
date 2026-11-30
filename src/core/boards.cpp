#include "core/boards.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace fi {

namespace {

const char* tone_name(Tone t) {
  switch (t) {
    case Tone::Good: return "good";
    case Tone::Bad: return "bad";
    case Tone::Warn: return "warn";
    case Tone::Dim: return "dim";
    default: return "plain";
  }
}
Tone tone_of(const std::string& s) {
  if (s == "good") return Tone::Good;
  if (s == "bad") return Tone::Bad;
  if (s == "warn") return Tone::Warn;
  if (s == "dim") return Tone::Dim;
  return Tone::Plain;
}

uint32_t colour_of(const std::string& s, uint32_t fallback) {
  std::string h = s;
  if (!h.empty() && h[0] == '#') h = h.substr(1);
  if (h.size() != 6) return fallback;
  for (char c : h)
    if (!std::isxdigit((unsigned char)c)) return fallback;
  return uint32_t(std::stoul(h, nullptr, 16));
}

// Days since 1970-01-01 for a civil date (Howard Hinnant's days_from_civil).
int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = unsigned(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + int64_t(doe) - 719468;
}
void civil_from_days(int64_t z, int& y, unsigned& m, unsigned& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = unsigned(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t yy = int64_t(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = int(yy + (m <= 2));
}

const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

std::string upper_first(std::string s) {
  if (!s.empty()) s[0] = char(std::toupper((unsigned char)s[0]));
  return s;
}

// "CHECKING" -> "Checking"; mixed case is left alone.
std::string calm(const std::string& s) {
  bool shouting = std::none_of(s.begin(), s.end(), [](unsigned char c) { return std::islower(c); });
  if (!shouting) return s;
  std::string o;
  bool start = true;
  for (unsigned char c : s) {
    o += char(start ? std::toupper(c) : std::tolower(c));
    start = std::isspace(c) || c == '-' || c == '/';
  }
  return o;
}

double amount_of(const json::Value* v, std::string* currency = nullptr) {  // {"amount", "currency_code"}
  if (!v) return 0;
  if (currency) *currency = v->str("currency_code", "USD");
  return v->num("amount", 0);
}

}  // namespace

std::string money(double amount, const std::string& currency) {
  bool neg = amount < -0.004;
  long long cents = (long long)std::llround(std::fabs(amount) * 100);
  std::string whole = std::to_string(cents / 100);
  std::string grouped;
  for (size_t i = 0; i < whole.size(); ++i) {
    if (i && (whole.size() - i) % 3 == 0) grouped += ',';
    grouped += whole[i];
  }
  char frac[8];
  snprintf(frac, sizeof frac, ".%02lld", cents % 100);
  std::string n = grouped + frac;
  std::string sym = currency == "USD" ? "$" : currency == "EUR" ? "\xE2\x82\xAC" : currency == "GBP" ? "\xC2\xA3" : "";
  if (!sym.empty()) return (neg ? "-" : "") + sym + n;
  return (neg ? "-" : "") + n + (currency.empty() ? "" : " " + currency);
}

int64_t parse_iso(const std::string& s) {
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
  if (std::sscanf(s.c_str(), "%4d-%2d-%2d", &y, &mo, &d) != 3 || mo < 1 || mo > 12 || d < 1 || d > 31) return -1;
  size_t t = s.find_first_of("Tt ", 10);
  int64_t offset = 0;
  if (t != std::string::npos) {
    if (std::sscanf(s.c_str() + t + 1, "%2d:%2d:%2d", &h, &mi, &se) < 2) return -1;
    // The zone: Z, or +hh:mm / -hh:mm after the time.
    size_t z = s.find_first_of("Zz+-", t + 1);
    if (z != std::string::npos && s[z] != 'Z' && s[z] != 'z') {
      int oh = 0, om = 0;
      if (std::sscanf(s.c_str() + z + 1, "%2d:%2d", &oh, &om) >= 1) offset = (oh * 3600 + om * 60) * (s[z] == '-' ? -1 : 1);
    }
  }
  return days_from_civil(y, unsigned(mo), unsigned(d)) * 86400 + h * 3600 + mi * 60 + se - offset;
}

std::string iso_utc(int64_t secs) {
  int64_t days = secs >= 0 ? secs / 86400 : (secs - 86399) / 86400;
  int64_t rem = secs - days * 86400;
  int y;
  unsigned m, d;
  civil_from_days(days, y, m, d);
  char b[32];
  snprintf(b, sizeof b, "%04d-%02u-%02uT%02d:%02d:%02dZ", y, m, d, int(rem / 3600), int(rem / 60 % 60), int(rem % 60));
  return b;
}

std::string age_text(int64_t s) {
  if (s < 90) return "just now";
  if (s < 3600) return std::to_string(s / 60) + " min ago";
  if (s < 48 * 3600) return std::to_string(s / 3600) + " h ago";
  return std::to_string(s / 86400) + " days ago";
}

std::string short_date(const std::string& iso) {
  int y = 0, m = 0, d = 0;
  if (std::sscanf(iso.c_str(), "%4d-%2d-%2d", &y, &m, &d) != 3 || m < 1 || m > 12) return {};
  return std::string(kMonths[m - 1]) + " " + std::to_string(d);
}

std::string tidy_merchant(const std::string& raw) {
  std::string s = " " + raw + " ";
  // Words the bank adds round the payee, not part of who was paid.
  static const char* noise[] = {" LOAN ADVANCE CREDIT CARD ", " WITHDRAWAL DEBIT CARD ", " WITHDRAWAL ", " DEBIT CARD ",
                                " PURCHASE AUTHORIZED ON ", " POS PURCHASE ", " ACH DEBIT "};
  for (const char* n : noise)
    for (size_t at; (at = s.find(n)) != std::string::npos;) s.replace(at, std::char_traits<char>::length(n), " ");
  // A store number ("#4370") and everything after it is the store's address.
  if (size_t hash = s.find(" #"); hash != std::string::npos && hash > 1) s = s.substr(0, hash);
  if (size_t star = s.find('*'); star != std::string::npos && star > 1) s = s.substr(0, star);
  while (!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
  while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
  std::string out;
  for (char c : s)
    if (!(c == ' ' && !out.empty() && out.back() == ' ')) out += c;
  out = calm(out);
  // Only the first word keeps its capital, unless the merchant wrote it mixed itself.
  if (raw.size() && out != raw) {
    std::string lower;
    bool first = true;
    for (unsigned char c : out) {
      lower += char(first ? c : std::tolower(c));
      if (std::isspace(c)) first = false;
    }
    // Keep brand-like short words capitalised (Amazon, Smiths): only lower the joining words.
    std::string res, word;
    auto flush = [&] {
      static const std::set<std::string> small = {"to", "from", "for", "of", "and", "at", "the", "on", "loan"};
      std::string lw = word;
      std::transform(lw.begin(), lw.end(), lw.begin(), [](unsigned char c) { return char(std::tolower(c)); });
      res += (!res.empty() && small.count(lw)) ? lw : word;
      word.clear();
    };
    for (char c : out) {
      if (c == ' ') {
        flush();
        res += ' ';
      } else {
        word += c;
      }
    }
    flush();
    out = res;
  }
  if (out.size() > 34) out = out.substr(0, 33) + "\xE2\x80\xA6";
  return out.empty() ? calm(raw) : out;
}

// --- boards as JSON ---

bool board_from_json(const json::Value& v, Board& b, std::string& err) {
  if (v.kind != json::Value::Kind::Object) return err = "a board is a JSON object", false;
  b = Board{};
  b.id = v.str("id");
  b.title = v.str("title", b.id);
  if (b.id.empty() && b.title.empty()) return err = "a board needs an id or a title", false;
  if (b.id.empty()) {
    for (unsigned char c : b.title) b.id += std::isalnum(c) ? char(std::tolower(c)) : '-';
  }
  b.subtitle = v.str("subtitle");
  b.as_of = v.str("as_of");
  b.source = v.str("source");
  b.accent = colour_of(v.str("accent"), b.accent);
  b.stale_after_s = v.num("stale_after_s", b.stale_after_s);
  if (auto* w = v.get("warnings"); w && w->kind == json::Value::Kind::Array)
    for (auto& x : w->a)
      if (x.kind == json::Value::Kind::String) b.warnings.push_back(x.s);
  if (auto* ss = v.get("sections"); ss && ss->kind == json::Value::Kind::Array) {
    for (auto& s : ss->a) {
      BoardSection sec;
      sec.heading = s.str("heading");
      if (auto* rs = s.get("rows"); rs && rs->kind == json::Value::Kind::Array)
        for (auto& r : rs->a) {
          BoardRow row;
          row.label = r.str("label");
          row.value = r.str("value");
          row.note = r.str("note");
          row.tone = tone_of(r.str("tone"));
          if (sec.rows.size() < 40) sec.rows.push_back(row);
        }
      if (b.sections.size() < 12) b.sections.push_back(sec);
    }
  }
  if (auto* p = v.get("place"); p && p->kind == json::Value::Kind::Object) {
    BoardPlace pl;
    pl.x = float(p->num("x", 0));
    pl.y = float(p->num("y", 0));
    pl.z = float(p->num("z", 0));
    pl.yaw = float(p->num("yaw", 0));
    pl.width = std::clamp(float(p->num("width", pl.width)), 0.3f, 12.0f);
    b.place = pl;
  }
  return true;
}

bool board_from_json(const std::string& text, Board& b, std::string& err) {
  json::Value v;
  if (!json::parse(text, v)) return err = "not JSON", false;
  return board_from_json(v, b, err);
}

std::string board_to_json(const Board& b) {
  using json::quote;
  char acc[8];
  snprintf(acc, sizeof acc, "%06X", b.accent & 0xFFFFFF);
  std::string o = "{\"id\":" + quote(b.id) + ",\"title\":" + quote(b.title);
  if (!b.subtitle.empty()) o += ",\"subtitle\":" + quote(b.subtitle);
  if (!b.as_of.empty()) o += ",\"as_of\":" + quote(b.as_of);
  if (!b.source.empty()) o += ",\"source\":" + quote(b.source);
  o += ",\"accent\":\"#" + std::string(acc) + "\"";
  o += ",\"stale_after_s\":" + json::number(b.stale_after_s);
  o += ",\"warnings\":[";
  for (size_t i = 0; i < b.warnings.size(); ++i) o += (i ? "," : "") + quote(b.warnings[i]);
  o += "],\"sections\":[";
  for (size_t i = 0; i < b.sections.size(); ++i) {
    auto& s = b.sections[i];
    o += std::string(i ? "," : "") + "{\"heading\":" + quote(s.heading) + ",\"rows\":[";
    for (size_t j = 0; j < s.rows.size(); ++j) {
      auto& r = s.rows[j];
      o += std::string(j ? "," : "") + "{\"label\":" + quote(r.label) + ",\"value\":" + quote(r.value);
      if (!r.note.empty()) o += ",\"note\":" + quote(r.note);
      if (r.tone != Tone::Plain) o += ",\"tone\":\"" + std::string(tone_name(r.tone)) + "\"";
      o += "}";
    }
    o += "]}";
  }
  o += "]";
  if (b.place) {
    auto& p = *b.place;
    o += ",\"place\":{\"x\":" + json::number(p.x) + ",\"y\":" + json::number(p.y) + ",\"z\":" + json::number(p.z) +
         ",\"yaw\":" + json::number(p.yaw) + ",\"width\":" + json::number(p.width) + "}";
  }
  return o + "}";
}

// --- the bank ---

Board bank_from_era(const json::Value* accounts, const json::Value* recurring, const json::Value* cashflow) {
  Board b;
  b.id = "bank";
  b.title = "Bank";
  b.source = "Era Context";
  b.accent = 0x7FE0A0;
  b.stale_after_s = 8 * 3600;
  std::set<std::string> warned;
  auto warn_from = [&](const json::Value* v) {
    auto* w = v ? v->get("warnings") : nullptr;
    if (!w || w->kind != json::Value::Kind::Array) return;
    for (auto& x : w->a) {
      std::string s = x.s;
      // Era's warnings carry advice for agents after a dash; the board shows the part for Milk.
      for (const char* cut : {" \xE2\x80\x94 ", " - "})
        if (size_t at = s.find(cut); at != std::string::npos) s = s.substr(0, at);
      if (size_t u = s.find("Unknown Institution"); u != std::string::npos) s.replace(u, 19, "one of your banks");
      if (s.find("Upgrade") != std::string::npos || s.find("plan") != std::string::npos) continue;  // sales, not news
      if (s.size() > 90) s = s.substr(0, 89) + "\xE2\x80\xA6";
      if (warned.insert(s).second && b.warnings.size() < 4) b.warnings.push_back(s);
    }
  };

  // Balances: every account Era shows a current figure for. Archived (stale) ones are left off; an account whose
  // figure is withheld or unreported is left off too (it isn't a zero).
  if (accounts) {
    b.as_of = accounts->str("as_of");
    warn_from(accounts);
    BoardSection sec{"Balances", {}};
    std::map<std::string, double> cash, owed;
    int64_t oldest = -1;
    if (auto* list = accounts->get("accounts"); list && list->kind == json::Value::Kind::Array) {
      for (auto& a : list->a) {
        auto* bal = a.get("balance");
        auto* cur = bal ? bal->get("current") : nullptr;
        auto* ar = a.get("archive");
        bool archived = ar && ar->get("archived") && ar->get("archived")->b;
        if (!cur || cur->kind != json::Value::Kind::Number || archived) continue;
        if (a.str("simulation_mode", "live") != "live") continue;
        std::string ccy = bal->str("currency", "USD");
        std::string type = a.str("type");
        bool card = type == "CreditCard" || type == "Loan" || type == "LineOfCredit";
        double v = cur->n;
        BoardRow r;
        r.label = calm(a.str("name"));
        std::string mask = a.str("account_mask");
        if (!mask.empty()) r.label += " \xC2\xB7\xC2\xB7" + mask;
        r.note = a.str("institution");
        if (r.note == "Unknown Institution") r.note.clear();
        if (auto* av = bal->get("available"); av && av->kind == json::Value::Kind::Number && !card &&
                                               std::fabs(av->n - v) > 0.005)
          r.note += (r.note.empty() ? "" : ", ") + money(av->n, ccy) + " available";
        int64_t at = parse_iso(a.str("balance_as_of"));
        if (at > 0 && std::fabs(v) > 0.005 && (oldest < 0 || at < oldest)) oldest = at;  // the figures that count
        if (card) {
          r.value = money(v, ccy) + " owed";
          r.tone = v > 0.005 ? Tone::Bad : Tone::Dim;
          owed[ccy] += v;
        } else {
          r.value = money(v, ccy);
          r.tone = v > 0.005 ? Tone::Good : (v < -0.005 ? Tone::Bad : Tone::Dim);
          cash[ccy] += v;
        }
        sec.rows.push_back(r);
      }
    }
    // Money first, then what's owed, then the empty ones.
    std::stable_sort(sec.rows.begin(), sec.rows.end(), [](const BoardRow& x, const BoardRow& y) {
      auto rank = [](const BoardRow& r) { return r.tone == Tone::Good ? 0 : r.tone == Tone::Bad ? 1 : 2; };
      return rank(x) < rank(y);
    });
    // Empty accounts folded into one line, so the ones with money in them stand out.
    size_t empties = size_t(std::count_if(sec.rows.begin(), sec.rows.end(), [](auto& r) { return r.tone == Tone::Dim; }));
    if (empties > 1) {
      sec.rows.erase(std::remove_if(sec.rows.begin(), sec.rows.end(), [](auto& r) { return r.tone == Tone::Dim; }),
                     sec.rows.end());
      sec.rows.push_back({std::to_string(empties) + " more accounts", money(0), "all empty", Tone::Dim});
    }
    BoardSection tot{"In all", {}};
    for (auto& [ccy, v] : cash) tot.rows.push_back({"Cash", money(v, ccy), "", v > 0 ? Tone::Good : Tone::Dim});
    for (auto& [ccy, v] : owed) tot.rows.push_back({"Cards owed", money(v, ccy), "", v > 0 ? Tone::Bad : Tone::Dim});
    for (auto& [ccy, v] : cash)
      if (owed.count(ccy))
        tot.rows.push_back({"After cards", money(v - owed[ccy], ccy), "", v - owed[ccy] >= 0 ? Tone::Good : Tone::Bad});
    if (!tot.rows.empty()) b.sections.push_back(tot);
    if (!sec.rows.empty()) b.sections.push_back(sec);
    if (oldest > 0) b.subtitle = "Balances as of " + short_date(iso_utc(oldest));
  }

  if (cashflow) {
    warn_from(cashflow);
    std::string ccy;
    double in = amount_of(cashflow->get("income") ? cashflow->get("income")->get("total") : nullptr, &ccy);
    double out = amount_of(cashflow->get("expense") ? cashflow->get("expense")->get("total") : nullptr);
    std::string label = cashflow->get("period") ? cashflow->get("period")->str("label", "This month") : "This month";
    if (ccy != "Multi") {
      BoardSection sec{label, {}};
      sec.rows.push_back({"In", money(in, ccy), "", Tone::Good});
      sec.rows.push_back({"Out", money(out, ccy), "", Tone::Bad});
      sec.rows.push_back({"Left over", money(in - out, ccy), "", in - out >= 0 ? Tone::Good : Tone::Bad});
      b.sections.push_back(sec);
    }
  }

  if (recurring) {
    warn_from(recurring);
    BoardSection sec{"Recurring payments", {}};
    struct Item {
      std::string next;
      BoardRow row;
    };
    std::vector<Item> items;
    if (auto* list = recurring->get("recurring"); list && list->kind == json::Value::Kind::Array) {
      for (auto& r : list->a) {
        if (r.str("direction", "outflow") != "outflow") continue;
        std::string ccy;
        double amt = amount_of(r.get("estimated_amount"), &ccy);
        std::string freq = r.str("frequency");
        Item it;
        it.next = r.str("next_expected");
        it.row.label = tidy_merchant(r.str("merchant"));
        std::string per = freq == "monthly" ? "/mo" : freq == "weekly" ? "/wk" : freq == "biweekly" ? "/2wk"
                        : freq == "yearly" || freq == "annual" ? "/yr" : freq == "quarterly" ? "/qtr" : "";
        it.row.value = (per.empty() ? "~" : "") + money(amt, ccy) + per;
        std::string status = r.str("status");
        if (!it.next.empty()) {
          it.row.note = "next " + short_date(it.next);
          if (status == "late") it.row.note += ", late", it.row.tone = Tone::Warn;
        } else {
          it.row.note = "now and then, last " + short_date(r.str("last_seen"));
          it.row.tone = Tone::Dim;
        }
        if (std::string acct = calm(r.str("account_name")); !acct.empty()) it.row.note += " \xC2\xB7 " + acct;
        items.push_back(it);
      }
    }
    // The ones with a date first, soonest first; then the irregular ones.
    std::stable_sort(items.begin(), items.end(), [](const Item& x, const Item& y) {
      if (x.next.empty() != y.next.empty()) return y.next.empty();
      return x.next < y.next;
    });
    for (auto& it : items)
      if (sec.rows.size() < 10) sec.rows.push_back(it.row);
    if (auto* mt = recurring->get("monthly_totals")) {
      double sum = 0;
      std::string ccy = "USD";
      bool any = false;
      for (const char* k : {"subscriptions", "bills"})
        if (auto* l = mt->get(k); l && l->kind == json::Value::Kind::Array)
          for (auto& x : l->a)
            if (x.str("currency_code", "USD") == "USD") sum += x.num("amount", 0), any = true;
      if (any) sec.heading += ", " + money(sum, ccy) + " a month";
    }
    if (sec.rows.empty()) sec.rows.push_back({"None found", "", "", Tone::Dim});
    b.sections.push_back(sec);
  }
  return b;
}

// --- the task board ---

Board tasks_board(const json::Value* snap, const std::vector<LiveAgent>& agents, const std::string& now_iso) {
  Board b;
  b.id = "tasks";
  b.title = "Tasks";
  b.accent = 0xC08CFF;
  b.stale_after_s = 3 * 3600;
  b.as_of = now_iso;
  if (!agents.empty()) {
    BoardSection sec{"In the room now", {}};
    for (auto& a : agents)
      sec.rows.push_back({a.name, upper_first(a.state), a.says, a.state == "working" ? Tone::Good : Tone::Plain});
    b.sections.push_back(sec);
  }
  if (snap) {
    if (std::string at = snap->str("as_of"); !at.empty()) b.as_of = at;
    b.source = snap->str("source");
    // Grouped by state, in the order people care about: what's moving, what's waiting on Milk, what's done.
    static const std::vector<std::pair<std::string, std::string>> order = {
        {"working", "Under way"}, {"blocked", "Waiting on you"}, {"review_ready", "Ready for you to look at"},
        {"failed", "Stuck"},      {"done", "Done lately"}};
    std::map<std::string, BoardSection> by;
    std::vector<std::string> other_order;
    if (auto* list = snap->get("tasks"); list && list->kind == json::Value::Kind::Array) {
      for (auto& t : list->a) {
        std::string st = t.str("state", "working");
        BoardRow r;
        r.label = t.str("title");
        r.note = t.str("detail");
        if (std::string who = t.str("who"); !who.empty()) r.note = who + (r.note.empty() ? "" : ": " + r.note);
        r.value = t.str("when");
        r.tone = st == "working" ? Tone::Good : st == "blocked" ? Tone::Warn : st == "failed" ? Tone::Bad
               : st == "done" ? Tone::Dim : Tone::Plain;
        if (!by.count(st) && std::none_of(order.begin(), order.end(), [&](auto& o) { return o.first == st; }))
          other_order.push_back(st);
        auto& sec = by[st];
        if (sec.rows.size() < 8) sec.rows.push_back(r);
      }
    }
    for (auto& [st, heading] : order)
      if (by.count(st)) {
        by[st].heading = heading;
        b.sections.push_back(by[st]);
      }
    for (auto& st : other_order) {
      by[st].heading = upper_first(st);
      b.sections.push_back(by[st]);
    }
  }
  if (b.sections.empty()) b.sections.push_back({"", {{"Nothing under way", "", "", Tone::Dim}}});
  return b;
}

BoardPlace default_place(const std::string& id, int index) {
  BoardPlace p;
  p.width = 2.2f;
  if (id == "bank") {
    p.x = -1.6f, p.y = 0.2f, p.z = -2.75f, p.yaw = 180;  // facing the desk
  } else if (id == "tasks") {
    p.x = -0.2f, p.y = 0.2f, p.z = -4.8f, p.yaw = 90;  // facing across the street
  } else {
    // Others in a row further along, facing the desk.
    p.x = -1.6f + 2.6f * float(index + 1);
    p.z = -7.0f;
    p.y = 0.4f;
    p.yaw = std::atan2(-p.x, p.z) * 180 / kPi;
  }
  return p;
}

}  // namespace fi
