// 單元測試(無外部相依)。執行:./build/mohny_tests [名稱子字串]
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "mohny/balance.hpp"
#include "mohny/battle.hpp"
#include "mohny/describe.hpp"
#include "mohny/evolution.hpp"
#include "mohny/report.hpp"

using namespace mohny;

namespace {

struct TestCase {
  const char* name;
  std::function<void()> fn;
};
std::vector<TestCase>& registry() {
  static std::vector<TestCase> r;
  return r;
}
struct Register {
  Register(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};
int g_failures = 0;

#define TEST(name)                                   \
  void test_##name();                                \
  Register reg_##name(#name, test_##name);           \
  void test_##name()

#define CHECK(cond)                                                                \
  do {                                                                             \
    if (!(cond)) {                                                                 \
      std::printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
      ++g_failures;                                                                \
    }                                                                              \
  } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

#define CHECK_THROWS(expr)            \
  do {                                \
    bool threw = false;               \
    try {                             \
      expr;                           \
    } catch (const std::exception&) { \
      threw = true;                   \
    }                                 \
    CHECK(threw);                     \
  } while (0)

Policy rules_policy(const char* text) { return policy_from_json(json::Value::parse(text)); }

Behavior gene_behavior(const char* text) { return behavior_from_json(json::Value::parse(text)); }

EvoConfig small_config() {
  EvoConfig c;
  c.bots = builtin_bots(c.rules);
  c.space = default_descriptor_space(c.rules, 6, {0, 1, 3});
  c.init_size = 20;
  c.iterations = 60;
  c.matches = 2;
  c.batch_size = 8;
  c.seed = 7;
  c.history_every = 10;
  return c;
}

const char* kSampleBehavior = R"({"rules":[
  {"var":"my_hp_pct","greater":false,"thr":0.3,"do":"retreat"},
  {"var":"in_opp_range","greater":true,"thr":0.5,"do":"attack"},
  {"var":"opp_hp_pct","greater":true,"thr":0.8,"do":"defend"}]})";

}  // namespace

// ---------------------------------------------------------------- JSON

TEST(json_roundtrip) {
  auto v = json::Value::parse(R"({"a":1,"b":[1,2.5,"x\n中"],"c":{"d":null,"e":true},"f":-3e2})");
  CHECK(v.at("a").as_int() == 1);
  CHECK_NEAR(v.at("b").at(1).as_number(), 2.5, 1e-12);
  CHECK(v.at("b").at(2).as_string() == "x\n中");
  CHECK(v.at("c").at("d").is_null());
  CHECK(v.at("c").at("e").as_bool());
  CHECK_NEAR(v.at("f").as_number(), -300, 1e-12);
  auto again = json::Value::parse(v.dump(2));
  CHECK(again.dump() == v.dump());
  CHECK_THROWS(json::Value::parse("{\"a\":}"));
  CHECK_THROWS(json::Value::parse("[1,2"));
  CHECK_THROWS(json::Value::parse("{} x"));
}

TEST(json_keeps_order_and_big_seed) {
  json::Value v = json::Value::object();
  v["z"] = 1;
  v["a"] = 2;
  CHECK(v.dump() == R"({"z":1,"a":2})");
  json::Value s = json::Value::parse(R"({"seed":"18446744073709551615"})");
  CHECK(s.at("seed").as_u64() == 18446744073709551615ULL);
}

// ---------------------------------------------------------------- 配點(規則書 v0.2 §2)

TEST(allocation_conversion_and_validation) {
  RuleConfig r;
  // 射程 = 1 + 點數×0.5、血量 = 點數×5、攻擊 = 點數、敏捷 = 1 + 點數×0.5
  Stats s = to_stats({4, 10, 12, 14}, r);
  CHECK_NEAR(s.range, 3.0, 1e-12);
  CHECK_NEAR(s.max_hp, 50.0, 1e-12);
  CHECK_NEAR(s.atk, 12.0, 1e-12);
  CHECK_NEAR(s.agi, 8.0, 1e-12);
  CHECK_NEAR(s.def, 0.0, 1e-12);
  CHECK(validate_allocation({10, 10, 10, 10}, r).empty());
  CHECK(!validate_allocation({0, 10, 15, 15}, r).empty());
  CHECK(!validate_allocation({10, 10, 10, 11}, r).empty());
  CHECK(!validate_allocation({10, 10, 10, 9, 1}, r).empty());  // 沒有防禦屬性時不能配防禦點
}

