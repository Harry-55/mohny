#include "mohny/policy.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace mohny {

namespace {
constexpr double kEps = 1e-9;

bool known_name(const std::vector<std::pair<std::string, std::string>>& list, const std::string& n) {
  return std::any_of(list.begin(), list.end(), [&](const auto& p) { return p.first == n; });
}
}  // namespace

const std::vector<std::pair<std::string, std::string>>& policy_variables() {
  static const std::vector<std::pair<std::string, std::string>> v = {
      {"distance", "雙方目前的歐氏距離"},
      {"dist_ratio", "與對手距離 ÷ 我的射程(上限 1)"},
      {"my_hp", "自己目前血量"},
      {"my_hp_pct", "自己血量比例 (0~1)"},
      {"opp_hp", "對手目前血量"},
      {"opp_hp_pct", "對手血量比例 (0~1)"},
      {"my_max_hp", "自己最大血量"},
      {"opp_max_hp", "對手最大血量"},
      {"my_range", "自己攻擊距離"},
      {"opp_range", "對手攻擊距離"},
      {"my_atk", "自己攻擊力"},
      {"opp_atk", "對手攻擊力"},
      {"my_agi", "自己敏捷(移動距離)"},
      {"opp_agi", "對手敏捷"},
      {"my_def", "自己防禦力"},
      {"opp_def", "對手防禦力"},
      {"turn", "本回合編號(1 起算)"},
      {"turns_left", "距離平手還剩幾回合(含本回合)"},
      {"in_my_range", "對手在我的攻擊距離內 (1/0)"},
      {"in_opp_range", "我在對手的攻擊距離內 (1/0)"},
      {"can_kite", "本回合能移到「我打得到、對手打不到」的位置 (1/0)"},
      {"hits_to_kill_opp", "我還需要命中幾次才能擊倒對手"},
      {"hits_to_kill_me", "對手還需要命中幾次才能擊倒我"},
      {"i_move_first", "本回合我是否先手(同敏捷為 0.5)"},
      {"opp_last_attack", "對手上回合是否攻擊 (1/0)"},
      {"opp_last_defend", "對手上回合是否防禦 (1/0)"},
      {"opp_last_move", "對手上回合是否移動 (1/0)"},
      {"my_last_defend", "我上回合是否防禦 (1/0)"},
      {"random", "每次取值都重新抽的亂數 [0,1)"},
  };
  return v;
}

const std::vector<std::pair<std::string, std::string>>& policy_actions() {
  static const std::vector<std::pair<std::string, std::string>> v = {
      {"attack", "普攻(對手不在射程內時不可用,改看下一條規則)"},
      {"defend", "防禦:本回合受到傷害減半"},
      {"approach", "靠近:移動到最接近對手的格子"},
      {"retreat", "遠離:移動到最遠離對手的格子"},
      {"approach_attack", "靠近並攻擊:對手在射程內就攻擊,否則靠近"},
      {"kite", "靠近到射程邊緣:移到不超過自己射程的最遠格子(太遠則接近)"},
      {"keep_distance", "保持距離 param:移到不超過 param 的最遠格子(太遠則接近)"},
      {"random_move", "隨機移動到可達格子"},
      {"stay", "原地不動"},
      {"random_action", "在合法動作(攻擊/防禦/隨機移動)中隨機選一"},
  };
  return v;
}

// ---------------------------------------------------------------- JSON

Policy policy_from_json(const json::Value& v) {
  const json::Value& rules = v.is_array() ? v : v.at("rules");
  Policy p;
  for (const auto& rj : rules.as_array()) {
    PolicyRule rule;
    rule.action = rj.at("do").as_string();
    if (!known_name(policy_actions(), rule.action)) throw json::Error("未知行動:" + rule.action);
    if (auto* pr = rj.find("param"); pr && !pr->is_null()) {
      rule.param = pr->as_number();
      rule.has_param = true;
    }
    if (rule.action == "keep_distance" && !rule.has_param)
      throw json::Error("keep_distance 需要 param(目標距離)");
    if (auto* conds = rj.find("if"); conds && !conds->is_null()) {
      std::vector<const json::Value*> list;
      if (conds->is_array())
        for (const auto& c : conds->as_array()) list.push_back(&c);
      else
        list.push_back(conds);
      for (const json::Value* cj : list) {
        Condition c;
        c.var = cj->at("var").as_string();
        if (!known_name(policy_variables(), c.var)) throw json::Error("未知變數:" + c.var);
        c.op = cj->get_string("op", "==");
        static const std::vector<std::string> ops = {"<", "<=", ">", ">=", "==", "!="};
        if (std::find(ops.begin(), ops.end(), c.op) == ops.end()) throw json::Error("未知比較運算子:" + c.op);
        const json::Value& val = cj->at("value");
        if (val.is_string()) {
          c.value_var = val.as_string();
          if (!known_name(policy_variables(), c.value_var)) throw json::Error("未知變數:" + c.value_var);
        } else if (val.is_bool()) {
          c.value = val.as_bool() ? 1 : 0;
        } else {
          c.value = val.as_number();
        }
        rule.all.push_back(c);
      }
    }
    p.rules.push_back(rule);
  }
  return p;
}

