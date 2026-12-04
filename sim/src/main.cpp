// mohny CLI:演化主迴圈與模擬核心的命令列入口。
//
//   mohny evolve  --config FILE --out DIR [--threads N] [--quiet]   MAP-Elites 一次執行
//   mohny balance --config FILE --out DIR [--threads N] [--quiet]   階段一平衡外層迴圈
//   mohny battle    < JSON   單場戰鬥(含逐回合紀錄,供重播)
//   mohny evaluate  < JSON   評估一個敵人對 bot 群
//   mohny matchups  < JSON   bot 之間的克制矩陣
//   mohny point-values < JSON  每點價值:每項配點每 1 點平均換到多少勝率
//   mohny play-start < JSON  建立試玩初始狀態
//   mohny step      < JSON   試玩:玩家給定行動,敵人自動決策,結算一回合
//   mohny validate-bot < JSON / validate-behavior < JSON
//   mohny info [--stdin]     內建 bot、DSL 變數/行動、基因規則、描述子、預設設定
//                            (--stdin:從 stdin 讀 {"rules":{...}},以該規則產生預設值)
//
// 敵人一律以 {"allocation": {...}, "behavior": {"rules": [...]}} 表示;behavior 省略時為「一律靠近並攻擊」。
#include <chrono>
#include <cstring>
#include <iostream>
#include <iterator>
#include <map>
#include <string>

#include "mohny/balance.hpp"
#include "mohny/battle.hpp"
#include "mohny/evolution.hpp"
#include "mohny/report.hpp"

using namespace mohny;

