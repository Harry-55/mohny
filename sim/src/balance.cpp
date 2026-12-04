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
  if (c.method != "hill_climb" && c.method != "random") throw json::Error("method 需為 hill_climb 或 random");
  c.sigma = v.get_number("sigma", c.sigma);
  if (auto* t = v.find("tune")) {
    for (const auto& [name, range] : t->as_object()) {
      TunableParam p{name, range.at(0).as_number(), range.at(1).as_number()};
      get_param(c.evolve.rules, name);  // 檢查名稱
      if (p.lo > p.hi) throw json::Error("tune." + name + " 範圍下限大於上限");
      c.tune.push_back(p);
    }
  } else {
    c.tune = {{"range", 0.25, 1.5}, {"hp", 2.0, 10.0}, {"atk", 0.5, 3.0}, {"agi", 0.25, 1.5}};
    if (c.evolve.rules.defense_stat) c.tune.push_back({"def", 0.1, 2.0});
  }
  if (c.tune.empty()) throw json::Error("tune 不可為空");
  c.win_rate_threshold = v.get_number("win_rate_threshold", c.win_rate_threshold);
  c.penalty_weight = v.get_number("penalty_weight", c.penalty_weight);
  c.coverage_weight = v.get_number("coverage_weight", c.coverage_weight);
  c.save_ratio = v.get_number("save_ratio", c.save_ratio);
  c.target_variance = v.get_number("target_variance", c.target_variance);
  c.patience = v.get_int("patience", c.patience);
  if (c.outer_iterations < 1) throw json::Error("outer_iterations 需 >= 1");
  return c;
}

namespace {

std::string fmt(double v) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.5f", v);
  return buf;
}

RuleConfig propose(const BalanceConfig& c, const RuleConfig& best, Rng& rng) {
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

double score_of(const BalanceConfig& c, const ArchiveMetrics& m) {
  return m.win_rate_variance + c.penalty_weight * std::max(0.0, m.max_win_rate - c.win_rate_threshold) +
         c.coverage_weight * (1.0 - m.coverage);
}

}  // namespace

BalanceResult run_balance(const BalanceConfig& c, const std::string& out_dir, const BalanceProgressFn& progress) {
  ensure_dir(out_dir);
  BalanceResult res;
  Rng rng(mix_seed({c.evolve.seed, 0xBA1A}));
  RuleConfig current = c.evolve.rules;
  double saved_variance = -1;
  int since_improve = 0;

  std::string log = "iteration,score,accepted,over_threshold,saved_version,coverage,max_win_rate,mean_win_rate,"
                    "win_rate_variance";
  for (const auto& p : c.tune) log += ",param_" + p.name;
  for (int i = 0; i < c.evolve.rules.num_stats(); ++i) log += std::string(",share_") + kStatNames[i];
  log += "\n";

  for (int it = 0; it < c.outer_iterations; ++it) {
    // 第 0 次用原始參數當基準
    RuleConfig cand = it == 0 ? current : propose(c, res.best_rules, rng);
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
    step.score = score_of(c, run.metrics);
    step.over_threshold = run.metrics.max_win_rate > c.win_rate_threshold;
    if (it == 0 || step.score < res.best_score) {
      step.accepted = true;
      res.best_score = step.score;
      res.best_rules = cand;
      since_improve = 0;
      write_run_outputs(out_dir + "/best", ec, run);
    } else {
      ++since_improve;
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
    for (int i = 0; i < c.evolve.rules.num_stats(); ++i) log += "," + fmt(run.metrics.stat_share[i]);
    log += "\n";
    write_text_file(out_dir + "/balance_log.csv", log);
    res.steps.push_back(step);

    if (step.accepted && !step.over_threshold && run.metrics.win_rate_variance <= c.target_variance) {
      res.stop_reason = "勝率變異數已達目標且最高勝率未超過門檻";
      break;
    }
    if (since_improve >= c.patience) {
      res.stop_reason = "連續 " + std::to_string(c.patience) + " 次沒有改善,視為收斂";
      break;
    }
  }
  if (res.stop_reason.empty()) res.stop_reason = "達到外層迭代上限";

  json::Value v = json::Value::object();
  v["best_rules"] = to_json(res.best_rules);
  v["best_score"] = res.best_score;
  v["versions"] = res.versions;
  v["stop_reason"] = res.stop_reason;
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
    steps.push_back(sj);
  }
  v["steps"] = steps;
  write_text_file(out_dir + "/balance.json", v.dump(2));
  return res;
}

}  // namespace mohny