json::Value policy_to_json(const Policy& p) {
  json::Value rules = json::Value::array();
  for (const auto& r : p.rules) {
    json::Value rj = json::Value::object();
    if (!r.all.empty()) {
      json::Value conds = json::Value::array();
      for (const auto& c : r.all) {
        json::Value cj = json::Value::object();
        cj["var"] = c.var;
        cj["op"] = c.op;
        if (c.value_var.empty())
          cj["value"] = c.value;
        else
          cj["value"] = c.value_var;
        conds.push_back(cj);
      }
      rj["if"] = conds;
    }
    rj["do"] = r.action;
    if (r.has_param) rj["param"] = r.param;
    rules.push_back(rj);
  }
  json::Value v = json::Value::object();
  v["rules"] = rules;
  return v;
}

BotSpec bot_from_json(const json::Value& v, const RuleConfig& rules) {
  BotSpec b;
  b.id = v.get_string("id", "");
  b.name = v.get_string("name", b.id.empty() ? "bot" : b.id);
  b.description = v.get_string("description", "");
  b.allocation = allocation_from_json(v.at("allocation"));
  std::string err = validate_allocation(b.allocation, rules);
  if (!err.empty()) throw json::Error("bot「" + b.name + "」" + err);
  b.policy = policy_from_json(v);
  if (b.policy.rules.empty()) throw json::Error("bot「" + b.name + "」沒有任何規則");
  return b;
}

json::Value bot_to_json(const BotSpec& b) {
  json::Value v = json::Value::object();
  if (!b.id.empty()) v["id"] = b.id;
  v["name"] = b.name;
  v["description"] = b.description;
  v["allocation"] = allocation_to_json(b.allocation);
  v["rules"] = policy_to_json(b.policy).at("rules");
  return v;
}

// ---------------------------------------------------------------- 決策

namespace {

bool in_range_of(const GameState& s, int side) {
  return s.dist() <= s.units[side].stats.range + kEps;
}

bool can_kite(const GameState& s, int side, const RuleConfig& r) {
  const Unit& me = s.units[side];
  const Unit& opp = s.units[1 - side];
  for (Cell c : reachable_cells(s, side, r)) {
    double d = distance(c, opp.pos);
    if (d <= me.stats.range + kEps && d > opp.stats.range + kEps) return true;
  }
  return false;
}

double hits_to_kill(const Unit& attacker, const Unit& target, const RuleConfig& r) {
  double dmg = base_damage(attacker, target, r);
  if (dmg <= kEps) return 1e9;
  return std::ceil(target.hp / dmg - kEps);
}

}  // namespace

double eval_variable(const std::string& n, const GameState& s, int side, const RuleConfig& r, Rng& rng) {
  const Unit& me = s.units[side];
  const Unit& opp = s.units[1 - side];
  const double d = s.dist();
  if (n == "distance") return d;
  if (n == "dist_ratio") return me.stats.range > kEps ? std::min(1.0, d / me.stats.range) : 1.0;
  if (n == "my_hp") return me.hp;
  if (n == "my_hp_pct") return me.stats.max_hp > 0 ? me.hp / me.stats.max_hp : 0;
  if (n == "opp_hp") return opp.hp;
  if (n == "opp_hp_pct") return opp.stats.max_hp > 0 ? opp.hp / opp.stats.max_hp : 0;
  if (n == "my_max_hp") return me.stats.max_hp;
  if (n == "opp_max_hp") return opp.stats.max_hp;
  if (n == "my_range") return me.stats.range;
  if (n == "opp_range") return opp.stats.range;
  if (n == "my_atk") return me.stats.atk;
  if (n == "opp_atk") return opp.stats.atk;
  if (n == "my_agi") return me.stats.agi;
  if (n == "opp_agi") return opp.stats.agi;
  if (n == "my_def") return me.stats.def;
  if (n == "opp_def") return opp.stats.def;
  if (n == "turn") return s.turn + 1;
  if (n == "turns_left") return r.max_turns - s.turn;
  if (n == "in_my_range") return in_range_of(s, side) ? 1 : 0;
  if (n == "in_opp_range") return in_range_of(s, 1 - side) ? 1 : 0;
  if (n == "can_kite") return can_kite(s, side, r) ? 1 : 0;
  if (n == "hits_to_kill_opp") return hits_to_kill(me, opp, r);
  if (n == "hits_to_kill_me") return hits_to_kill(opp, me, r);
  if (n == "i_move_first") {
    if (std::fabs(me.stats.agi - opp.stats.agi) < kEps) return 0.5;
    return me.stats.agi > opp.stats.agi ? 1 : 0;
  }
  if (n == "opp_last_attack") return s.last_action[1 - side] == ActionType::Attack ? 1 : 0;
  if (n == "opp_last_defend") return s.last_action[1 - side] == ActionType::Defend ? 1 : 0;
  if (n == "opp_last_move") return s.last_action[1 - side] == ActionType::Move ? 1 : 0;
  if (n == "my_last_defend") return s.last_action[side] == ActionType::Defend ? 1 : 0;
  if (n == "random") return rng.uniform();
  throw json::Error("未知變數:" + n);
}