namespace {

using Clock = std::chrono::steady_clock;

struct Args {
  std::string cmd;
  std::map<std::string, std::string> opts;
  bool has(const std::string& k) const { return opts.count(k) > 0; }
  std::string get(const std::string& k, const std::string& def = "") const {
    auto it = opts.find(k);
    return it == opts.end() ? def : it->second;
  }
};

Args parse_args(int argc, char** argv) {
  Args a;
  if (argc > 1) a.cmd = argv[1];
  for (int i = 2; i < argc; ++i) {
    std::string s = argv[i];
    if (s.rfind("--", 0) != 0) throw std::runtime_error("無法辨識的參數:" + s);
    std::string key = s.substr(2);
    if (i + 1 < argc && std::strncmp(argv[i + 1], "--", 2) != 0)
      a.opts[key] = argv[++i];
    else
      a.opts[key] = "1";
  }
  return a;
}

json::Value read_stdin_json() {
  std::string text((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
  return json::Value::parse(text);
}

RuleConfig rules_of(const json::Value& req) {
  return rules_from_json(req.find("rules") ? req.at("rules") : json::Value());
}

Allocation checked_allocation(const json::Value& v, const RuleConfig& r, const std::string& who) {
  Allocation a = allocation_from_json(v);
  std::string err = validate_allocation(a, r);
  if (!err.empty()) throw json::Error(who + err);
  return a;
}

Genome enemy_of(const json::Value& enemy, const RuleConfig& r) {
  Genome g;
  g.alloc = checked_allocation(enemy.at("allocation"), r, "敵人");
  if (const json::Value* b = enemy.find("behavior")) g.behavior = behavior_from_json(*b);
  return g;
}

json::Value enemy_json(const Genome& g) {
  json::Value v = json::Value::object();
  v["allocation"] = allocation_to_json(g.alloc);
  v["behavior"] = behavior_to_json(g.behavior);
  return v;
}

BotSpec bot_of(const json::Value& v, const RuleConfig& r) {
  if (v.is_string()) {
    for (auto& b : builtin_bots(r))
      if (b.id == v.as_string()) return b;
    throw json::Error("未知的內建 bot:" + v.as_string());
  }
  return bot_from_json(v, r);
}

std::vector<BotSpec> bots_of(const json::Value& req, const RuleConfig& r) {
  std::vector<BotSpec> bots;
  if (auto* bj = req.find("bots"))
    for (const auto& b : bj->as_array()) bots.push_back(bot_of(b, r));
  else
    bots = builtin_bots(r);
  if (bots.empty()) throw json::Error("bots 不可為空");
  return bots;
}

std::uint64_t seed_of(const json::Value& req, std::uint64_t def) {
  const json::Value* s = req.find("seed");
  return s && !s->is_null() ? s->as_u64() : def;
}

json::Value reachable_json(const GameState& s, int side, const RuleConfig& r) {
  json::Value cells = json::Value::array();
  for (Cell c : reachable_cells(s, side, r)) cells.push_back(cell_to_json(c));
  return cells;
}

void print(const json::Value& v) { std::cout << v.dump() << "\n"; }

// ---------------------------------------------------------------- 指令

int cmd_evolve(const Args& a) {
  if (!a.has("config") || !a.has("out")) throw std::runtime_error("用法:mohny evolve --config FILE --out DIR");
  EvoConfig c = evo_config_from_json(json::Value::parse(read_text_file(a.get("config"))));
  if (a.has("threads")) c.threads = std::stoi(a.get("threads"));
  const std::string out = a.get("out");
  const bool quiet = a.has("quiet");
  ensure_dir(out);
  auto t0 = Clock::now();
  auto last = t0 - std::chrono::seconds(10);
  auto write_progress = [&](const std::string& status, int done, int total, const Archive* ar) {
    json::Value p = json::Value::object();
    p["kind"] = "evolve";
    p["status"] = status;
    p["done"] = done;
    p["total"] = total;
    if (ar) {
      p["filled"] = ar->filled();
      p["coverage"] = ar->coverage();
    }
    p["elapsed_sec"] = std::chrono::duration<double>(Clock::now() - t0).count();
    write_text_file(out + "/progress.json", p.dump());
  };
  write_progress("running", 0, c.init_size + c.iterations, nullptr);
  RunResult r = run_map_elites(c, [&](int done, int total, const Archive& ar) {
    auto now = Clock::now();
    if (now - last < std::chrono::milliseconds(500) && done < total) return;
    last = now;
    write_progress("running", done, total, &ar);
    if (!quiet)
      std::cerr << "\r評估 " << done << "/" << total << "  覆蓋率 " << ar.filled() << "/" << ar.space().total_cells()
                << std::flush;
  });
  if (!quiet) std::cerr << "\n";
  write_run_outputs(out, c, r);
  write_progress("done", r.evaluations, r.evaluations, &r.archive);
  if (!quiet) {
    std::cerr << "完成:覆蓋率 " << r.metrics.coverage * 100 << "%,最高 fitness " << r.metrics.max_fitness
              << ",最高勝率 " << r.metrics.max_win_rate << "\n輸出:" << out << "\n";
  }
  return 0;
}

int cmd_balance(const Args& a) {
  if (!a.has("config") || !a.has("out")) throw std::runtime_error("用法:mohny balance --config FILE --out DIR");
  BalanceConfig c = balance_config_from_json(json::Value::parse(read_text_file(a.get("config"))));
  if (a.has("threads")) c.evolve.threads = std::stoi(a.get("threads"));
  const std::string out = a.get("out");
  const bool quiet = a.has("quiet");
  ensure_dir(out);
  auto t0 = Clock::now();
  auto last = t0 - std::chrono::seconds(10);
  auto write_progress = [&](const std::string& status, int od, int ot, int id, int it) {
    json::Value p = json::Value::object();
    p["kind"] = "balance";
    p["status"] = status;
    p["outer_done"] = od;
    p["outer_total"] = ot;
    p["inner_done"] = id;
    p["inner_total"] = it;
    p["done"] = od * it + id;
    p["total"] = ot * it;
    p["elapsed_sec"] = std::chrono::duration<double>(Clock::now() - t0).count();
    write_text_file(out + "/progress.json", p.dump());
  };
  const int inner_total = c.evolve.init_size + c.evolve.iterations;
  write_progress("running", 0, c.outer_iterations, 0, inner_total);
  BalanceResult r = run_balance(c, out, [&](int od, int ot, int id, int it) {
    auto now = Clock::now();
    if (now - last < std::chrono::milliseconds(500)) return;
    last = now;
    write_progress("running", od, ot, id, it);
    if (!quiet) std::cerr << "\r外層 " << od + 1 << "/" << ot << "  評估 " << id << "/" << it << std::flush;
  });
  int outer_done = static_cast<int>(r.steps.size());
  write_progress("done", outer_done, outer_done, inner_total, inner_total);
  if (!quiet)
    std::cerr << "\n完成:" << r.stop_reason << ";最佳分數 " << r.best_score << ",保存 " << r.versions
              << " 個版本\n輸出:" << out << "\n";
  return 0;
}

int cmd_battle() {
  json::Value req = read_stdin_json();
  RuleConfig r = rules_of(req);
  Genome enemy = enemy_of(req.at("enemy"), r);
  BotSpec bot = bot_of(req.at("player"), r);
  std::uint64_t seed = seed_of(req, 1);
  BattleResult b = run_battle(r, bot.allocation, bot.policy, enemy.alloc, behavior_policy(enemy.behavior), seed, true);
  json::Value out = battle_to_json(b, initial_state(r, bot.allocation, enemy.alloc, seed), r);
  json::Value setup = json::Value::object();
  setup["player"] = bot_to_json(bot);
  setup["enemy"] = enemy_json(enemy);
  setup["seed"] = std::to_string(seed);
  out["setup"] = setup;
  print(out);
  return 0;
}

int cmd_evaluate() {
  json::Value req = read_stdin_json();
  RuleConfig r = rules_of(req);
  Genome enemy = enemy_of(req.at("enemy"), r);
  std::vector<BotSpec> bots = bots_of(req, r);
  int matches = req.get_int("matches", 5);
  if (matches < 1) throw json::Error("matches 需 >= 1");
  std::uint64_t seed = seed_of(req, 42);
  Evaluation e = evaluate_enemy(r, enemy, bots, matches, seed, {0, 1, 3});
  json::Value out = json::Value::object();
  out["win_rate"] = e.win_rate;
  out["wins"] = e.wins;
  out["draws"] = e.draws;
  out["losses"] = e.losses;
  out["games"] = e.games;
  json::Value d = json::Value::object();
  for (std::size_t i = 0; i < e.all_desc.size(); ++i) d[descriptor_defs()[i].name] = e.all_desc[i];
  out["descriptors"] = d;
  json::Value fires = json::Value::array();
  for (int f : e.rule_fires) fires.push_back(f);
  out["rule_fires"] = fires;
  json::Value per = json::Value::array();
  for (std::size_t b = 0; b < bots.size(); ++b) {
    json::Value pb = json::Value::object();
    pb["bot"] = bots[b].id.empty() ? bots[b].name : bots[b].id;
    pb["name"] = bots[b].name;
    pb["win_rate"] = e.per_bot_win_rate[b];
    json::Value seeds = json::Value::array();
    for (int m = 0; m < matches; ++m) seeds.push_back(std::to_string(match_seed(seed, static_cast<int>(b), m)));
    pb["match_seeds"] = seeds;
    per.push_back(pb);
  }
  out["per_bot"] = per;
  print(out);
  return 0;
}

// 克制矩陣:matrix[a][b] = bot a 對 bot b 的勝率(平手計 draw_score)。
// 出生點不對稱,所以兩邊各當一次玩家方再平均。
int cmd_matchups() {
  json::Value req = read_stdin_json();
  RuleConfig r = rules_of(req);
  std::vector<BotSpec> bots = bots_of(req, r);
  int matches = req.get_int("matches", 20);
  if (matches < 1) throw json::Error("matches 需 >= 1");
  std::uint64_t seed = seed_of(req, 42);
  const int n = static_cast<int>(bots.size());
  // 每一對 (a < b) 只模擬一次,另一格為 1 − 勝率,矩陣因此互補一致;對角線(鏡像對戰)定為 0.5
  std::vector<std::pair<int, int>> pairs;
  for (int a = 0; a < n; ++a)
    for (int b = a + 1; b < n; ++b) pairs.emplace_back(a, b);
  std::vector<double> score(static_cast<std::size_t>(n * n), 0.5);
  parallel_for(static_cast<int>(pairs.size()), 0, [&](int idx) {
    auto [a, b] = pairs[static_cast<std::size_t>(idx)];
    const BotSpec& A = bots[static_cast<std::size_t>(a)];
    const BotSpec& Bt = bots[static_cast<std::size_t>(b)];
    double s = 0;
    for (int m = 0; m < matches; ++m) {
      std::uint64_t sd = mix_seed({seed, 0x3A7C, static_cast<std::uint64_t>(a), static_cast<std::uint64_t>(b),
                                   static_cast<std::uint64_t>(m)});
      // A 當玩家方:enemy_score 是 B 的得分
      s += 1.0 - run_battle(r, A.allocation, A.policy, Bt.allocation, Bt.policy, sd, false).enemy_score;
      // A 當敵人方(同一個種子)
      s += run_battle(r, Bt.allocation, Bt.policy, A.allocation, A.policy, sd, false).enemy_score;
    }
    double wr = s / (2.0 * matches);
    score[static_cast<std::size_t>(a * n + b)] = wr;
    score[static_cast<std::size_t>(b * n + a)] = 1.0 - wr;
  });
  json::Value out = json::Value::object();
  json::Value names = json::Value::array(), ids = json::Value::array();
  for (const auto& b : bots) {
    names.push_back(b.name);
    ids.push_back(b.id.empty() ? b.name : b.id);
  }
  out["names"] = names;
  out["ids"] = ids;
  json::Value matrix = json::Value::array();
  for (int a = 0; a < n; ++a) {
    json::Value row = json::Value::array();
    for (int b = 0; b < n; ++b) row.push_back(score[static_cast<std::size_t>(a * n + b)]);
    matrix.push_back(row);
  }
  out["matrix"] = matrix;
  out["matches"] = matches;
  print(out);
  return 0;
}

json::Value play_payload(const GameState& s, const RuleConfig& r) {
  json::Value out = json::Value::object();
  out["state"] = state_to_json(s);
  out["over"] = s.over();
  out["reachable"] = reachable_json(s, kPlayer, r);
  return out;
}

int cmd_play_start() {
  json::Value req = read_stdin_json();
  RuleConfig r = rules_of(req);
  Allocation pa = checked_allocation(req.at("player_allocation"), r, "玩家");
  Genome enemy = enemy_of(req.at("enemy"), r);
  GameState s = initial_state(r, pa, enemy.alloc, seed_of(req, 1));
  json::Value out = play_payload(s, r);
  out["rules"] = to_json(r);
  out["enemy"] = enemy_json(enemy);
  print(out);
  return 0;
}

int cmd_step() {
  json::Value req = read_stdin_json();
  RuleConfig r = rules_of(req);
  GameState s = state_from_json(req.at("state"), r);
  if (s.over()) throw json::Error("對戰已結束");
  Action act = action_from_json(req.at("action"));
  Genome enemy = enemy_of(req.at("enemy"), r);
  TurnRecord t = step_turn(s, act, behavior_policy(enemy.behavior), r);
  json::Value out = play_payload(s, r);
  out["turn"] = turn_to_json(t);
  print(out);
  return 0;
}

int cmd_validate_bot() {
  json::Value req = read_stdin_json();
  RuleConfig r = rules_of(req);
  json::Value out = json::Value::object();
  try {
    BotSpec b = bot_from_json(req.at("bot"), r);
    out["ok"] = true;
    out["bot"] = bot_to_json(b);
  } catch (const std::exception& e) {
    out["ok"] = false;
    out["error"] = e.what();
  }
  print(out);
  return 0;
}

int cmd_validate_behavior() {
  json::Value req = read_stdin_json();
  json::Value out = json::Value::object();
  try {
    Behavior b = behavior_from_json(req.at("behavior"));
    out["ok"] = true;
    out["behavior"] = behavior_to_json(b);
  } catch (const std::exception& e) {
    out["ok"] = false;
    out["error"] = e.what();
  }
  print(out);
  return 0;
}

json::Value pairs_json(const std::vector<std::pair<std::string, std::string>>& list) {
  json::Value arr = json::Value::array();
  for (const auto& [k, d] : list) {
    json::Value x = json::Value::object();
    x["name"] = k;
    x["description"] = d;
    arr.push_back(x);
  }
  return arr;
}

// 每點價值:{rules?, bots?, behavior?, samples?, matches?, seed?, threads?}
int cmd_point_values() {
  json::Value req = read_stdin_json();
  RuleConfig r = rules_of(req);
  std::vector<BotSpec> bots = bots_of(req, r);
  Behavior behavior;
  if (const json::Value* b = req.find("behavior")) behavior = behavior_from_json(*b);
  int samples = req.get_int("samples", 300);
  int matches = req.get_int("matches", 6);
  if (matches < 1) throw json::Error("matches 需 >= 1");
  PointValues pv = measure_point_values(r, bots, behavior, samples, matches, seed_of(req, 42), req.get_int("threads", 0));
  json::Value out = to_json(pv, r);
  out["rules"] = to_json(r);
  out["matches"] = matches;
  print(out);
  return 0;
}

int cmd_info(const Args& a) {
  RuleConfig r;
  if (a.has("stdin")) r = rules_of(read_stdin_json());
  json::Value out = json::Value::object();
  out["rules"] = to_json(r);
  json::Value bots = json::Value::array();
  for (const auto& b : builtin_bots(r)) bots.push_back(bot_to_json(b));
  out["bots"] = bots;
  out["variables"] = pairs_json(policy_variables());
  out["actions"] = pairs_json(policy_actions());
  json::Value gene = json::Value::object();
  gene["variables"] = pairs_json(gene_variables());
  gene["actions"] = pairs_json(gene_actions());
  gene["max_rules"] = kMaxGeneRules;
  gene["default_action"] = kDefaultGeneAction;
  out["gene"] = gene;
  json::Value descs = json::Value::array();
  for (std::size_t i = 0; i < descriptor_defs().size(); ++i) {
    json::Value d = json::Value::object();
    d["name"] = descriptor_defs()[i].name;
    d["label"] = descriptor_defs()[i].label;
    auto [lo, hi] = default_descriptor_range(static_cast<int>(i), r);
    d["lo"] = lo;
    d["hi"] = hi;
    descs.push_back(d);
  }
  out["descriptors"] = descs;
  EvoConfig ec;
  ec.rules = r;
  ec.bots = builtin_bots(r);
  ec.space = default_descriptor_space(r, 6, {0, 1, 3});
  out["default_evolve"] = to_json(ec);
  print(out);
  return 0;
}

void usage() {
  std::cerr << "用法:mohny <evolve|balance|battle|evaluate|matchups|point-values|play-start|step|validate-bot|validate-behavior|info>\n"
               "  evolve  --config FILE --out DIR [--threads N] [--quiet]\n"
               "  balance --config FILE --out DIR [--threads N] [--quiet]\n"
               "  其餘指令從 stdin 讀 JSON、輸出 JSON\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::ios::sync_with_stdio(false);
  try {
    Args a = parse_args(argc, argv);
    if (a.cmd == "evolve") return cmd_evolve(a);
    if (a.cmd == "balance") return cmd_balance(a);
    if (a.cmd == "battle") return cmd_battle();
    if (a.cmd == "evaluate") return cmd_evaluate();
    if (a.cmd == "matchups") return cmd_matchups();
    if (a.cmd == "point-values") return cmd_point_values();
    if (a.cmd == "play-start") return cmd_play_start();
    if (a.cmd == "step") return cmd_step();
    if (a.cmd == "validate-bot") return cmd_validate_bot();
    if (a.cmd == "validate-behavior") return cmd_validate_behavior();
    if (a.cmd == "info") return cmd_info(a);
    usage();
    return 2;
  } catch (const std::exception& e) {
    std::cerr << "錯誤:" << e.what() << "\n";
    return 1;
  }
}