TEST(defense_stat_allocation) {
  RuleConfig r;
  r.defense_stat = true;
  r.total_points = 50;
  CHECK(r.num_stats() == 5);
  CHECK(validate_allocation({10, 10, 10, 10, 10}, r).empty());
  CHECK(!validate_allocation({10, 10, 10, 20, 0}, r).empty());  // 防禦也至少 1 點
  CHECK_NEAR(to_stats({10, 10, 10, 10, 10}, r).def, 5.0, 1e-12);
  Rng rng(3);
  for (int i = 0; i < 500; ++i) CHECK(validate_allocation(random_allocation(r, rng), r).empty());
  // JSON:物件與陣列兩種寫法
  Allocation a = allocation_from_json(json::Value::parse(R"({"range":10,"hp":10,"atk":10,"agi":10,"def":10})"));
  CHECK(a[kDef] == 10);
  CHECK(allocation_from_json(json::Value::parse("[10,10,10,10]"))[kDef] == 0);
  CHECK(!allocation_to_json({10, 10, 10, 10}).find("def"));
}

TEST(random_allocation_is_valid_and_varied) {
  RuleConfig r;
  Rng rng(1);
  std::set<Allocation> seen;
  for (int i = 0; i < 2000; ++i) {
    Allocation a = random_allocation(r, rng);
    CHECK(validate_allocation(a, r).empty());
    seen.insert(a);
  }
  CHECK(seen.size() > 1000);  // 組合數 C(39,3)=9139,應高度分散
}

TEST(mutation_preserves_total_and_minimum) {
  RuleConfig r;
  Rng rng(2);
  Allocation a{1, 1, 1, 37};
  for (int i = 0; i < 5000; ++i) {
    Allocation b = mutate_allocation(a, r, 3, rng);
    CHECK(validate_allocation(b, r).empty());
    int moved = 0;
    for (int k = 0; k < kMaxStats; ++k) moved += std::abs(b[k] - a[k]);
    CHECK(moved >= 2 && moved <= 6);  // 移動 1~3 點:總變化量 2~6
    CHECK(b[kDef] == 0);
    a = b;
  }
}

// ---------------------------------------------------------------- 回合結算

TEST(damage_and_defend_halves) {
  RuleConfig r;
  r.player_spawn = {0, 0};
  r.enemy_spawn = {1, 0};
  // 玩家射程 1.5、atk 10;敵人 atk 6、敏捷 12.5(較高 → 先手)
  GameState s = initial_state(r, {1, 10, 10, 19}, {1, 10, 6, 23}, 5);
  TurnRecord t = resolve_turn(s, {Action::attack(), Action::defend()}, r);
  CHECK_NEAR(s.units[kEnemy].hp, 50 - 10 * 0.5, 1e-9);
  CHECK(t.events.size() == 2);
  CHECK_NEAR(t.damage_dealt[kPlayer], 5.0, 1e-9);
  CHECK(t.order[0] == kEnemy);
  CHECK(!t.order_tiebreak);
}

TEST(defense_stat_reduces_damage_with_minimum) {
  RuleConfig r;
  r.defense_stat = true;
  r.total_points = 50;
  r.player_spawn = {0, 0};
  r.enemy_spawn = {1, 0};
  // 雙方防禦 10 點 = 5;敵人 atk 4 < 防禦 → 單次傷害最低 1
  GameState s = initial_state(r, {1, 10, 10, 19, 10}, {1, 10, 4, 25, 10}, 5);
  resolve_turn(s, {Action::attack(), Action::attack()}, r);
  CHECK_NEAR(s.units[kEnemy].hp, 50 - 5, 1e-9);
  CHECK_NEAR(s.units[kPlayer].hp, 50 - 1, 1e-9);
}

TEST(first_mover_escapes_attack) {
  RuleConfig r;
  r.player_spawn = {0, 0};
  r.enemy_spawn = {1, 0};
  // 敵人敏捷高,先移走;玩家的攻擊在結算時已超出距離 → 落空
  GameState s = initial_state(r, {1, 10, 10, 19}, {1, 10, 6, 23}, 5);
  TurnRecord t = resolve_turn(s, {Action::attack(), Action::move({5, 0})}, r);
  CHECK(t.events[0].kind == "move");
  CHECK(t.events[1].kind == "miss");
  CHECK_NEAR(s.units[kEnemy].hp, 50, 1e-9);
}