bool action_available(const std::string& action, const GameState& s, int side) {
  if (action == "attack") return in_range_of(s, side);
  return true;
}

namespace {

bool check(const Condition& c, const GameState& s, int side, const RuleConfig& r, Rng& rng) {
  double lhs = eval_variable(c.var, s, side, r, rng);
  double rhs = c.value_var.empty() ? c.value : eval_variable(c.value_var, s, side, r, rng);
  if (c.op == "<") return lhs < rhs - kEps;
  if (c.op == "<=") return lhs <= rhs + kEps;
  if (c.op == ">") return lhs > rhs + kEps;
  if (c.op == ">=") return lhs >= rhs - kEps;
  if (c.op == "==") return std::fabs(lhs - rhs) <= kEps;
  if (c.op == "!=") return std::fabs(lhs - rhs) > kEps;
  return false;
}

// 依分數(越小越好)挑格子,同分隨機
Cell pick_cell(const std::vector<Cell>& cells, const std::function<double(Cell)>& score, Rng& rng) {
  double best = 1e18;
  std::vector<Cell> ties;
  for (Cell c : cells) {
    double v = score(c);
    if (v < best - kEps) {
      best = v;
      ties.assign(1, c);
    } else if (std::fabs(v - best) <= kEps) {
      ties.push_back(c);
    }
  }
  return ties[static_cast<std::size_t>(rng.uniform_int(static_cast<int>(ties.size())))];
}

Action approach(const GameState& s, int side, const RuleConfig& r, Rng& rng) {
  const Cell opp = s.units[1 - side].pos;
  return Action::move(pick_cell(reachable_cells(s, side, r), [&](Cell c) { return distance(c, opp); }, rng));
}

Action keep_distance(const GameState& s, int side, double target, const RuleConfig& r, Rng& rng) {
  const Cell opp = s.units[1 - side].pos;
  auto cells = reachable_cells(s, side, r);
  bool any_within = std::any_of(cells.begin(), cells.end(),
                                [&](Cell c) { return distance(c, opp) <= target + kEps; });
  if (!any_within) return approach(s, side, r, rng);
  // 在不超過目標距離的格子中取最遠;同距離時偏好少移動
  return Action::move(pick_cell(
      cells,
      [&](Cell c) {
        double d = distance(c, opp);
        if (d > target + kEps) return 1e9;
        return -d * 1000.0 + distance(c, s.units[side].pos);
      },
      rng));
}

Action perform(const std::string& action, double param, const GameState& s, int side, const RuleConfig& r,
               Rng& rng) {
  const Cell opp = s.units[1 - side].pos;
  if (action == "attack") return Action::attack();
  if (action == "defend") return Action::defend();
  if (action == "stay") return Action::move(s.units[side].pos);
  if (action == "approach") return approach(s, side, r, rng);
  if (action == "approach_attack") return in_range_of(s, side) ? Action::attack() : approach(s, side, r, rng);
  if (action == "retreat")
    return Action::move(pick_cell(reachable_cells(s, side, r), [&](Cell c) { return -distance(c, opp); }, rng));
  if (action == "kite") return keep_distance(s, side, s.units[side].stats.range, r, rng);
  if (action == "keep_distance") return keep_distance(s, side, param, r, rng);
  if (action == "random_move") {
    auto cells = reachable_cells(s, side, r);
    return Action::move(cells[static_cast<std::size_t>(rng.uniform_int(static_cast<int>(cells.size())))]);
  }
  if (action == "random_action") {
    std::vector<const char*> legal = {"defend", "random_move"};
    if (in_range_of(s, side)) legal.push_back("attack");
    return perform(legal[static_cast<std::size_t>(rng.uniform_int(static_cast<int>(legal.size())))], 0, s, side, r,
                   rng);
  }
  throw json::Error("未知行動:" + action);
}

}  // namespace

