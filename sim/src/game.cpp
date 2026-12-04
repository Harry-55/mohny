#include "mohny/game.hpp"

#include <algorithm>
#include <cmath>

namespace mohny {

namespace {
constexpr double kEps = 1e-9;
}

GameState initial_state(const RuleConfig& r, const Allocation& player, const Allocation& enemy,
                        std::uint64_t seed) {
  GameState s;
  s.seed = seed;
  const Allocation* allocs[2] = {&player, &enemy};
  const Cell spawns[2] = {r.player_spawn, r.enemy_spawn};
  for (int i = 0; i < 2; ++i) {
    s.units[i].alloc = *allocs[i];
    s.units[i].stats = to_stats(*allocs[i], r);
    s.units[i].pos = spawns[i];
    s.units[i].hp = s.units[i].stats.max_hp;
  }
  return s;
}

bool in_board(Cell c, const RuleConfig& r) {
  return c.x >= 0 && c.y >= 0 && c.x < r.board_size && c.y < r.board_size;
}

std::vector<Cell> reachable_cells(const GameState& s, int side, const RuleConfig& r) {
  const Unit& me = s.units[side];
  const Cell opp = s.units[1 - side].pos;
  const int reach = static_cast<int>(std::floor(me.stats.agi + kEps));
  std::vector<Cell> out;
  for (int dx = -reach; dx <= reach; ++dx) {
    for (int dy = -reach; dy <= reach; ++dy) {
      Cell c{me.pos.x + dx, me.pos.y + dy};
      if (!in_board(c, r) || c == opp) continue;
      if (distance(me.pos, c) <= me.stats.agi + kEps) out.push_back(c);
    }
  }
  return out;
}

double base_damage(const Unit& attacker, const Unit& target, const RuleConfig& r) {
  return std::max(r.min_damage, attacker.stats.atk - target.stats.def);
}

TurnRecord resolve_turn(GameState& s, const std::array<Action, 2>& actions, const RuleConfig& r) {
  TurnRecord rec;
  rec.turn = s.turn + 1;
  rec.actions = actions;

  // 先後手:敏捷高者先;同值則隨機
  Rng rng(mix_seed({s.seed, static_cast<std::uint64_t>(rec.turn), 2}));
  const double a0 = s.units[0].stats.agi;
  const double a1 = s.units[1].stats.agi;
  int first;
  if (std::fabs(a0 - a1) < kEps) {
    first = rng.uniform_int(2);
    rec.order_tiebreak = true;
  } else {
    first = a0 > a1 ? 0 : 1;
  }
  rec.order = {first, 1 - first};

  // 防禦對整個回合生效(即使防禦方後手)
  std::array<bool, 2> defending{actions[0].type == ActionType::Defend, actions[1].type == ActionType::Defend};

  for (int side : rec.order) {
    Unit& me = s.units[side];
    Unit& opp = s.units[1 - side];
    const Action& act = actions[side];
    Event ev;
    ev.actor = side;
    ev.from = me.pos;
    if (s.winner != kOngoing) {
      ev.kind = "skip";
      rec.events.push_back(ev);
      continue;
    }
    switch (act.type) {
      case ActionType::None:
      case ActionType::Move: {
        Cell to = act.type == ActionType::Move ? act.to : me.pos;
        ev.to = to;
        bool ok = in_board(to, r) && !(to == opp.pos) && distance(me.pos, to) <= me.stats.agi + kEps;
        if (ok) {
          me.pos = to;
          ev.kind = "move";
        } else {
          ev.kind = "blocked";
          ev.to = to;
        }
        break;
      }
      case ActionType::Attack: {
        ev.to = opp.pos;
        ev.dist = distance(me.pos, opp.pos);
        if (ev.dist <= me.stats.range + kEps) {
          double dmg = base_damage(me, opp, r);
          if (defending[1 - side]) dmg *= r.defend_multiplier;
          opp.hp -= dmg;
          ev.kind = "attack";
          ev.damage = dmg;
          ev.target_defending = defending[1 - side];
          ev.target_hp = opp.hp;
          rec.damage_dealt[side] += dmg;
          if (opp.hp <= 0) s.winner = side == kPlayer ? kPlayerWins : kEnemyWins;
        } else {
          ev.kind = "miss";
        }
        break;
      }
      case ActionType::Defend:
        ev.kind = "defend";
        ev.to = me.pos;
        break;
    }
    rec.events.push_back(ev);
  }

  s.turn = rec.turn;
  s.last_action = {actions[0].type, actions[1].type};
  if (s.winner == kOngoing && s.turn >= r.max_turns) s.winner = kDraw;
  for (int i = 0; i < 2; ++i) {
    rec.pos[i] = s.units[i].pos;
    rec.hp[i] = s.units[i].hp;
  }
  rec.distance = s.dist();
  return rec;
}

const char* action_type_name(ActionType t) {
  switch (t) {
    case ActionType::None: return "none";
    case ActionType::Move: return "move";
    case ActionType::Attack: return "attack";
    case ActionType::Defend: return "defend";
  }
  return "none";
}

json::Value cell_to_json(Cell c) { return json::Value::Array{c.x, c.y}; }

json::Value action_to_json(const Action& a) {
  json::Value v = json::Value::object();
  v["type"] = action_type_name(a.type);
  if (a.type == ActionType::Move) v["to"] = cell_to_json(a.to);
  return v;
}

Action action_from_json(const json::Value& v) {
  std::string t = v.at("type").as_string();
  if (t == "move") {
    const auto& to = v.at("to");
    if (to.size() != 2) throw json::Error("move.to 需為 [x, y]");
    return Action::move({to.at(0).as_int(), to.at(1).as_int()});
  }
  if (t == "attack") return Action::attack();
  if (t == "defend") return Action::defend();
  if (t == "none" || t == "stay") return Action{};
  throw json::Error("未知行動類型:" + t);
}

namespace {
ActionType action_type_from_name(const std::string& n) {
  if (n == "move") return ActionType::Move;
  if (n == "attack") return ActionType::Attack;
  if (n == "defend") return ActionType::Defend;
  return ActionType::None;
}
}  // namespace

json::Value state_to_json(const GameState& s) {
  json::Value v = json::Value::object();
  v["turn"] = s.turn;
  v["winner"] = s.winner;
  // 種子以字串保存,避免 64 位元整數在 JSON(double)中失真
  v["seed"] = std::to_string(s.seed);
  json::Value units = json::Value::array();
  for (int i = 0; i < 2; ++i) {
    const Unit& u = s.units[i];
    json::Value uj = json::Value::object();
    uj["allocation"] = allocation_to_json(u.alloc);
    uj["stats"] = stats_to_json(u.stats);
    uj["pos"] = cell_to_json(u.pos);
    uj["hp"] = u.hp;
    uj["last_action"] = action_type_name(s.last_action[i]);
    units.push_back(uj);
  }
  v["units"] = units;
  v["distance"] = s.dist();
  return v;
}

GameState state_from_json(const json::Value& v, const RuleConfig& r) {
  GameState s;
  s.turn = v.get_int("turn", 0);
  s.winner = v.get_int("winner", kOngoing);
  s.seed = v.at("seed").as_u64();
  const auto& units = v.at("units");
  if (units.size() != 2) throw json::Error("units 需有 2 個");
  for (int i = 0; i < 2; ++i) {
    const auto& uj = units.at(static_cast<std::size_t>(i));
    Unit& u = s.units[i];
    u.alloc = allocation_from_json(uj.at("allocation"));
    u.stats = to_stats(u.alloc, r);
    const auto& p = uj.at("pos");
    u.pos = {p.at(0).as_int(), p.at(1).as_int()};
    u.hp = uj.get_number("hp", u.stats.max_hp);
    s.last_action[i] = action_type_from_name(uj.get_string("last_action", "none"));
  }
  return s;
}

json::Value turn_to_json(const TurnRecord& t) {
  json::Value v = json::Value::object();
  v["turn"] = t.turn;
  v["actions"] = json::Value::Array{action_to_json(t.actions[0]), action_to_json(t.actions[1])};
  v["order"] = json::Value::Array{t.order[0], t.order[1]};
  v["order_tiebreak"] = t.order_tiebreak;
  json::Value evs = json::Value::array();
  for (const auto& e : t.events) {
    json::Value ej = json::Value::object();
    ej["actor"] = e.actor;
    ej["kind"] = e.kind;
    ej["from"] = cell_to_json(e.from);
    ej["to"] = cell_to_json(e.to);
    if (e.kind == "attack") {
      ej["damage"] = e.damage;
      ej["target_defending"] = e.target_defending;
      ej["target_hp"] = e.target_hp;
    }
    if (e.kind == "attack" || e.kind == "miss") ej["dist"] = e.dist;
    evs.push_back(ej);
  }
  v["events"] = evs;
  v["pos"] = json::Value::Array{cell_to_json(t.pos[0]), cell_to_json(t.pos[1])};
  v["hp"] = json::Value::Array{t.hp[0], t.hp[1]};
  v["damage_dealt"] = json::Value::Array{t.damage_dealt[0], t.damage_dealt[1]};
  v["rule"] = json::Value::Array{t.rule[0], t.rule[1]};
  v["distance"] = t.distance;
  return v;
}

}  // namespace mohny
