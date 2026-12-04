// 階段一:平衡(外層迴圈,規則書 §6)
//
// 每次外層迭代:調整換算比例/規則參數 → 整套 MAP-Elites 重跑(fitness = 勝率)→ 檢查指標。
// 指標:archive 覆蓋率、各數值使用率分布、最高勝率是否超過門檻。
// 分數(越低越好)= 勝率變異數 + penalty_weight × max(0, 最高勝率 − 門檻) + coverage_weight × (1 − 覆蓋率)
//                   + value_weight × 每點價值落差
// 變異數降到上一份 copy 的 save_ratio 倍以下時,保存一份版本(v1 → v2 → v3 ...)。
//
// 每點價值(實作補充):在合法配點空間均勻抽樣,評估對 bot 群的勝率,做無截距線性迴歸
//   勝率 ≈ Σ β_i × 點數_i   (Σ 點數 = P,所以 β_i − β_j = 把 1 點從 j 移到 i 的平均勝率變化)
// β_i 即「每 1 點換到多少勝率」。落差 = max β − min β;落差越小,各項每點越等值。
// 方法 equalize:依每點價值把偏高項目的換算調低、偏低項目調高(對數尺度),
// 碰到調整範圍上下限仍拉不平的項目列為「換算無法修正」。
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "mohny/evolution.hpp"

namespace mohny {

struct TunableParam {
  std::string name;  // range/hp/atk/agi/def(每點換算)、base_range 等(基礎值)、defend_multiplier、min_damage
  double lo = 0, hi = 0;
};

// 每點價值的量測結果
struct PointValues {
  int samples = 0;
  double mean_win_rate = 0;
  double r2 = 0;                           // 線性模型解釋的勝率變異比例
  std::array<double, kMaxStats> value{};   // β_i:每 1 點的勝率貢獻
  std::array<double, kMaxStats> stderr_{};  // β_i 的標準誤
  double mean_value = 0;                   // 啟用項目 β 的平均
  double gap = 0;                          // max β − min β(啟用項目)
};

// 以 behavior 為敵人行為(階段一:固定行為),抽樣 samples 個配點,對 bots 各打 matches 場
PointValues measure_point_values(const RuleConfig& rules, const std::vector<BotSpec>& bots, const Behavior& behavior,
                                 int samples, int matches, std::uint64_t seed, int threads = 0);
json::Value to_json(const PointValues& v, const RuleConfig& rules);

struct BalanceConfig {
  EvoConfig evolve;
  bool auto_descriptor_space = true;  // 換算比例改變時重新推算描述子範圍
  int outer_iterations = 10;
  std::string method = "equalize";    // equalize | hill_climb | random
  double sigma = 0.25;                // 爬山法的對數尺度擾動
  double step = 0.5;                  // equalize 的初始步長(對數尺度)
  int value_samples = 300;            // 每點價值的抽樣配點數(0 = 不量測)
  double value_weight = 10.0;         // 分數中「每點價值落差」的權重
  double value_tolerance = 0.003;     // 落差 <= 此值即視為各項等值(300 個樣本時單項標準誤約 0.0015)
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
  PointValues values;
  double score = 0;
  bool accepted = false;
  bool over_threshold = false;
  int saved_version = 0;  // 0 = 未保存
};

// 換算無法修正的項目:每點價值仍偏離平均,但換算已到調整範圍的邊界(或不在調整清單中)
struct UnfixableStat {
  std::string stat;
  double deviation = 0;  // β_i − 平均
  std::string reason;
};

struct BalanceResult {
  std::vector<BalanceStep> steps;
  RuleConfig best_rules;
  double best_score = 0;
  int best_iteration = 0;
  int versions = 0;
  std::string stop_reason;
  std::vector<UnfixableStat> unfixable;
};

using BalanceProgressFn = std::function<void(int outer_done, int outer_total, int inner_done, int inner_total)>;

// 結果寫入 out_dir:balance_log.csv、versions/vN/、best/、balance.json
BalanceResult run_balance(const BalanceConfig& c, const std::string& out_dir, const BalanceProgressFn& progress = {});

}  // namespace mohny