TEST(invalid_moves_are_blocked) {
  RuleConfig r;
  GameState s = initial_state(r, {10, 10, 10, 10}, {10, 10, 10, 10}, 1);  // 敏捷 6
  TurnRecord t = resolve_turn(s, {Action::move({6, 6}), Action::move({5, 5})}, r);  // 距離 8.49 > 6
  for (const auto& e : t.events) CHECK(e.kind == "blocked");
  CHECK(s.units[0].pos == (Cell{0, 0}));
  CHECK(s.units[1].pos == (Cell{11, 11}));
  // 不能走進對手所在格
  GameState s2 = initial_state(r, {10, 10, 10, 10}, {10, 10, 10, 10}, 1);
  s2.units[1].pos = {3, 0};
  TurnRecord t2 = resolve_turn(s2, {Action::move({3, 0}), Action::defend()}, r);
  bool blocked = false;
  for (const auto& e : t2.events)
    if (e.actor == 0) blocked = e.kind == "blocked";
  CHECK(blocked);
}

TEST(reachable_cells_respect_agility) {
  RuleConfig r;
  GameState s = initial_state(r, {10, 10, 18, 2}, {10, 10, 10, 10}, 1);  // 敏捷 2
  CHECK(reachable_cells(s, kPlayer, r).size() == 6);  // (0,0)(1,0)(2,0)(0,1)(0,2)(1,1)
  GameState s2 = initial_state(r, {10, 10, 19, 1}, {10, 10, 10, 10}, 1);  // 敏捷 1.5
  CHECK(reachable_cells(s2, kPlayer, r).size() == 4);
}

TEST(dead_unit_does_not_act) {
  RuleConfig r;
  r.player_spawn = {0, 0};
  r.enemy_spawn = {1, 0};
  GameState s = initial_state(r, {1, 1, 30, 8}, {1, 2, 30, 7}, 3);  // 玩家先手、雙方一擊必殺
  TurnRecord t = resolve_turn(s, {Action::attack(), Action::attack()}, r);
  CHECK(s.winner == kPlayerWins);
  CHECK(t.events[1].kind == "skip");
  CHECK(s.units[kPlayer].hp > 0);
}

TEST(draw_after_max_turns) {
  RuleConfig r;
  Policy stay = rules_policy(R"([{"do":"stay"}])");
  BattleResult b = run_battle(r, {10, 10, 10, 10}, stay, {10, 10, 10, 10}, stay, 9, true);
  CHECK(b.winner == kDraw);
  CHECK(b.turns == 50);
  CHECK(b.enemy_score == 0.5);
  CHECK(static_cast<int>(b.trace.size()) == 50);
  CHECK_NEAR(b.avg_distance, std::sqrt(242.0), 1e-9);
  CHECK(b.rule_fires[kEnemy][0] == 50);
  CHECK(b.action_counts[kEnemy][kKindMove] == 50);
  CHECK_NEAR(descriptor_value(b, descriptor_index("move_ratio")), 1.0, 1e-12);
  CHECK(b.trace[0].rule[kPlayer] == 0 && b.trace[0].rule[kEnemy] == 0);
}

// ---------------------------------------------------------------- 行為 DSL

TEST(policy_parsing_and_errors) {
  Policy p = rules_policy(R"({"rules":[{"if":[{"var":"dist_ratio","op":"<=","value":1}],"do":"attack"},{"do":"approach"}]})");
  CHECK(p.rules.size() == 2);
  CHECK_THROWS(rules_policy(R"([{"do":"fly"}])"));
  CHECK_THROWS(rules_policy(R"([{"if":[{"var":"mana","op":">","value":1}],"do":"attack"}])"));
  CHECK_THROWS(rules_policy(R"([{"if":[{"var":"distance","op":"~","value":1}],"do":"attack"}])"));
  Policy q = policy_from_json(policy_to_json(p));
  CHECK(policy_to_json(q).dump() == policy_to_json(p).dump());
}

TEST(unavailable_action_skips_to_next_rule) {
  RuleConfig r;
  GameState s = initial_state(r, {10, 10, 10, 10}, {10, 10, 10, 10}, 1);  // 距離 15.6,打不到
  Rng rng(1);
  Policy p = rules_policy(R"([{"do":"attack"},{"do":"approach"}])");
  Decision d = decide(p, s, kPlayer, r, rng);
  CHECK(d.rule == 1);
  CHECK(d.action.type == ActionType::Move);
  s.units[1].pos = {1, 1};
  Decision d2 = decide(p, s, kPlayer, r, rng);
  CHECK(d2.rule == 0);
  CHECK(d2.action.type == ActionType::Attack);
  // 沒有任何規則可執行 → 原地不動,rule = -1
  Policy only_attack = rules_policy(R"([{"do":"attack"}])");
  s.units[1].pos = {11, 11};
  Decision d3 = decide(only_attack, s, kPlayer, r, rng);
  CHECK(d3.rule == -1);
}