Decision decide(const Policy& p, const GameState& s, int side, const RuleConfig& r, Rng& rng) {
  for (std::size_t i = 0; i < p.rules.size(); ++i) {
    const auto& rule = p.rules[i];
    bool ok = true;
    for (const auto& c : rule.all) {
      if (!check(c, s, side, r, rng)) {
        ok = false;
        break;
      }
    }
    if (ok && action_available(rule.action, s, side))
      return {perform(rule.action, rule.param, s, side, r, rng), static_cast<int>(i)};
  }
  return {Action::move(s.units[side].pos), -1};  // 沒有規則成立:原地不動
}

Rng decision_rng(const GameState& s, int side) {
  return Rng(mix_seed({s.seed, static_cast<std::uint64_t>(s.turn + 1), static_cast<std::uint64_t>(side)}));
}

// ---------------------------------------------------------------- 內建

namespace {

// 內建 bot 依規則書 P=40 的四項配點設計。啟用防禦力配點時每個 bot 先補 10 點防禦力(對應 P=50),
// 若 total_points 不同則等比例縮放並修正到合法。
Allocation scale_allocation(std::array<int, 4> four, const RuleConfig& r) {
  const int n = r.num_stats();
  std::array<int, kMaxStats> base{four[0], four[1], four[2], four[3], r.defense_stat ? 10 : 0};
  int base_total = 0;
  for (int i = 0; i < n; ++i) base_total += base[i];
  Allocation a{};
  int sum = 0;
  for (int i = 0; i < n; ++i) {
    a[i] = std::max(r.min_points,
                    static_cast<int>(std::lround(static_cast<double>(base[i]) * r.total_points / base_total)));
    sum += a[i];
  }
  while (sum != r.total_points) {
    if (sum < r.total_points) {
      int best = 0;
      for (int i = 1; i < n; ++i)
        if (base[i] > base[best]) best = i;
      ++a[best];
      ++sum;
    } else {
      int best = -1;
      for (int i = 0; i < n; ++i)
        if (a[i] > r.min_points && (best < 0 || a[i] > a[best])) best = i;
      if (best < 0) break;
      --a[best];
      --sum;
    }
  }
  return a;
}

Policy parse_policy(const char* text) { return policy_from_json(json::Value::parse(text)); }

}  // namespace

std::vector<BotSpec> builtin_bots(const RuleConfig& r) {
  std::vector<BotSpec> bots;
  bots.push_back({"warrior", "戰士", "短射程、高血高攻,對手在射程內就攻擊,否則靠近", scale_allocation({2, 14, 14, 10}, r),
                  parse_policy(R"([
                    {"if":[{"var":"in_my_range","op":"==","value":1}],"do":"attack"},
                    {"do":"approach"}])")});
  bots.push_back({"archer", "弓手", "長射程;被打得到且射程較長就遠離,否則攻擊或靠近到射程邊緣",
                  scale_allocation({16, 6, 10, 8}, r),
                  parse_policy(R"([
                    {"if":[{"var":"in_opp_range","op":"==","value":1},{"var":"my_range","op":">","value":"opp_range"}],"do":"retreat"},
                    {"if":[{"var":"in_my_range","op":"==","value":1}],"do":"attack"},
                    {"do":"kite"}])")});
  bots.push_back({"tank", "坦克", "高血量;受威脅且血量低於一半時防禦,否則攻擊或防禦等待",
                  scale_allocation({4, 22, 8, 6}, r),
                  parse_policy(R"([
                    {"if":[{"var":"in_opp_range","op":"==","value":1},{"var":"my_hp_pct","op":"<","value":0.5}],"do":"defend"},
                    {"if":[{"var":"in_my_range","op":"==","value":1}],"do":"attack"},
                    {"do":"defend"}])")});
  bots.push_back({"glass_cannon", "玻璃大砲", "極高攻擊、極低血量;太近就遠離,否則攻擊或靠近到射程邊緣",
                  scale_allocation({10, 4, 22, 4}, r),
                  parse_policy(R"([
                    {"if":[{"var":"distance","op":"<","value":2}],"do":"retreat"},
                    {"if":[{"var":"in_my_range","op":"==","value":1}],"do":"attack"},
                    {"do":"kite"}])")});
  bots.push_back({"assassin", "刺客", "高敏捷;對手殘血時靠近並攻擊,否則攻擊或靠近", scale_allocation({2, 8, 12, 18}, r),
                  parse_policy(R"([
                    {"if":[{"var":"opp_hp_pct","op":"<","value":0.4}],"do":"approach_attack"},
                    {"if":[{"var":"in_my_range","op":"==","value":1}],"do":"attack"},
                    {"do":"approach"}])")});
  bots.push_back({"novice", "新手", "平均配點,每回合在合法動作中隨機選一個", scale_allocation({10, 10, 10, 10}, r),
                  parse_policy(R"([{"do":"random_action"}])")});
  return bots;
}

}  // namespace mohny
