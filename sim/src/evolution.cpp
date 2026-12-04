#include "mohny/evolution.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <mutex>
#include <thread>

namespace mohny {

// ---------------------------------------------------------------- 描述子空間

std::array<int, kArchiveDims> DescriptorSpace::cell_of(const Descriptors& d) const {
  std::array<int, kArchiveDims> c{};
  for (int i = 0; i < kArchiveDims; ++i) {
    double span = hi[i] - lo[i];
    double t = span > 0 ? (d[i] - lo[i]) / span : 0;
    int idx = static_cast<int>(std::floor(t * bins));
    c[i] = std::clamp(idx, 0, bins - 1);
  }
  return c;
}

std::pair<double, double> default_descriptor_range(int index, const RuleConfig& r) {
  switch (index) {
    case 0: return {1.0, static_cast<double>(r.max_turns)};
    case 1: return {1.0, 8.0};  // 規則書:平均距離實測約 1~8
    case 2:
      return {0.0, r.base[kAtk] + (r.total_points - (r.num_stats() - 1) * r.min_points) * r.per_point[kAtk]};
    default: return {0.0, 1.0};  // 行動比例
  }
}

DescriptorSpace default_descriptor_space(const RuleConfig& r, int bins, std::array<int, kArchiveDims> dims) {
  DescriptorSpace s;
  s.bins = bins;
  s.dims = dims;
  for (int i = 0; i < kArchiveDims; ++i) std::tie(s.lo[i], s.hi[i]) = default_descriptor_range(dims[i], r);
  return s;
}

// ---------------------------------------------------------------- 設定

EvoConfig evo_config_from_json(const json::Value& v) {
  EvoConfig c;
  c.rules = rules_from_json(v.find("rules") ? v.at("rules") : json::Value());

  // phase 捷徑:1 = 平衡(最大化勝率),2 = 找行為(勝率落在區間)
  int phase = v.get_int("phase", 1);
  c.fitness = phase == 2 ? FitnessMode::Band : FitnessMode::WinRate;
  if (auto* f = v.find("fitness")) {
    std::string fs = f->as_string();
    if (fs == "winrate") c.fitness = FitnessMode::WinRate;
    else if (fs == "band") c.fitness = FitnessMode::Band;
    else throw json::Error("fitness 需為 winrate 或 band");
  }
  if (auto* b = v.find("band")) {
    c.band_target = b->get_number("target", c.band_target);
    c.band_lo = b->get_number("lo", c.band_lo);
    c.band_hi = b->get_number("hi", c.band_hi);
  }

  // 演化範圍
  if (auto* g = v.find("genes")) {
    bool alloc = false;
    for (const auto& x : g->as_array()) {
      const std::string& n = x.as_string();
      if (n == "allocation") alloc = true;
      else if (n == "behavior") c.evolve_behavior = true;
      else if (n == "skills") throw json::Error("技能組尚未設計(規則書 §9),目前無法演化");
      else throw json::Error("未知的基因部分:" + n);
    }
    if (!alloc) throw json::Error("genes 必須包含 allocation(演化範圍依序加入,配點一定會演化)");
  }
  c.max_rules = v.get_int("max_rules", c.max_rules);
  if (c.max_rules < 0 || c.max_rules > kMaxGeneRules)
    throw json::Error("max_rules 需在 0~" + std::to_string(kMaxGeneRules));
  if (auto* fb = v.find("enemy_behavior")) c.fixed_behavior = behavior_from_json(*fb, c.max_rules);

  auto builtins = builtin_bots(c.rules);
  if (auto* bots = v.find("bots")) {
    for (const auto& bj : bots->as_array()) {
      if (bj.is_string()) {
        auto it = std::find_if(builtins.begin(), builtins.end(), [&](const BotSpec& b) { return b.id == bj.as_string(); });
        if (it == builtins.end()) throw json::Error("未知的內建 bot:" + bj.as_string());
        c.bots.push_back(*it);
      } else {
        c.bots.push_back(bot_from_json(bj, c.rules));
      }
    }
  } else {
    c.bots = builtins;
  }
  if (c.bots.empty()) throw json::Error("玩家 bot 群不可為空");

  c.init_size = v.get_int("init_size", c.init_size);
  c.iterations = v.get_int("iterations", c.iterations);
  c.matches = v.get_int("matches", c.matches);
  c.mutation_k = v.get_int("mutation_k", c.mutation_k);
  c.batch_size = v.get_int("batch_size", c.batch_size);
  c.threads = v.get_int("threads", c.threads);
  if (auto* s = v.find("seed")) c.seed = s->as_u64();
  c.history_every = v.get_int("history_every", c.history_every);
  if (c.init_size < 1 || c.iterations < 0 || c.matches < 1 || c.batch_size < 1 || c.mutation_k < 1 ||
      c.history_every < 1)
    throw json::Error("init_size/matches/batch_size/mutation_k/history_every 需 >= 1,iterations >= 0");

  int bins = 6;
  std::array<int, kArchiveDims> dims{0, 1, 3};
  const json::Value* d = v.find("descriptors");
  if (d) {
    bins = d->get_int("bins", bins);
    if (auto* names = d->find("names")) {
      if (names->size() != kArchiveDims) throw json::Error("descriptors.names 需剛好 3 個");
      for (int i = 0; i < kArchiveDims; ++i) {
        int idx = descriptor_index(names->at(static_cast<std::size_t>(i)).as_string());
        if (idx < 0) throw json::Error("未知的描述子:" + names->at(static_cast<std::size_t>(i)).as_string());
        dims[i] = idx;
      }
      if (dims[0] == dims[1] || dims[0] == dims[2] || dims[1] == dims[2]) throw json::Error("描述子不可重複");
    }
    c.calibrate = d->get_bool("calibrate", false);
    c.calibrate_pct = d->get_number("calibrate_pct", c.calibrate_pct);
  }
  if (bins < 1) throw json::Error("descriptors.bins 需 >= 1");
  c.space = default_descriptor_space(c.rules, bins, dims);
  if (d) {
    if (auto* lo = d->find("lo"))
      for (int i = 0; i < kArchiveDims; ++i) c.space.lo[i] = lo->at(static_cast<std::size_t>(i)).as_number();
    if (auto* hi = d->find("hi"))
      for (int i = 0; i < kArchiveDims; ++i) c.space.hi[i] = hi->at(static_cast<std::size_t>(i)).as_number();
  }

  if (auto* co = v.find("coevolution")) {
    c.coevolution.enabled = co->get_bool("enabled", c.coevolution.enabled);
    c.coevolution.every_k = co->get_int("every_k", c.coevolution.every_k);
    c.coevolution.trials = co->get_int("trials", c.coevolution.trials);
    if (c.coevolution.every_k < 1) throw json::Error("coevolution.every_k 需 >= 1");
  }
  return c;
}

json::Value to_json(const EvoConfig& c) {
  json::Value v = json::Value::object();
  v["rules"] = to_json(c.rules);
  v["fitness"] = c.fitness == FitnessMode::WinRate ? "winrate" : "band";
  json::Value band = json::Value::object();
  band["target"] = c.band_target;
  band["lo"] = c.band_lo;
  band["hi"] = c.band_hi;
  v["band"] = band;
  v["genes"] = c.evolve_behavior ? json::Value::Array{"allocation", "behavior"} : json::Value::Array{"allocation"};
  v["max_rules"] = c.max_rules;
  v["enemy_behavior"] = behavior_to_json(c.fixed_behavior);
  json::Value bots = json::Value::array();
  for (const auto& b : c.bots) bots.push_back(bot_to_json(b));
  v["bots"] = bots;
  v["init_size"] = c.init_size;
  v["iterations"] = c.iterations;
  v["matches"] = c.matches;
  v["mutation_k"] = c.mutation_k;
  v["batch_size"] = c.batch_size;
  v["threads"] = c.threads;
  v["seed"] = std::to_string(c.seed);
  json::Value d = json::Value::object();
  d["bins"] = c.space.bins;
  json::Value names = json::Value::array(), labels = json::Value::array();
  for (int i : c.space.dims) {
    names.push_back(descriptor_defs()[static_cast<std::size_t>(i)].name);
    labels.push_back(descriptor_defs()[static_cast<std::size_t>(i)].label);
  }
  d["names"] = names;
  d["labels"] = labels;
  d["lo"] = json::Value::Array{c.space.lo[0], c.space.lo[1], c.space.lo[2]};
  d["hi"] = json::Value::Array{c.space.hi[0], c.space.hi[1], c.space.hi[2]};
  d["calibrate"] = c.calibrate;
  d["calibrate_pct"] = c.calibrate_pct;
  d["calibrated"] = c.space.calibrated;
  v["descriptors"] = d;
  json::Value co = json::Value::object();
  co["enabled"] = c.coevolution.enabled;
  co["every_k"] = c.coevolution.every_k;
  co["trials"] = c.coevolution.trials;
  v["coevolution"] = co;
  v["history_every"] = c.history_every;
  return v;
}

// ---------------------------------------------------------------- 評估

std::uint64_t match_seed(std::uint64_t run_seed, int bot_index, int match_index) {
  return mix_seed({run_seed, 0xBA77, static_cast<std::uint64_t>(bot_index), static_cast<std::uint64_t>(match_index)});
}

namespace {

struct BotEval {
  double score_sum = 0;
  std::vector<double> desc_sum;
  std::vector<int> rule_fires;
  int wins = 0, draws = 0, losses = 0;
};

BotEval eval_vs_bot(const RuleConfig& r, const Policy& enemy_policy, const Allocation& enemy, const BotSpec& bot,
                    int bot_index, int matches, std::uint64_t seed) {
  BotEval out;
  const std::size_t nd = descriptor_defs().size();
  out.desc_sum.assign(nd, 0.0);
  out.rule_fires.assign(enemy_policy.rules.size() + 1, 0);
  for (int m = 0; m < matches; ++m) {
    BattleResult b = run_battle(r, bot.allocation, bot.policy, enemy, enemy_policy, match_seed(seed, bot_index, m),
                                false);
    out.score_sum += b.enemy_score;
    for (std::size_t i = 0; i < nd; ++i) out.desc_sum[i] += descriptor_value(b, static_cast<int>(i));
    for (std::size_t i = 0; i < out.rule_fires.size(); ++i) out.rule_fires[i] += b.rule_fires[kEnemy][i];
    if (b.winner == kEnemyWins) ++out.wins;
    else if (b.winner == kDraw) ++out.draws;
    else ++out.losses;
  }
  return out;
}

}  // namespace

Evaluation evaluate_enemy(const RuleConfig& r, const Genome& enemy, const std::vector<BotSpec>& bots, int matches,
                          std::uint64_t seed, const std::array<int, kArchiveDims>& dims) {
  const Policy policy = behavior_policy(enemy.behavior);
  const std::size_t nd = descriptor_defs().size();
  Evaluation e;
  e.all_desc.assign(nd, 0.0);
  e.rule_fires.assign(policy.rules.size(), 0);  // 每條規則 + 預設動作(預設動作永遠成立,不會出現「無規則」)
  double score = 0;
  for (std::size_t b = 0; b < bots.size(); ++b) {
    BotEval be = eval_vs_bot(r, policy, enemy.alloc, bots[b], static_cast<int>(b), matches, seed);
    score += be.score_sum;
    Descriptors bd{};
    for (int i = 0; i < kArchiveDims; ++i) bd[i] = be.desc_sum[static_cast<std::size_t>(dims[i])] / matches;
    for (std::size_t i = 0; i < nd; ++i) e.all_desc[i] += be.desc_sum[i];
    for (std::size_t i = 0; i < e.rule_fires.size(); ++i) e.rule_fires[i] += be.rule_fires[i];
    e.per_bot_win_rate.push_back(be.score_sum / matches);
    e.per_bot_desc.push_back(bd);
    e.wins += be.wins;
    e.draws += be.draws;
    e.losses += be.losses;
  }
  e.games = static_cast<int>(bots.size()) * matches;
  e.win_rate = score / e.games;
  for (auto& x : e.all_desc) x /= e.games;
  for (int i = 0; i < kArchiveDims; ++i) e.desc[i] = e.all_desc[static_cast<std::size_t>(dims[i])];
  return e;
}

double fitness_of(const Evaluation& e, const EvoConfig& c) {
  if (c.fitness == FitnessMode::WinRate) return e.win_rate;
  return -std::fabs(e.win_rate - c.band_target);
}

// ---------------------------------------------------------------- Archive

bool Archive::try_insert(const Elite& e) {
  auto& slot = cells_[static_cast<std::size_t>(space_.flat_index(e.cell))];
  if (!slot || e.fitness > slot->fitness) {
    slot = e;
    return true;
  }
  return false;
}

std::vector<const Elite*> Archive::elites() const {
  std::vector<const Elite*> out;
  for (const auto& c : cells_)
    if (c) out.push_back(&*c);
  return out;
}

int Archive::filled() const {
  return static_cast<int>(std::count_if(cells_.begin(), cells_.end(), [](const auto& c) { return c.has_value(); }));
}

void Archive::reset(DescriptorSpace space) {
  space_ = space;
  cells_.assign(static_cast<std::size_t>(space.total_cells()), std::nullopt);
}

namespace {

double fitness_floor(const EvoConfig& c) {
  return c.fitness == FitnessMode::WinRate ? 0.0 : -std::max(c.band_target, 1.0 - c.band_target);
}

bool in_band(const EvoConfig& c, double wr) { return wr >= c.band_lo - 1e-9 && wr <= c.band_hi + 1e-9; }

HistoryRow history_row(const Archive& a, const EvoConfig& c, int evaluations) {
  HistoryRow h;
  h.evaluations = evaluations;
  auto el = a.elites();
  h.filled = static_cast<int>(el.size());
  h.coverage = a.coverage();
  if (el.empty()) return h;
  h.max_fitness = -1e18;
  double sum = 0;
  const double floor = fitness_floor(c);
  for (const Elite* e : el) {
    h.max_fitness = std::max(h.max_fitness, e->fitness);
    h.max_win_rate = std::max(h.max_win_rate, e->eval.win_rate);
    sum += e->fitness;
    h.qd_score += e->fitness - floor;
    if (in_band(c, e->eval.win_rate)) ++h.in_band;
  }
  h.mean_fitness = sum / static_cast<double>(el.size());
  return h;
}

}  // namespace

ArchiveMetrics compute_metrics(const Archive& a, const EvoConfig& c) {
  ArchiveMetrics m;
  auto el = a.elites();
  m.filled = static_cast<int>(el.size());
  m.coverage = a.coverage();
  for (auto& h : m.stat_histogram) h.assign(static_cast<std::size_t>(c.rules.total_points + 1), 0);
  m.desc_mean.assign(descriptor_defs().size(), 0.0);
  if (el.empty()) return m;
  m.max_fitness = -1e18;
  m.min_win_rate = 1e18;
  double wr_sum = 0;
  for (const Elite* e : el) {
    if (e->fitness > m.max_fitness) {
      m.max_fitness = e->fitness;
      m.best_elite_id = e->id;
    }
    m.max_win_rate = std::max(m.max_win_rate, e->eval.win_rate);
    m.min_win_rate = std::min(m.min_win_rate, e->eval.win_rate);
    wr_sum += e->eval.win_rate;
    if (in_band(c, e->eval.win_rate)) ++m.in_band;
    for (int i = 0; i < kMaxStats; ++i) {
      m.stat_mean[i] += e->genome.alloc[i];
      int p = std::clamp(e->genome.alloc[i], 0, c.rules.total_points);
      ++m.stat_histogram[i][static_cast<std::size_t>(p)];
    }
    const int nr = static_cast<int>(e->genome.behavior.rules.size());
    m.total_rules += nr;
    for (int i = 0; i < nr; ++i)
      if (e->eval.rule_fires[static_cast<std::size_t>(i)] == 0) ++m.dead_rules;
    for (std::size_t i = 0; i < m.desc_mean.size(); ++i) m.desc_mean[i] += e->eval.all_desc[i];
  }
  const double n = static_cast<double>(el.size());
  m.mean_win_rate = wr_sum / n;
  double var = 0;
  for (const Elite* e : el) var += (e->eval.win_rate - m.mean_win_rate) * (e->eval.win_rate - m.mean_win_rate);
  m.win_rate_variance = var / n;
  for (int i = 0; i < kMaxStats; ++i) {
    m.stat_mean[i] /= n;
    m.stat_share[i] = m.stat_mean[i] / c.rules.total_points;
  }
  m.mean_rules = m.total_rules / n;
  for (auto& x : m.desc_mean) x /= n;
  return m;
}

json::Value to_json(const ArchiveMetrics& m, const EvoConfig& c) {
  json::Value v = json::Value::object();
  v["filled"] = m.filled;
  v["coverage"] = m.coverage;
  v["max_fitness"] = m.max_fitness;
  v["max_win_rate"] = m.max_win_rate;
  v["min_win_rate"] = m.min_win_rate;
  v["mean_win_rate"] = m.mean_win_rate;
  v["win_rate_variance"] = m.win_rate_variance;
  v["in_band"] = m.in_band;
  v["best_elite_id"] = m.best_elite_id;
  json::Value mean = json::Value::object(), share = json::Value::object(), hist = json::Value::object();
  for (int i = 0; i < c.rules.num_stats(); ++i) {
    mean[kStatNames[i]] = m.stat_mean[i];
    share[kStatNames[i]] = m.stat_share[i];
    json::Value h = json::Value::array();
    for (int x : m.stat_histogram[i]) h.push_back(x);
    hist[kStatNames[i]] = h;
  }
  v["stat_mean"] = mean;
  v["stat_share"] = share;
  v["stat_histogram"] = hist;
  v["mean_rules"] = m.mean_rules;
  v["total_rules"] = m.total_rules;
  v["dead_rules"] = m.dead_rules;
  json::Value dm = json::Value::object();
  for (std::size_t i = 0; i < m.desc_mean.size(); ++i) dm[descriptor_defs()[i].name] = m.desc_mean[i];
  v["descriptor_mean"] = dm;
  return v;
}

// ---------------------------------------------------------------- 平行

int resolve_threads(int requested) {
  if (requested > 0) return requested;
  unsigned hw = std::thread::hardware_concurrency();
  return hw ? static_cast<int>(hw) : 4;
}

void parallel_for(int n, int threads, const std::function<void(int)>& fn) {
  threads = std::min(resolve_threads(threads), n);
  if (threads <= 1) {
    for (int i = 0; i < n; ++i) fn(i);
    return;
  }
  std::atomic<int> next{0};
  std::exception_ptr error;
  std::mutex error_mu;
  std::vector<std::thread> pool;
  for (int t = 0; t < threads; ++t) {
    pool.emplace_back([&] {
      while (true) {
        int i = next.fetch_add(1);
        if (i >= n) return;
        try {
          fn(i);
        } catch (...) {
          std::lock_guard lock(error_mu);
          if (!error) error = std::current_exception();
        }
      }
    });
  }
  for (auto& th : pool) th.join();
  if (error) std::rethrow_exception(error);
}

// ---------------------------------------------------------------- 主迴圈

namespace {

// 協同演化:每個 bot 以爬山法嘗試突變配點,取對 archive 菁英勝率較高者;之後重新評估 archive
CoevolutionEvent coevolve(Archive& archive, std::vector<BotSpec>& bots, const EvoConfig& c, int evaluations) {
  CoevolutionEvent ev;
  ev.evaluations = evaluations;
  std::vector<Genome> enemies;
  for (const Elite* e : archive.elites()) enemies.push_back(e->genome);
  if (enemies.empty()) return ev;
  std::vector<Policy> policies;
  for (const auto& g : enemies) policies.push_back(behavior_policy(g.behavior));
  Rng rng(mix_seed({c.seed, 0xC0E, static_cast<std::uint64_t>(evaluations)}));

  auto bot_win_rate = [&](const BotSpec& bot, int bot_index) {
    std::vector<double> scores(enemies.size());
    parallel_for(static_cast<int>(enemies.size()), c.threads, [&](int i) {
      auto ui = static_cast<std::size_t>(i);
      BotEval be = eval_vs_bot(c.rules, policies[ui], enemies[ui].alloc, bot, bot_index, c.matches, c.seed);
      scores[ui] = 1.0 - be.score_sum / c.matches;
    });
    double s = 0;
    for (double x : scores) s += x;
    return s / static_cast<double>(scores.size());
  };

  for (std::size_t b = 0; b < bots.size(); ++b) {
    ev.before.push_back(bots[b].allocation);
    double best = bot_win_rate(bots[b], static_cast<int>(b));
    ev.bot_win_rate_before.push_back(best);
    for (int t = 0; t < c.coevolution.trials; ++t) {
      BotSpec cand = bots[b];
      cand.allocation = mutate_allocation(bots[b].allocation, c.rules, c.mutation_k, rng);
      double wr = bot_win_rate(cand, static_cast<int>(b));
      if (wr > best) {
        best = wr;
        bots[b] = cand;
      }
    }
    ev.after.push_back(bots[b].allocation);
    ev.bot_win_rate_after.push_back(best);
  }

  // bot 群改變後,重新評估 archive 內的敵人並重建
  std::vector<Elite> old;
  for (const Elite* e : archive.elites()) old.push_back(*e);
  parallel_for(static_cast<int>(old.size()), c.threads, [&](int i) {
    Elite& e = old[static_cast<std::size_t>(i)];
    e.eval = evaluate_enemy(c.rules, e.genome, bots, c.matches, c.seed, archive.space().dims);
    e.fitness = fitness_of(e.eval, c);
    e.cell = archive.space().cell_of(e.eval.desc);
  });
  archive.reset(archive.space());
  for (const auto& e : old) archive.try_insert(e);
  return ev;
}

double percentile(std::vector<double> v, double p) {
  std::sort(v.begin(), v.end());
  double pos = std::clamp(p, 0.0, 1.0) * static_cast<double>(v.size() - 1);
  std::size_t i = static_cast<std::size_t>(std::floor(pos));
  std::size_t j = std::min(i + 1, v.size() - 1);
  return v[i] + (v[j] - v[i]) * (pos - static_cast<double>(i));
}

// 依初始族群的實測分布決定分格範圍(規則書 §4)
DescriptorSpace calibrated_space(const DescriptorSpace& base, const std::vector<Evaluation>& evals, double pct) {
  DescriptorSpace s = base;
  for (int d = 0; d < kArchiveDims; ++d) {
    std::vector<double> xs;
    for (const auto& e : evals) xs.push_back(e.desc[d]);
    double lo = percentile(xs, pct), hi = percentile(xs, 1 - pct);
    if (hi - lo < 1e-6) hi = lo + 1e-3;
    s.lo[d] = lo;
    s.hi[d] = hi;
  }
  s.calibrated = true;
  return s;
}

}  // namespace

RunResult run_map_elites(const EvoConfig& c, const ProgressFn& progress) {
  RunResult res{Archive(c.space), {}, c.bots, {}, {}, 0};
  Archive& archive = res.archive;
  std::vector<BotSpec>& bots = res.final_bots;
  Rng rng(mix_seed({c.seed, 0xE70}));
  const int total = c.init_size + c.iterations;
  int done = 0;
  int next_id = 0;
  int next_coevo = c.coevolution.every_k;

  auto insert_all = [&](std::vector<Genome>& genomes, std::vector<Evaluation>& evals) {
    for (std::size_t i = 0; i < genomes.size(); ++i) {
      Elite e;
      e.id = next_id++;
      e.genome = std::move(genomes[i]);
      e.eval = std::move(evals[i]);
      e.fitness = fitness_of(e.eval, c);
      e.cell = archive.space().cell_of(e.eval.desc);
      e.born = ++done;
      archive.try_insert(e);
      if (done % c.history_every == 0 || done == total) res.history.push_back(history_row(archive, c, done));
    }
  };
  auto evaluate_all = [&](const std::vector<Genome>& genomes) {
    std::vector<Evaluation> evals(genomes.size());
    parallel_for(static_cast<int>(genomes.size()), c.threads, [&](int i) {
      auto ui = static_cast<std::size_t>(i);
      evals[ui] = evaluate_enemy(c.rules, genomes[ui], bots, c.matches, c.seed, c.space.dims);
    });
    return evals;
  };
  auto maybe_coevolve = [&] {
    if (!c.coevolution.enabled) return;
    if (done >= next_coevo && done < total) res.coevolution.push_back(coevolve(archive, bots, c, done));
    while (next_coevo <= done) next_coevo += c.coevolution.every_k;
  };

  // 1. 隨機生成 N 個敵人(整批評估,必要時用其分布校準分格範圍)
  {
    std::vector<Genome> genomes(static_cast<std::size_t>(c.init_size));
    for (auto& g : genomes) {
      g.alloc = random_allocation(c.rules, rng);
      g.behavior = c.evolve_behavior ? random_behavior(rng, c.max_rules) : c.fixed_behavior;
    }
    auto evals = evaluate_all(genomes);
    if (c.calibrate) archive.reset(calibrated_space(c.space, evals, c.calibrate_pct));
    insert_all(genomes, evals);
    maybe_coevolve();
    if (progress) progress(done, total, archive);
  }

  // 2~4. 迭代:從 archive 挑 elite → 突變(配點或行為模式擇一)→ 評估 → 放入
  while (done < total) {
    int n = std::min(c.batch_size, total - done);
    if (c.coevolution.enabled) n = std::min(n, std::max(1, next_coevo - done));
    auto parents = archive.elites();  // 批次開始時的快照
    std::vector<Genome> genomes(static_cast<std::size_t>(n));
    for (auto& g : genomes) {
      if (parents.empty()) {
        g.alloc = random_allocation(c.rules, rng);
        g.behavior = c.evolve_behavior ? random_behavior(rng, c.max_rules) : c.fixed_behavior;
        continue;
      }
      const Elite* p = parents[static_cast<std::size_t>(rng.uniform_int(static_cast<int>(parents.size())))];
      g = p->genome;
      if (c.evolve_behavior && rng.uniform() < 0.5)
        g.behavior = mutate_behavior(g.behavior, rng, c.max_rules);
      else
        g.alloc = mutate_allocation(g.alloc, c.rules, c.mutation_k, rng);
    }
    auto evals = evaluate_all(genomes);
    insert_all(genomes, evals);
    maybe_coevolve();
    if (progress) progress(done, total, archive);
  }
  res.evaluations = done;
  res.metrics = compute_metrics(archive, c);
  return res;
}

EvoConfig effective_config(const EvoConfig& c, const RunResult& r) {
  EvoConfig e = c;
  e.space = r.archive.space();
  return e;
}

}  // namespace mohny