TEST(approach_and_kite_moves) {
  RuleConfig r;
  GameState s = initial_state(r, {10, 10, 10, 10}, {12, 10, 8, 10}, 1);
  Rng rng(1);
  Decision a = decide(rules_policy(R"([{"do":"approach"}])"), s, kPlayer, r, rng);
  CHECK(a.action.type == ActionType::Move);
  CHECK(distance(a.action.to, s.units[1].pos) < s.dist());
  // 敵人射程 7:風箏應移到距離 <= 7 的最遠格
  s.units[0].pos = {4, 4};
  s.units[1].pos = {5, 5};
  Decision k = decide(rules_policy(R"([{"do":"kite"}])"), s, kEnemy, r, rng);
  double d = distance(k.action.to, s.units[0].pos);
  CHECK(d <= 7.0 + 1e-9);
  CHECK(d > 5.0);
}

TEST(builtin_bots_valid) {
  RuleConfig r;
  auto bots = builtin_bots(r);
  CHECK(bots.size() == 6);
  std::set<std::string> ids;
  for (const auto& b : bots) {
    CHECK(validate_allocation(b.allocation, r).empty());
    ids.insert(b.id);
  }
  CHECK(ids == (std::set<std::string>{"warrior", "archer", "tank", "glass_cannon", "assassin", "novice"}));
  // 規則書範例:戰士 2/14/14/10
  CHECK(bots[0].allocation == (Allocation{2, 14, 14, 10}));
  r.total_points = 30;
  for (const auto& b : builtin_bots(r)) CHECK(validate_allocation(b.allocation, r).empty());
  r.total_points = 50;
  r.defense_stat = true;
  for (const auto& b : builtin_bots(r)) CHECK(validate_allocation(b.allocation, r).empty());
}

// ---------------------------------------------------------------- 敵人基因(規則書 v0.2 §3)

TEST(behavior_compiles_with_default_action) {
  Behavior b = gene_behavior(kSampleBehavior);
  CHECK(b.rules.size() == 3);
  Policy p = behavior_policy(b);
  CHECK(p.rules.size() == 4);
  CHECK(p.rules.back().action == "approach_attack");
  CHECK(p.rules.back().all.empty());
  CHECK(p.rules[0].all[0].op == "<");
  CHECK(behavior_policy(Behavior{}).rules.size() == 1);  // 無規則 = 一律靠近並攻擊
  CHECK(behavior_from_json(behavior_to_json(b)) == b);
}

TEST(behavior_json_errors) {
  CHECK_THROWS(gene_behavior(R"({"rules":[{"var":"turn","greater":true,"thr":0.5,"do":"attack"}]})"));
  CHECK_THROWS(gene_behavior(R"({"rules":[{"var":"my_hp_pct","greater":true,"thr":1.5,"do":"attack"}]})"));
  CHECK_THROWS(gene_behavior(R"({"rules":[{"var":"my_hp_pct","greater":true,"thr":0.5,"do":"kite"}]})"));
  std::string seven = "[";
  for (int i = 0; i < 7; ++i) seven += std::string(i ? "," : "") + R"({"var":"my_hp_pct","thr":0.5,"do":"attack"})";
  CHECK_THROWS(gene_behavior((seven + "]").c_str()));
}

TEST(behavior_mutation_stays_valid) {
  Rng rng(11);
  std::set<std::string> ops;
  Behavior b = random_behavior(rng, kMaxGeneRules);
  for (int i = 0; i < 5000; ++i) {
    std::string op;
    Behavior m = mutate_behavior(b, rng, kMaxGeneRules, &op);
    ops.insert(op);
    CHECK(static_cast<int>(m.rules.size()) <= kMaxGeneRules);
    for (const auto& g : m.rules) CHECK(g.thr >= 0 && g.thr <= 1);
    // 經 JSON 驗證應仍合法
    CHECK(behavior_from_json(behavior_to_json(m)) == m);
    b = m;
  }
  for (const char* op : {"threshold", "flip", "var", "action", "swap", "rerandom", "add", "remove"}) CHECK(ops.count(op));
  Behavior empty;
  CHECK(mutate_behavior(empty, rng, 0).rules.empty());  // 上限 0 時不會產生規則
}

