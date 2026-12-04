// 規則參數、配點與數值換算(規則書 v0.2 §2、§3)
#pragma once

#include <array>
#include <string>

#include "mohny/json.hpp"
#include "mohny/rng.hpp"

namespace mohny {

struct Cell {
  int x = 0;
  int y = 0;
  bool operator==(const Cell&) const = default;
};

double distance(Cell a, Cell b);

// 配點:攻擊距離、血量、攻擊力、敏捷,以及可選的第五項防禦力
enum Stat { kRange = 0, kHp = 1, kAtk = 2, kAgi = 3, kDef = 4 };
constexpr int kMaxStats = 5;
inline constexpr std::array<const char*, kMaxStats> kStatNames = {"range", "hp", "atk", "agi", "def"};

// 未啟用防禦力配點時,kDef 必須為 0
using Allocation = std::array<int, kMaxStats>;

struct RuleConfig {
  int board_size = 12;
  Cell player_spawn{0, 0};
  Cell enemy_spawn{11, 11};
  int max_turns = 50;     // 超過即平手
  int total_points = 40;  // P
  int min_points = 1;     // 每項至少
  // 【待定】防禦力是否成為第五項配點(規則書建議 1 點 = 0.5 防禦力、P 改為 50)
  bool defense_stat = false;
  // 數值 = 基礎值 + 點數 × 每點換算【待定】
  // 射程 = 1 + 0.5×點數、移動 = 1 + 0.5×點數、血量 = 5×點數、攻擊力 = 1×點數
  // 防禦力未成為配點時固定為 base.def(預設 0)
  std::array<double, kMaxStats> per_point = {0.5, 5.0, 1.0, 0.5, 0.5};
  std::array<double, kMaxStats> base = {1.0, 0.0, 0.0, 1.0, 0.0};
  double min_damage = 1.0;         // 【待定】單次傷害最低 1
  double defend_multiplier = 0.5;  // 防禦:本回合受到傷害減半
  double draw_score = 0.5;         // 平手計 0.5 勝

  int num_stats() const { return defense_stat ? kMaxStats : kMaxStats - 1; }
};

struct Stats {
  double range = 0;  // 可攻擊的歐氏距離
  double max_hp = 0;
  double atk = 0;
  double agi = 0;  // 每回合可移動的歐氏距離,也決定先手
  double def = 0;
};

Stats to_stats(const Allocation& a, const RuleConfig& rules);

// 配點合法:啟用的每項 >= min_points、未啟用的防禦力為 0、總和 == total_points。回傳錯誤訊息(合法則為空)。
std::string validate_allocation(const Allocation& a, const RuleConfig& rules);

// 在合法配點空間上均勻抽樣
Allocation random_allocation(const RuleConfig& rules, Rng& rng);

// 突變:總點數不變,把 1~k 點從某項移到另一項
Allocation mutate_allocation(const Allocation& a, const RuleConfig& rules, int k, Rng& rng);

json::Value to_json(const RuleConfig& r);
RuleConfig rules_from_json(const json::Value& v, RuleConfig base = {});

// 防禦力為 0 時不輸出 def 欄位
json::Value allocation_to_json(const Allocation& a);
// 接受 {"range":..,"hp":..,"atk":..,"agi":..[,"def":..]} 或 [range,hp,atk,agi[,def]]
Allocation allocation_from_json(const json::Value& v);

json::Value stats_to_json(const Stats& s);

}  // namespace mohny
