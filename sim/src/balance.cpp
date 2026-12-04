#include "mohny/balance.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "mohny/report.hpp"

namespace mohny {

namespace {
int stat_index(const std::string& n) {
  for (int i = 0; i < kMaxStats; ++i)
    if (n == kStatNames[i]) return i;
  return -1;
}

const char* stat_label(int i) {
  static const char* labels[kMaxStats] = {"攻擊距離", "血量", "攻擊力", "敏捷", "防禦力"};
  return labels[i];
}
}  // namespace

// 可調參數:每點換算(range/hp/atk/agi/def)、基礎值(base_range 等)、defend_multiplier、min_damage
double get_param(const RuleConfig& r, const std::string& n) {
  if (int i = stat_index(n); i >= 0) return r.per_point[i];
  if (n.rfind("base_", 0) == 0)
    if (int i = stat_index(n.substr(5)); i >= 0) return r.base[i];
  if (n == "defend_multiplier") return r.defend_multiplier;
  if (n == "min_damage") return r.min_damage;
  throw json::Error("不可調整的參數:" + n);
}

void set_param(RuleConfig& r, const std::string& n, double v) {
  if (int i = stat_index(n); i >= 0) {
    r.per_point[i] = v;
    return;
  }
  if (n.rfind("base_", 0) == 0) {
    if (int i = stat_index(n.substr(5)); i >= 0) {
      r.base[i] = v;
      return;
    }
  }
  if (n == "defend_multiplier") r.defend_multiplier = v;
  else if (n == "min_damage") r.min_damage = v;
  else throw json::Error("不可調整的參數:" + n);
}

// ---------------------------------------------------------------- 每點價值

namespace {

// 解 n×n 線性系統的反矩陣(Gauss-Jordan,部分選主元);奇異時回傳 false
bool invert(std::vector<std::vector<double>>& a, std::vector<std::vector<double>>& inv) {
  const std::size_t n = a.size();
  inv.assign(n, std::vector<double>(n, 0.0));
  for (std::size_t i = 0; i < n; ++i) inv[i][i] = 1.0;
  for (std::size_t col = 0; col < n; ++col) {
    std::size_t piv = col;
    for (std::size_t r = col + 1; r < n; ++r)
      if (std::fabs(a[r][col]) > std::fabs(a[piv][col])) piv = r;
    if (std::fabs(a[piv][col]) < 1e-12) return false;
    std::swap(a[piv], a[col]);
    std::swap(inv[piv], inv[col]);
    const double d = a[col][col];
    for (std::size_t j = 0; j < n; ++j) {
      a[col][j] /= d;
      inv[col][j] /= d;
    }
    for (std::size_t r = 0; r < n; ++r) {
      if (r == col) continue;
      const double f = a[r][col];
      if (f == 0) continue;
      for (std::size_t j = 0; j < n; ++j) {
        a[r][j] -= f * a[col][j];
        inv[r][j] -= f * inv[col][j];
      }
    }
  }
  return true;
}

}  // namespace

PointValues measure_point_values(const RuleConfig& rules, const std::vector<BotSpec>& bots, const Behavior& behavior,
                                 int samples, int matches, std::uint64_t seed, int threads) {
  const int n = rules.num_stats();
  if (samples < n + 2) throw json::Error("每點價值的抽樣數需 >= " + std::to_string(n + 2));
  if (bots.empty()) throw json::Error("bots 不可為空");
  // 抽樣配點只取決於種子與 P,換算改變時沿用同一批(共同亂數,比較才公平)
  Rng rng(mix_seed({seed, 0x9017}));
  std::vector<Genome> enemies(static_cast<std::size_t>(samples));
  for (auto& g : enemies) {
    g.alloc = random_allocation(rules, rng);
    g.behavior = behavior;
  }
  std::vector<double> wr(static_cast<std::size_t>(samples));
  parallel_for(samples, threads, [&](int i) {
    wr[static_cast<std::size_t>(i)] =
        evaluate_enemy(rules, enemies[static_cast<std::size_t>(i)], bots, matches, seed, {0, 1, 3}).win_rate;
  });

  // 無截距最小平方法:X'X β = X'y
  std::vector<std::vector<double>> xtx(static_cast<std::size_t>(n), std::vector<double>(static_cast<std::size_t>(n), 0.0));
  std::vector<double> xty(static_cast<std::size_t>(n), 0.0);
  for (int s = 0; s < samples; ++s) {
    const Allocation& a = enemies[static_cast<std::size_t>(s)].alloc;
    for (int i = 0; i < n; ++i) {
      for (int j = 0; j < n; ++j) xtx[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] += a[i] * a[j];
      xty[static_cast<std::size_t>(i)] += a[i] * wr[static_cast<std::size_t>(s)];
    }
  }
  std::vector<std::vector<double>> inv;
  auto work = xtx;
  if (!invert(work, inv)) throw json::Error("每點價值無法估計(配點樣本退化)");

  PointValues pv;
  pv.samples = samples;
  for (int i = 0; i < n; ++i) {
    double b = 0;
    for (int j = 0; j < n; ++j) b += inv[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] * xty[static_cast<std::size_t>(j)];
    pv.value[i] = b;
  }
  double mean = 0;
  for (double y : wr) mean += y;
  mean /= samples;
  double sse = 0, sst = 0;
  for (int s = 0; s < samples; ++s) {
    const Allocation& a = enemies[static_cast<std::size_t>(s)].alloc;
    double pred = 0;
    for (int i = 0; i < n; ++i) pred += pv.value[i] * a[i];
    const double y = wr[static_cast<std::size_t>(s)];
    sse += (y - pred) * (y - pred);
    sst += (y - mean) * (y - mean);
  }
  pv.mean_win_rate = mean;
  pv.r2 = sst > 0 ? 1.0 - sse / sst : 0.0;
  const double sigma2 = sse / std::max(1, samples - n);
  double lo = 1e18, hi = -1e18, sum = 0;
  for (int i = 0; i < n; ++i) {
    pv.stderr_[i] = std::sqrt(std::max(0.0, sigma2 * inv[static_cast<std::size_t>(i)][static_cast<std::size_t>(i)]));
    lo = std::min(lo, pv.value[i]);
    hi = std::max(hi, pv.value[i]);
    sum += pv.value[i];
  }
  pv.mean_value = sum / n;
  pv.gap = hi - lo;
  return pv;
}

json::Value to_json(const PointValues& v, const RuleConfig& rules) {
  json::Value out = json::Value::object();
  out["samples"] = v.samples;
  out["mean_win_rate"] = v.mean_win_rate;
  out["r2"] = v.r2;
  out["mean_value"] = v.mean_value;
  out["gap"] = v.gap;
  json::Value val = json::Value::object(), se = json::Value::object();
  for (int i = 0; i < rules.num_stats(); ++i) {
    val[kStatNames[i]] = v.value[i];
    se[kStatNames[i]] = v.stderr_[i];
  }
  out["values"] = val;
  out["stderr"] = se;
  return out;
}

// ---------------------------------------------------------------- 設定

BalanceConfig balance_config_from_json(const json::Value& v) {
  BalanceConfig c;
  const json::Value& ev = v.at("evolve");
  c.evolve = evo_config_from_json(ev);
  c.evolve.fitness = FitnessMode::WinRate;  // 階段一:fitness = 勝率
  c.evolve.coevolution.enabled = false;     // 階段一:協同演化關閉
  const json::Value* d = ev.find("descriptors");
  c.auto_descriptor_space = !(d && (d->contains("lo") || d->contains("hi")));
  c.outer_iterations = v.get_int("outer_iterations", c.outer_iterations);
  c.method = v.get_string("method", c.method);
  if (c.method != "equalize" && c.method != "hill_climb" && c.method != "random")
    throw json::Error("method 需為 equalize、hill_climb 或 random");
  c.sigma = v.get_number("sigma", c.sigma);
  c.step = v.get_number("step", c.step);
  c.value_samples = v.get_int("value_samples", c.value_samples);
  c.value_weight = v.get_number("value_weight", c.value_weight);
  c.value_tolerance = v.get_number("value_tolerance", c.value_tolerance);
  if (auto* t = v.find("tune")) {
    for (const auto& [name, range] : t->as_object()) {
      TunableParam p{name, range.at(0).as_number(), range.at(1).as_number()};
      get_param(c.evolve.rules, name);  // 檢查名稱
      if (p.lo > p.hi) throw json::Error("tune." + name + " 範圍下限大於上限");
      if (p.lo <= 0 && stat_index(name) >= 0) throw json::Error("tune." + name + " 下限需 > 0");
      c.tune.push_back(p);
    }
  } else {
    // 攻擊力固定當單位:血量與攻擊力同時等比例縮放時勝負不變,只有兩者的比例有意義
    c.tune = {{"range", 0.25, 1.5}, {"hp", 1.0, 10.0}, {"agi", 0.25, 1.5}};
    if (c.evolve.rules.defense_stat) c.tune.push_back({"def", 0.1, 2.0});
  }
  if (c.tune.empty()) throw json::Error("tune 不可為空");
  for (const auto& p : c.tune)
    if (stat_index(p.name) >= c.evolve.rules.num_stats())
      throw json::Error("tune." + p.name + ":防禦力未啟用為配點(rules.defense_stat)");
  if (c.method == "equalize") {
    if (c.value_samples <= 0) throw json::Error("equalize 需要量測每點價值(value_samples > 0)");
    for (const auto& p : c.tune)
      if (stat_index(p.name) < 0)
        throw json::Error("equalize 只調整每點換算(range/hp/atk/agi/def);" + p.name + " 請改用 hill_climb 或 random");
  }
  if (c.value_samples > 0 && c.value_samples < c.evolve.rules.num_stats() + 2)
    throw json::Error("value_samples 需為 0 或 >= " + std::to_string(c.evolve.rules.num_stats() + 2));
  if (c.step <= 0) throw json::Error("step 需 > 0");
  c.win_rate_threshold = v.get_number("win_rate_threshold", c.win_rate_threshold);
  c.penalty_weight = v.get_number("penalty_weight", c.penalty_weight);
  c.coverage_weight = v.get_number("coverage_weight", c.coverage_weight);
  c.save_ratio = v.get_number("save_ratio", c.save_ratio);
  c.target_variance = v.get_number("target_variance", c.target_variance);
  c.patience = v.get_int("patience", c.patience);
  if (c.outer_iterations < 1) throw json::Error("outer_iterations 需 >= 1");
  return c;
}

// ---------------------------------------------------------------- 外層迴圈

namespace {

std::string fmt(double v) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.5f", v);
  return buf;
}

RuleConfig propose_random(const BalanceConfig& c, const RuleConfig& best, Rng& rng) {
  RuleConfig r = best;
  for (const auto& p : c.tune) {
    double v;
    if (c.method == "random") {
      v = p.lo + (p.hi - p.lo) * rng.uniform();
    } else {
      double cur = get_param(best, p.name);
      // 對數尺度擾動(0 值改用加法擾動)
      v = cur > 1e-9 ? cur * std::exp(c.sigma * rng.normal()) : cur + c.sigma * std::fabs(rng.normal());
    }
    set_param(r, p.name, std::clamp(v, p.lo, p.hi));
  }
  return r;
}

const TunableParam* tune_of(const BalanceConfig& c, int stat) {
  for (const auto& p : c.tune)
    if (p.name == kStatNames[stat]) return &p;
  return nullptr;
}

// 拉齊的目標:每點價值的平均,但排除「已到調整範圍邊界、且還需要往外推」的項目
// (例如敏捷已到上限仍偏弱)。否則它會把平均拉低,讓其他項目被誤判為偏強而一起調弱。
struct EqualizeTarget {
  double target = 0;
  std::array<bool, kMaxStats> saturated{};
};

EqualizeTarget equalize_target(const BalanceConfig& c, const RuleConfig& r, const PointValues& pv) {
  EqualizeTarget t;
  const int n = r.num_stats();
  t.target = pv.mean_value;
  for (int pass = 0; pass <= n; ++pass) {
    bool changed = false;
    for (int i = 0; i < n; ++i) {
      const TunableParam* tp = tune_of(c, i);
      if (!tp) continue;  // 不調整的項目(預設為攻擊力)當作基準,一律計入平均
      const bool sat = (pv.value[i] > t.target && r.per_point[i] <= tp->lo + 1e-9) ||
                       (pv.value[i] < t.target && r.per_point[i] >= tp->hi - 1e-9);
      if (sat != t.saturated[i]) changed = true;
      t.saturated[i] = sat;
    }
    double sum = 0;
    int cnt = 0;
    for (int i = 0; i < n; ++i)
      if (!t.saturated[i]) {
        sum += pv.value[i];
        ++cnt;
      }
    if (cnt > 0) t.target = sum / cnt;
    if (!changed) break;
  }
  return t;
}

// 每點價值高於目標 → 換算調低;低於目標 → 調高。偏離量以平均每點價值為尺度,單步最多 ±step(對數尺度)。
RuleConfig propose_equalize(const BalanceConfig& c, const RuleConfig& best, const PointValues& pv, double step) {
  RuleConfig r = best;
  const EqualizeTarget t = equalize_target(c, best, pv);
  const double ref = std::max(std::fabs(pv.mean_value), 0.002);
  for (const auto& p : c.tune) {
    const int i = stat_index(p.name);
    if (t.saturated[i]) continue;
    const double rel = (pv.value[i] - t.target) / ref;
    const double delta = std::clamp(-step * rel, -step, step);
    set_param(r, p.name, std::clamp(get_param(best, p.name) * std::exp(delta), p.lo, p.hi));
  }
  return r;
}

// 可調、未到邊界的項目離目標的最大偏差
double equalize_residual(const BalanceConfig& c, const RuleConfig& r, const PointValues& pv) {
  const EqualizeTarget t = equalize_target(c, r, pv);
  double m = 0;
  for (int i = 0; i < r.num_stats(); ++i)
    if (!t.saturated[i]) m = std::max(m, std::fabs(pv.value[i] - t.target));
  return m;
}

bool same_params(const BalanceConfig& c, const RuleConfig& a, const RuleConfig& b) {
  for (const auto& p : c.tune)
    if (std::fabs(get_param(a, p.name) - get_param(b, p.name)) > 1e-12) return false;
  return true;
}

double score_of(const BalanceConfig& c, const ArchiveMetrics& m, const PointValues& pv) {
  double s = m.win_rate_variance + c.penalty_weight * std::max(0.0, m.max_win_rate - c.win_rate_threshold) +
             c.coverage_weight * (1.0 - m.coverage);
  if (c.value_samples > 0) s += c.value_weight * pv.gap;
  return s;
}

// 每點價值仍偏離目標、但換算已到邊界或不在調整清單中的項目
std::vector<UnfixableStat> find_unfixable(const BalanceConfig& c, const RuleConfig& r, const PointValues& pv) {
  std::vector<UnfixableStat> out;
  const EqualizeTarget t = equalize_target(c, r, pv);
  const double tol = c.value_tolerance / 2;  // 落差 = 最高 − 最低,單項相對目標的容忍取一半
  for (int i = 0; i < r.num_stats(); ++i) {
    const double dev = pv.value[i] - t.target;
    if (std::fabs(dev) <= tol) continue;
    UnfixableStat u;
    u.stat = kStatNames[i];
    u.deviation = dev;
    const TunableParam* tp = tune_of(c, i);
    char buf[200];
    if (!tp) {
      u.reason = std::string("不在調整清單中") +
                 (i == kAtk ? "(攻擊力預設固定為單位:血量與攻擊力只有比例有意義,其他項目會相對它調整)" : "");
    } else if (t.saturated[i] && dev > 0) {
      std::snprintf(buf, sizeof buf, "每點換算已降到下限 %.3g 仍偏強:需改規則,或放寬下限", tp->lo);
      u.reason = buf;
    } else if (t.saturated[i]) {
      std::snprintf(buf, sizeof buf, "每點換算已升到上限 %.3g 仍偏弱:需改規則,或放寬上限", tp->hi);
      u.reason = buf;
    } else {
      u.reason = "尚未收斂:增加外層迭代數可能改善";
    }
    out.push_back(u);
  }
  std::sort(out.begin(), out.end(),
            [](const UnfixableStat& a, const UnfixableStat& b) { return std::fabs(a.deviation) > std::fabs(b.deviation); });
  return out;
}

}  // namespace