// ---------------------------------------------------------------- 戰鬥

TEST(battle_is_deterministic) {
  RuleConfig r;
  Policy ep = behavior_policy(gene_behavior(kSampleBehavior));
  for (const auto& bot : builtin_bots(r)) {
    auto a = run_battle(r, bot.allocation, bot.policy, {8, 12, 12, 8}, ep, 123, true);
    auto b = run_battle(r, bot.allocation, bot.policy, {8, 12, 12, 8}, ep, 123, true);
    CHECK(a.winner == b.winner);
    CHECK(a.turns == b.turns);
    CHECK(a.trace.size() == b.trace.size());
    CHECK(turn_to_json(a.trace.back()).dump() == turn_to_json(b.trace.back()).dump());
  }
}

TEST(rule_fires_and_action_ratios) {
  RuleConfig r;
  Policy ep = behavior_policy(gene_behavior(kSampleBehavior));
  for (const auto& bot : builtin_bots(r)) {
    BattleResult b = run_battle(r, bot.allocation, bot.policy, {8, 12, 12, 8}, ep, 5, true);
    for (int side = 0; side < 2; ++side) {
      int fires = 0, acts = 0;
      for (int f : b.rule_fires[side]) fires += f;
      for (int c : b.action_counts[side]) acts += c;
      CHECK(fires == b.turns);
      CHECK(acts == b.turns);
    }
    CHECK(b.rule_fires[kEnemy].back() == 0);  // 預設動作永遠成立,不會出現「沒有規則成立」
    double sum = 0;
    for (const char* n : {"attack_ratio", "move_ratio", "defend_ratio"}) sum += descriptor_value(b, descriptor_index(n));
    CHECK_NEAR(sum, 1.0, 1e-9);
    for (std::size_t t = 0; t < b.trace.size(); ++t) CHECK(b.trace[t].rule[kEnemy] >= 0);
  }
}

TEST(step_mode_matches_full_battle) {
  // 試玩逐步結算與整場模擬在相同種子下必須一致
  RuleConfig r;
  Behavior beh = gene_behavior(kSampleBehavior);
  Policy ep = behavior_policy(beh);
  for (const auto& bot : builtin_bots(r)) {
    BattleResult full = run_battle(r, bot.allocation, bot.policy, {9, 13, 10, 8}, ep, 77, true);
    GameState s = initial_state(r, bot.allocation, {9, 13, 10, 8}, 77);
    for (const auto& t : full.trace) {
      // 經過 JSON 來回,模擬後端保存狀態
      s = state_from_json(json::Value::parse(state_to_json(s).dump()), r);
      CHECK(!s.over());
      Rng prng = decision_rng(s, kPlayer);
      Decision pd = decide(bot.policy, s, kPlayer, r, prng);
      TurnRecord st = step_turn(s, pd.action, behavior_policy(behavior_from_json(behavior_to_json(beh))), r);
      st.rule[kPlayer] = pd.rule;
      CHECK(turn_to_json(st).dump() == turn_to_json(t).dump());
    }
    CHECK(s.winner == full.winner);
  }
}

TEST(descriptors_and_cells) {
  RuleConfig r;
  CHECK(descriptor_defs().size() == 6);
  CHECK(descriptor_index("attack_ratio") == 3);
  CHECK(descriptor_index("nope") == -1);
  DescriptorSpace sp = default_descriptor_space(r, 6, {0, 1, 3});
  CHECK_NEAR(sp.lo[1], 1.0, 1e-12);
  CHECK_NEAR(sp.hi[1], 8.0, 1e-12);
  CHECK(sp.cell_of({1, 1, 0}) == (std::array<int, 3>{0, 0, 0}));
  CHECK(sp.cell_of({50, 8, 1}) == (std::array<int, 3>{5, 5, 5}));
  CHECK(sp.cell_of({-5, -1, -1}) == (std::array<int, 3>{0, 0, 0}));
  CHECK(sp.total_cells() == 216);
}

// ---------------------------------------------------------------- MAP-Elites

TEST(archive_keeps_fitter) {
  RuleConfig r;
  Archive a(default_descriptor_space(r, 6, {0, 1, 3}));
  Elite e1;
  e1.cell = {1, 2, 3};
  e1.fitness = 0.3;
  Elite e2 = e1;
  e2.fitness = 0.2;
  Elite e3 = e1;
  e3.fitness = 0.9;
  CHECK(a.try_insert(e1));
  CHECK(!a.try_insert(e2));
  CHECK(a.try_insert(e3));
  CHECK(a.filled() == 1);
  CHECK_NEAR(a.at({1, 2, 3})->fitness, 0.9, 1e-12);
}

