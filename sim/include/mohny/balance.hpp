// 階段一:平衡(外層迴圈,規則書 §6)
//
// 每次外層迭代:調整換算比例/規則參數 → 整套 MAP-Elites 重跑(fitness = 勝率)→ 檢查指標。
// 指標:archive 覆蓋率、各數值使用率分布、最高勝率是否超過門檻。
// 分數(越低越好)= 勝率變異數 + penalty_weight × max(0, 最高勝率 − 門檻) + coverage_weight × (1 − 覆蓋率)
// 變異數降到上一份 copy 的 save_ratio 倍以下時,保存一份版本(v1 → v2 → v3 ...)。
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "mohny/evolution.hpp"

namespace mohny {

struct TunableParam {
  std::string name;  // range/hp/atk/agi/def(每點換算)、base_range 等(基礎值)、defend_multiplier、min_damage
  double lo = 0, hi = 0;
};

struct BalanceConfig {
  EvoConfig evolve;
  bool auto_descriptor_space = true;  // 換算比例改變時重新推算描述子範圍
  int outer_iterations = 10;
  std::string method = "hill_climb";  // hill_climb | random
  double sigma = 0.25;                // 爬山法的對數尺度擾動
  std::vector<TunableParam> tune;
  double win_rate_threshold = 0.8;
  double penalty_weight = 1.0;
  double coverage_weight = 0.0;
  double save_ratio = 0.9;
  double target_variance = 0.0;  // 變異數 <= 此值即視為收斂
  int patience = 5;              // 連續幾次沒進步即停止
};

BalanceConfig balance_config_from_json(const json::Value& v);

double get_param(const RuleConfig& r, const std::string& name);
void set_param(RuleConfig& r, const std::string& name, double value);

struct BalanceStep {
  int iteration = 0;
  RuleConfig rules;
  ArchiveMetrics metrics;
  double score = 0;
  bool accepted = false;
  bool over_threshold = false;
  int saved_version = 0;  // 0 = 未保存
};

struct BalanceResult {
  std::vector<BalanceStep> steps;
  RuleConfig best_rules;
  double best_score = 0;
  int versions = 0;
  std::string stop_reason;
};

using BalanceProgressFn = std::function<void(int outer_done, int outer_total, int inner_done, int inner_total)>;

// 結果寫入 out_dir:balance_log.csv、versions/vN/、best/、balance.json
BalanceResult run_balance(const BalanceConfig& c, const std::string& out_dir, const BalanceProgressFn& progress = {});

}  // namespace mohny
