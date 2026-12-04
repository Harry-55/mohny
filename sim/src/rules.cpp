#include "mohny/rules.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace mohny {

double distance(Cell a, Cell b) {
  double dx = a.x - b.x;
  double dy = a.y - b.y;
  return std::sqrt(dx * dx + dy * dy);
}

Stats to_stats(const Allocation& a, const RuleConfig& r) {
  auto v = [&](int i) { return r.base[i] + a[i] * r.per_point[i]; };
  Stats s;
  s.range = v(kRange);
  s.max_hp = v(kHp);
  s.atk = v(kAtk);
  s.agi = v(kAgi);
  s.def = r.defense_stat ? v(kDef) : r.base[kDef];
  return s;
}

std::string validate_allocation(const Allocation& a, const RuleConfig& r) {
  int sum = 0;
  for (int i = 0; i < r.num_stats(); ++i) {
    if (a[i] < r.min_points)
      return std::string("配點 ") + kStatNames[i] + " 至少需要 " + std::to_string(r.min_points) + " 點";
    sum += a[i];
  }
  if (!r.defense_stat && a[kDef] != 0) return "未啟用防禦力配點,def 必須為 0";
  if (sum != r.total_points)
    return "配點總和必須為 " + std::to_string(r.total_points) + ",目前為 " + std::to_string(sum);
  return {};
}

Allocation random_allocation(const RuleConfig& r, Rng& rng) {
  // 星與棒:剩餘點數分成 n 份,在 R+n-1 個位置中選 n-1 個分隔點,對所有組合均勻
  const int n = r.num_stats();
  const int remaining = r.total_points - n * r.min_points;
  const int slots = remaining + n - 1;
  std::vector<int> bars;
  while (static_cast<int>(bars.size()) < n - 1) {
    int b = rng.uniform_int(slots);
    if (std::find(bars.begin(), bars.end(), b) == bars.end()) bars.push_back(b);
  }
  std::sort(bars.begin(), bars.end());
  Allocation a{};
  int prev = -1;
  for (int i = 0; i < n - 1; ++i) {
    a[i] = bars[static_cast<std::size_t>(i)] - prev - 1 + r.min_points;
    prev = bars[static_cast<std::size_t>(i)];
  }
  a[n - 1] = slots - prev - 1 + r.min_points;
  return a;
}

Allocation mutate_allocation(const Allocation& a, const RuleConfig& r, int k, Rng& rng) {
  const int n = r.num_stats();
  std::vector<int> donors;
  for (int i = 0; i < n; ++i)
    if (a[i] > r.min_points) donors.push_back(i);
  if (donors.empty()) return a;
  int from = donors[static_cast<std::size_t>(rng.uniform_int(static_cast<int>(donors.size())))];
  int to = rng.uniform_int(n - 1);
  if (to >= from) ++to;
  int amount = std::min(rng.range(1, std::max(1, k)), a[from] - r.min_points);
  Allocation out = a;
  out[from] -= amount;
  out[to] += amount;
  return out;
}

json::Value to_json(const RuleConfig& r) {
  json::Value v = json::Value::object();
  v["board_size"] = r.board_size;
  v["player_spawn"] = json::Value::Array{r.player_spawn.x, r.player_spawn.y};
  v["enemy_spawn"] = json::Value::Array{r.enemy_spawn.x, r.enemy_spawn.y};
  v["max_turns"] = r.max_turns;
  v["total_points"] = r.total_points;
  v["min_points"] = r.min_points;
  v["defense_stat"] = r.defense_stat;
  json::Value pp = json::Value::object(), base = json::Value::object();
  for (int i = 0; i < kMaxStats; ++i) {
    pp[kStatNames[i]] = r.per_point[i];
    base[kStatNames[i]] = r.base[i];
  }
  v["per_point"] = pp;
  v["base"] = base;
  v["min_damage"] = r.min_damage;
  v["defend_multiplier"] = r.defend_multiplier;
  v["draw_score"] = r.draw_score;
  return v;
}

namespace {
Cell cell_from_json(const json::Value& v) {
  if (v.size() != 2) throw json::Error("座標需為 [x, y]");
  return Cell{v.at(0).as_int(), v.at(1).as_int()};
}
}  // namespace

RuleConfig rules_from_json(const json::Value& v, RuleConfig r) {
  if (v.is_null()) return r;
  r.board_size = v.get_int("board_size", r.board_size);
  if (auto* p = v.find("player_spawn")) r.player_spawn = cell_from_json(*p);
  if (auto* p = v.find("enemy_spawn")) r.enemy_spawn = cell_from_json(*p);
  r.max_turns = v.get_int("max_turns", r.max_turns);
  r.total_points = v.get_int("total_points", r.total_points);
  r.min_points = v.get_int("min_points", r.min_points);
  r.defense_stat = v.get_bool("defense_stat", r.defense_stat);
  if (auto* pp = v.find("per_point"))
    for (int i = 0; i < kMaxStats; ++i) r.per_point[i] = pp->get_number(kStatNames[i], r.per_point[i]);
  if (auto* b = v.find("base"))
    for (int i = 0; i < kMaxStats; ++i) r.base[i] = b->get_number(kStatNames[i], r.base[i]);
  r.min_damage = v.get_number("min_damage", r.min_damage);
  r.defend_multiplier = v.get_number("defend_multiplier", r.defend_multiplier);
  r.draw_score = v.get_number("draw_score", r.draw_score);

  if (r.board_size < 2) throw json::Error("board_size 至少為 2");
  auto in_board = [&](Cell c) { return c.x >= 0 && c.y >= 0 && c.x < r.board_size && c.y < r.board_size; };
  if (!in_board(r.player_spawn) || !in_board(r.enemy_spawn) || r.player_spawn == r.enemy_spawn)
    throw json::Error("出生點必須在棋盤內且不重疊");
  if (r.max_turns < 1) throw json::Error("max_turns 至少為 1");
  if (r.min_points < 0 || r.total_points < r.num_stats() * r.min_points)
    throw json::Error("total_points 不足以分配每項最低點數");
  return r;
}

json::Value allocation_to_json(const Allocation& a) {
  json::Value v = json::Value::object();
  for (int i = 0; i < kMaxStats; ++i)
    if (i != kDef || a[i] != 0) v[kStatNames[i]] = a[i];
  return v;
}

Allocation allocation_from_json(const json::Value& v) {
  Allocation a{};
  if (v.is_array()) {
    if (v.size() != 4 && v.size() != 5) throw json::Error("配點陣列需有 4 或 5 項 [range, hp, atk, agi(, def)]");
    for (std::size_t i = 0; i < v.size(); ++i) a[i] = v.at(i).as_int();
    return a;
  }
  for (int i = 0; i < kDef; ++i) a[i] = v.at(kStatNames[i]).as_int();
  a[kDef] = v.get_int("def", 0);
  return a;
}

json::Value stats_to_json(const Stats& s) {
  json::Value v = json::Value::object();
  v["range"] = s.range;
  v["max_hp"] = s.max_hp;
  v["atk"] = s.atk;
  v["agi"] = s.agi;
  v["def"] = s.def;
  return v;
}

}  // namespace mohny