TEST(map_elites_runs_and_is_thread_independent) {
  for (bool behavior : {false, true}) {
    EvoConfig c = small_config();
    c.evolve_behavior = behavior;
    c.calibrate = behavior;
    c.threads = 1;
    RunResult a = run_map_elites(c);
    c.threads = 6;
    RunResult b = run_map_elites(c);
    CHECK(a.evaluations == 80);
    CHECK(a.archive.filled() > 0);
    CHECK(a.archive.filled() == b.archive.filled());
    CHECK(run_to_json(c, a).at("elites").dump() == run_to_json(c, b).at("elites").dump());
    bool any_rules = false;
    for (const Elite* e : a.archive.elites()) {
      CHECK(validate_allocation(e->genome.alloc, c.rules).empty());
      CHECK(e->eval.games == 12);
      CHECK(e->fitness >= 0 && e->fitness <= 1);
      CHECK(e->eval.rule_fires.size() == e->genome.behavior.rules.size() + 1);
      any_rules = any_rules || !e->genome.behavior.rules.empty();
    }
    CHECK(any_rules == behavior);  // 只演化配點時,行為固定為預設
    CHECK(a.archive.space().calibrated == behavior);
    CHECK(!a.history.empty());
    CHECK(a.history.back().evaluations == 80);
  }
}

TEST(calibration_uses_initial_population) {
  EvoConfig c = small_config();
  c.evolve_behavior = true;
  c.calibrate = true;
  c.iterations = 0;
  RunResult r = run_map_elites(c);
  const DescriptorSpace& sp = r.archive.space();
  for (int d = 0; d < kArchiveDims; ++d) CHECK(sp.lo[d] < sp.hi[d]);
  // 校準後的範圍應涵蓋多數初始個體 → 至少用到多個格子
  CHECK(r.archive.filled() > 3);
  EvoConfig eff = effective_config(c, r);
  CHECK(eff.space.calibrated);
}

TEST(band_fitness) {
  EvoConfig c = small_config();
  c.fitness = FitnessMode::Band;
  Evaluation e;
  e.win_rate = 0.7;
  CHECK_NEAR(fitness_of(e, c), -0.2, 1e-12);
  e.win_rate = 0.5;
  CHECK_NEAR(fitness_of(e, c), 0.0, 1e-12);
}

TEST(coevolution_updates_bots) {
  EvoConfig c = small_config();
  c.evolve_behavior = true;
  c.coevolution.enabled = true;
  c.coevolution.every_k = 40;
  c.coevolution.trials = 2;
  RunResult r = run_map_elites(c);
  CHECK(r.coevolution.size() == 1);  // 在第 40 次評估時觸發(第 80 次為結尾不觸發)
  for (const auto& b : r.final_bots) CHECK(validate_allocation(b.allocation, c.rules).empty());
  for (std::size_t i = 0; i < r.coevolution[0].before.size(); ++i)
    CHECK(r.coevolution[0].bot_win_rate_after[i] >= r.coevolution[0].bot_win_rate_before[i]);
}

TEST(evo_config_from_json) {
  auto v = json::Value::parse(R"({"phase":2,"bots":["warrior","archer"],"init_size":5,"iterations":5,
     "genes":["allocation","behavior"],"max_rules":4,
     "descriptors":{"bins":4,"names":["turns","attack_ratio","defend_ratio"],"calibrate":true},
     "rules":{"per_point":{"hp":4}},"seed":"99"})");
  EvoConfig c = evo_config_from_json(v);
  CHECK(c.fitness == FitnessMode::Band);
  CHECK(c.bots.size() == 2);
  CHECK(c.evolve_behavior);
  CHECK(c.max_rules == 4);
  CHECK(c.calibrate);
  CHECK(c.space.bins == 4);
  CHECK(c.space.dims == (std::array<int, 3>{0, 3, 5}));
  CHECK_NEAR(c.rules.per_point[kHp], 4.0, 1e-12);
  CHECK(c.seed == 99);
  CHECK_THROWS(evo_config_from_json(json::Value::parse(R"({"bots":["ninja"]})")));
  CHECK_THROWS(evo_config_from_json(json::Value::parse(R"({"genes":["allocation","skills"]})")));
  CHECK_THROWS(evo_config_from_json(json::Value::parse(R"({"genes":["behavior"]})")));
  CHECK_THROWS(evo_config_from_json(json::Value::parse(R"({"descriptors":{"names":["turns","turns","avg_distance"]}})")));
  CHECK_THROWS(evo_config_from_json(json::Value::parse(R"({"descriptors":{"names":["turns","speed","avg_distance"]}})")));
  CHECK_THROWS(evo_config_from_json(json::Value::parse(R"({"max_rules":7})")));
}