BalanceResult run_balance(const BalanceConfig& c, const std::string& out_dir, const BalanceProgressFn& progress) {
  ensure_dir(out_dir);
  BalanceResult res;
  Rng rng(mix_seed({c.evolve.seed, 0xBA1A}));
  RuleConfig current = c.evolve.rules;
  PointValues best_values;
  double saved_variance = -1;
  double step_size = c.step;
  int since_improve = 0;
  const bool measure = c.value_samples > 0;
  const int n_stats = c.evolve.rules.num_stats();

  std::string log = "iteration,score,accepted,over_threshold,saved_version,coverage,max_win_rate,mean_win_rate,"
                    "win_rate_variance";
  for (const auto& p : c.tune) log += ",param_" + p.name;
  for (int i = 0; i < n_stats; ++i) log += std::string(",share_") + kStatNames[i];
  if (measure) {
    log += ",value_gap,value_r2";
    for (int i = 0; i < n_stats; ++i) log += std::string(",value_") + kStatNames[i];
  }
  log += "\n";

  for (int it = 0; it < c.outer_iterations; ++it) {
    // 第 0 次用原始參數當基準
    RuleConfig cand = current;
    if (it > 0) {
      cand = c.method == "equalize" ? propose_equalize(c, res.best_rules, best_values, step_size)
                                    : propose_random(c, res.best_rules, rng);
      if (c.method == "equalize" && same_params(c, cand, res.best_rules)) {
        res.stop_reason = "所有可調項目都已到調整範圍邊界,換算無法再拉近每點價值";
        break;
      }
    }
    EvoConfig ec = c.evolve;
    ec.rules = cand;
    if (c.auto_descriptor_space) ec.space = default_descriptor_space(cand, ec.space.bins, ec.space.dims);
    // 所有外層迭代使用同一組種子,比較才公平

    RunResult run = run_map_elites(ec, [&](int done, int total, const Archive&) {
      if (progress) progress(it, c.outer_iterations, done, total);
    });

    BalanceStep step;
    step.iteration = it;
    step.rules = cand;
    step.metrics = run.metrics;
    if (measure)
      step.values = measure_point_values(cand, ec.bots, ec.fixed_behavior, c.value_samples, ec.matches, ec.seed,
                                         ec.threads);
    step.score = score_of(c, run.metrics, step.values);
    step.over_threshold = run.metrics.max_win_rate > c.win_rate_threshold;
    if (it == 0 || step.score < res.best_score) {
      step.accepted = true;
      res.best_score = step.score;
      res.best_rules = cand;
      res.best_iteration = it;
      best_values = step.values;
      since_improve = 0;
      write_run_outputs(out_dir + "/best", ec, run);
    } else {
      ++since_improve;
      step_size *= 0.5;  // equalize:這一步走太遠,下一步從最佳點以一半步長重試
    }

    // 變異數降到一定比例就留一份 copy
    if (step.accepted &&
        (saved_variance < 0 || run.metrics.win_rate_variance <= saved_variance * c.save_ratio)) {
      step.saved_version = ++res.versions;
      saved_variance = run.metrics.win_rate_variance;
      std::string vdir = out_dir + "/versions/v" + std::to_string(step.saved_version);
      write_run_outputs(vdir, ec, run);
      write_text_file(vdir + "/rules.json", to_json(cand).dump(2));
    }

    log += std::to_string(it) + "," + fmt(step.score) + "," + (step.accepted ? "1" : "0") + "," +
           (step.over_threshold ? "1" : "0") + "," + std::to_string(step.saved_version) + "," +
           fmt(run.metrics.coverage) + "," + fmt(run.metrics.max_win_rate) + "," + fmt(run.metrics.mean_win_rate) +
           "," + fmt(run.metrics.win_rate_variance);
    for (const auto& p : c.tune) log += "," + fmt(get_param(cand, p.name));
    for (int i = 0; i < n_stats; ++i) log += "," + fmt(run.metrics.stat_share[i]);
    if (measure) {
      log += "," + fmt(step.values.gap) + "," + fmt(step.values.r2);
      for (int i = 0; i < n_stats; ++i) log += "," + fmt(step.values.value[i]);
    }
    log += "\n";
    write_text_file(out_dir + "/balance_log.csv", log);
    res.steps.push_back(step);

    if (c.method == "equalize" && step.accepted && step.values.gap <= c.value_tolerance) {
      res.stop_reason = "各項每點價值已拉平(落差不超過容忍值)";
      break;
    }
    if (c.method == "equalize" && step.accepted && equalize_residual(c, cand, step.values) <= c.value_tolerance / 2) {
      res.stop_reason = "可調項目已拉平;剩餘落差來自已到調整範圍邊界的項目";
      break;
    }
    if (c.method != "equalize" && step.accepted && !step.over_threshold &&
        run.metrics.win_rate_variance <= c.target_variance) {
      res.stop_reason = "勝率變異數已達目標且最高勝率未超過門檻";
      break;
    }
    if (c.method == "equalize" && step_size < 0.02) {
      res.stop_reason = "步長已縮到 0.02 以下,視為收斂";
      break;
    }
    if (since_improve >= c.patience) {
      res.stop_reason = "連續 " + std::to_string(c.patience) + " 次沒有改善,視為收斂";
      break;
    }
  }
  if (res.stop_reason.empty()) res.stop_reason = "達到外層迭代上限";
  if (measure) res.unfixable = find_unfixable(c, res.best_rules, best_values);

  json::Value v = json::Value::object();
  v["method"] = c.method;
  v["best_rules"] = to_json(res.best_rules);
  v["best_score"] = res.best_score;
  v["best_iteration"] = res.best_iteration;
  v["versions"] = res.versions;
  v["stop_reason"] = res.stop_reason;
  if (measure) {
    v["point_values"] = to_json(best_values, res.best_rules);
    v["value_tolerance"] = c.value_tolerance;
    json::Value un = json::Value::array();
    for (const auto& u : res.unfixable) {
      json::Value uj = json::Value::object();
      uj["stat"] = u.stat;
      uj["label"] = stat_label(stat_index(u.stat));
      uj["deviation"] = u.deviation;
      uj["reason"] = u.reason;
      un.push_back(uj);
    }
    v["unfixable"] = un;
  }
  json::Value steps = json::Value::array();
  for (const auto& s : res.steps) {
    json::Value sj = json::Value::object();
    sj["iteration"] = s.iteration;
    sj["score"] = s.score;
    sj["accepted"] = s.accepted;
    sj["over_threshold"] = s.over_threshold;
    sj["saved_version"] = s.saved_version;
    json::Value params = json::Value::object();
    for (const auto& p : c.tune) params[p.name] = get_param(s.rules, p.name);
    sj["params"] = params;
    sj["metrics"] = to_json(s.metrics, c.evolve);
    if (measure) sj["point_values"] = to_json(s.values, s.rules);
    steps.push_back(sj);
  }
  v["steps"] = steps;
  write_text_file(out_dir + "/balance.json", v.dump(2));
  return res;
}

}  // namespace mohny
