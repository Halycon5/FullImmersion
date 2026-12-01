// The Customise window: a look's every choice (hair, ears, tails, plates, patterns...) and colour, a dropdown each,
// any colour at all for a colour (Windows' colour picker), and the eyes' glow. Whose look: yours, or any agent's
// (a file each in %APPDATA%\FullImmersion\looks: milk.txt, <agent>.txt). Every change is saved at once and told to
// the app, which wears it. A real window, so the room pins it like any other and you use it in place.
#pragma once
#include "core/sophont.h"
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

namespace fi {

class Customise {
 public:
  // The window for the looks in `looks_dir`, showing `who`'s (a file name without .txt). `choices`: the avatar's,
  // as a loaded sophont gives them (every look of one avatar has the same). `changed(who)`: its file was saved.
  HWND open(const std::wstring& looks_dir, const std::wstring& who, std::vector<Sophont::Choice> choices,
            std::function<void(const std::wstring&)> changed);
  void close();
  HWND hwnd() const { return hwnd_; }
  // Read the shown look's file again (after the app rolled or changed it) and show it.
  void refresh();
  // The avatar's choices changed (another avatar worn): rebuilt.
  void set_choices(std::vector<Sophont::Choice> choices);

 private:
  static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
  LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
  void build();
  void fill();
  void save();
  std::wstring path_of(const std::wstring& who) const { return dir_ + L"\\" + who + L".txt"; }
  std::vector<std::wstring> people() const;

  HWND hwnd_ = nullptr, who_box_ = nullptr;
  HFONT font_ = nullptr;
  std::wstring dir_, who_;
  std::vector<Sophont::Choice> choices_;
  std::vector<HWND> boxes_;  // a dropdown per choice
  SophontLook look_;
  std::function<void(const std::wstring&)> changed_;
  COLORREF custom_[16] = {};
};

}  // namespace fi