TEST(outputs_written) {
  EvoConfig c = small_config();
  c.evolve_behavior = true;
  RunResult r = run_map_elites(c);
  auto dir = std::filesystem::temp_directory_path() / "mohny_test_outputs";
  std::filesystem::remove_all(dir);
  write_run_outputs(dir.string(), c, r);
  for (const char* f : {"archive.json", "archive.csv", "history.csv", "summary.json", "config.json", "heatcube.html",
                        "report.md"})
    CHECK(std::filesystem::exists(dir / f));
  auto archive = json::Value::parse(read_text_file((dir / "archive.json").string()));
  CHECK(archive.at("elites").size() == static_cast<std::size_t>(r.archive.filled()));
  const auto& e0 = archive.at("elites").at(0);
  CHECK(e0.find("behavior") && e0.find("rule_fires") && e0.find("dead_rules"));
  CHECK(e0.find("description") && e0.find("tags") && e0.find("school"));
  CHECK(archive.at("analysis").at("schools").size() >= 1);
  CHECK(read_text_file((dir / "report.md").string()).find("# Archive 分析報告") == 0);
  std::string html = read_text_file((dir / "heatcube.html").string());
  CHECK(html.find("__MOHNY_DATA__") == std::string::npos);
  CHECK(html.find("const DATA = {") != std::string::npos);
  // config.json 應能再讀回成相同設定
  EvoConfig again = evo_config_from_json(json::Value::parse(read_text_file((dir / "config.json").string())));
  CHECK(to_json(again).dump() == to_json(c).dump());
  std::filesystem::remove_all(dir);
}

TEST(balance_loop) {
  BalanceConfig bc;
  bc.evolve = small_config();
  bc.evolve.init_size = 10;
  bc.evolve.iterations = 10;
  bc.outer_iterations = 3;
  bc.patience = 10;
  bc.method = "hill_climb";
  bc.value_samples = 0;
  bc.tune = {{"hp", 2, 10}, {"base_range", 0, 3}};
  auto dir = std::filesystem::temp_directory_path() / "mohny_test_balance";
  std::filesystem::remove_all(dir);
  BalanceResult r = run_balance(bc, dir.string());
  CHECK(r.steps.size() == 3);
  CHECK(r.versions >= 1);
  CHECK(std::filesystem::exists(dir / "versions/v1/archive.json"));
  CHECK(std::filesystem::exists(dir / "best/heatcube.html"));
  CHECK(std::filesystem::exists(dir / "balance_log.csv"));
  for (const auto& s : r.steps) {
    CHECK(get_param(s.rules, "hp") >= 2 && get_param(s.rules, "hp") <= 10);
    CHECK(get_param(s.rules, "base_range") >= 0 && get_param(s.rules, "base_range") <= 3);
  }
  RuleConfig rc;
  set_param(rc, "def", 0.7);
  set_param(rc, "min_damage", 2);
  CHECK_NEAR(rc.per_point[kDef], 0.7, 1e-12);
  CHECK_NEAR(rc.min_damage, 2, 1e-12);
  CHECK_THROWS(set_param(rc, "base_speed", 1));
  std::filesystem::remove_all(dir);
}

TEST(point_values_measure_imbalance) {
  RuleConfig r;
  auto bots = builtin_bots(r);
  PointValues a = measure_point_values(r, bots, {}, 200, 4, 42, 1);
  PointValues b = measure_point_values(r, bots, {}, 200, 4, 42, 6);
  CHECK(a.samples == 200);
  for (int i = 0; i < r.num_stats(); ++i) {
    CHECK(a.value[i] == b.value[i]);  // 與執行緒數無關
    CHECK(a.stderr_[i] > 0);
  }
  // 預設換算下,固定「靠近並攻擊」的敵人:攻擊力每點價值遠高於敏捷
  CHECK(a.value[kAtk] > a.value[kAgi] + 0.01);
  CHECK(a.gap > 0.01);
  CHECK(a.r2 > 0 && a.r2 <= 1);
  // 無截距模型:β 的平均約等於「平均勝率 ÷ P」
  CHECK_NEAR(a.mean_value * r.num_stats() * (static_cast<double>(r.total_points) / r.num_stats()), a.mean_win_rate, 0.05);
  CHECK_THROWS(measure_point_values(r, bots, {}, 3, 4, 42));
}

TEST(equalize_balance) {
  BalanceConfig bc;
  bc.evolve = small_config();
  bc.evolve.init_size = 10;
  bc.evolve.iterations = 10;
  bc.outer_iterations = 4;
  bc.patience = 10;
  bc.value_samples = 60;
  bc.tune = {{"range", 0.25, 1.5}, {"hp", 1, 10}, {"agi", 0.25, 1.5}};
  auto dir = std::filesystem::temp_directory_path() / "mohny_test_equalize";
  std::filesystem::remove_all(dir);
  BalanceResult r = run_balance(bc, dir.string());
  CHECK(!r.steps.empty());
  CHECK(r.steps[0].values.samples == 60);
  // 第 1 步依每點價值移動:價值低於平均的敏捷換算應調高
  if (r.steps.size() > 1 && r.steps[0].values.value[kAgi] < r.steps[0].values.mean_value)
    CHECK(r.steps[1].rules.per_point[kAgi] > r.steps[0].rules.per_point[kAgi]);
  for (const auto& s : r.steps) CHECK(s.rules.per_point[kAtk] == 1.0);  // 攻擊力不在調整清單中
  auto bal = json::Value::parse(read_text_file((dir / "balance.json").string()));
  CHECK(bal.at("method").as_string() == "equalize");
  CHECK(bal.find("point_values") && bal.find("unfixable"));
  for (const auto& u : bal.at("unfixable").as_array()) CHECK(!u.at("reason").as_string().empty());
  std::filesystem::remove_all(dir);
  // equalize 只能調每點換算
  CHECK_THROWS(balance_config_from_json(json::Value::parse(
      R"({"evolve":{},"method":"equalize","tune":{"base_agi":[0,3]}})")));
  CHECK_THROWS(balance_config_from_json(json::Value::parse(R"({"evolve":{},"tune":{"def":[0.1,2]}})")));
  BalanceConfig d = balance_config_from_json(json::Value::parse(R"({"evolve":{}})"));
  CHECK(d.method == "equalize");
  CHECK(d.tune.size() == 3);  // range、hp、agi;攻擊力固定為單位
}

TEST(describe_archive_profiles_and_schools) {
  EvoConfig c = small_config();
  c.evolve_behavior = true;
  c.iterations = 120;
  RunResult r = run_map_elites(c);
  ArchiveDescription a = describe_archive(r.archive, c, r.final_bots);
  ArchiveDescription b = describe_archive(r.archive, c, r.final_bots);
  CHECK(to_json(a).dump() == to_json(b).dump());  // 可重現
  CHECK(a.elites.size() == static_cast<std::size_t>(r.archive.filled()));
  std::size_t members = 0;
  for (const auto& s : a.schools) {
    members += s.members.size();
    CHECK(!s.name.empty() && !s.summary.empty());
    CHECK(s.representative > 0);
  }
  CHECK(members == a.elites.size());
  const auto list = r.archive.elites();
  for (std::size_t i = 0; i < a.elites.size(); ++i) {
    CHECK(a.elites[i].elite_id == list[i]->id);
    CHECK(a.elites[i].school >= 1 && a.elites[i].school <= static_cast<int>(a.schools.size()));
    CHECK(a.elites[i].tags.size() >= 2);
    CHECK(a.elites[i].description.find("對 bot 群勝率") != std::string::npos);
  }
  CHECK(!a.overview.empty());
}

int main(int argc, char** argv) {
  const char* filter = argc > 1 ? argv[1] : nullptr;
  int run = 0;
  for (const auto& t : registry()) {
    if (filter && !std::strstr(t.name, filter)) continue;
    int before = g_failures;
    try {
      t.fn();
    } catch (const std::exception& e) {
      std::printf("    EXCEPTION: %s\n", e.what());
      ++g_failures;
    }
    std::printf("%s %s\n", g_failures == before ? "[ OK ]" : "[FAIL]", t.name);
    ++run;
  }
  std::printf("\n%d 項測試,%s\n", run, g_failures ? "有失敗" : "全部通過");
  return g_failures ? 1 : 0;
}
