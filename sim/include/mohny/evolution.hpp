// MAP-Elites 演化(規則書 v0.2 §5、§6)
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "mohny/battle.hpp"
#include "mohny/genome.hpp"
#include "mohny/policy.hpp"

namespace mohny {

constexpr int kArchiveDims = 3;
using Descriptors = std::array<double, kArchiveDims>;

struct DescriptorSpace {
  int bins = 6;  // 各維度切 6 格
  std::array<int, kArchiveDims> dims{0, 1, 3};  // descriptor_defs() 的索引
  std::array<double, kArchiveDims> lo{};
  std::array<double, kArchiveDims> hi{};
  bool calibrated = false;  // 範圍是否由初始族群實測分布決定

  std::array<int, kArchiveDims> cell_of(const Descriptors& d) const;
  int flat_index(const std::array<int, kArchiveDims>& c) const { return (c[0] * bins + c[1]) * bins + c[2]; }
  int total_cells() const { return bins * bins * bins; }
};

// 各描述子的預設範圍(平均距離依規則書實測約 1~8)
std::pair<double, double> default_descriptor_range(int index, const RuleConfig& rules);
DescriptorSpace default_descriptor_space(const RuleConfig& rules, int bins, std::array<int, kArchiveDims> dims);

enum class FitnessMode { WinRate, Band };

struct CoevolutionConfig {
  bool enabled = false;  // 階段一先關閉
  int every_k = 200;     // 每 K 次評估更新一次玩家 bot 群
  int trials = 4;        // 每個 bot 嘗試幾個突變配點
};

struct EvoConfig {
  RuleConfig rules;
  std::vector<BotSpec> bots;  // 玩家 bot 群
  // 演化範圍(§6):先只演化配點,最後才演化行為模式。技能組尚未設計。
  bool evolve_behavior = false;
  int max_rules = kMaxGeneRules;
  Behavior fixed_behavior;  // 不演化行為時使用;預設無規則 = 一律「靠近並攻擊」
  int init_size = 100;      // N
  int iterations = 1000;    // T
  int matches = 5;          // M:對每種策略各打 M 場
  int mutation_k = 3;       // k
  int batch_size = 32;      // 每批平行評估的子代數(不影響可重現性)
  int threads = 0;          // 0 = 自動
  std::uint64_t seed = 42;
  FitnessMode fitness = FitnessMode::WinRate;
  double band_target = 0.5;
  double band_lo = 0.4;
  double band_hi = 0.6;
  DescriptorSpace space;
  bool calibrate = false;       // 以初始族群的實測分布決定分格範圍
  double calibrate_pct = 0.02;  // 取第 pct 與第 1-pct 百分位
  CoevolutionConfig coevolution;
  int history_every = 50;
};

EvoConfig evo_config_from_json(const json::Value& v);
json::Value to_json(const EvoConfig& c);

struct Evaluation {
  double win_rate = 0;  // 敵人對 bot 群的勝率(平手計 draw_score)
  Descriptors desc{};   // archive 三個維度的平均值
  std::vector<double> all_desc;  // 所有描述子的平均值(依 descriptor_defs 順序)
  std::vector<double> per_bot_win_rate;
  std::vector<Descriptors> per_bot_desc;
  std::vector<int> rule_fires;  // 敵人每條規則的觸發次數,最後一格為預設動作
  int wins = 0, draws = 0, losses = 0, games = 0;
};

// 評估一個敵人:對 bot 群每種策略各打 M 場。
// 第 (bot b, 場次 m) 場的種子為 match_seed(seed, b, m),所有敵人共用(共同亂數,降低比較雜訊)。
Evaluation evaluate_enemy(const RuleConfig& rules, const Genome& enemy, const std::vector<BotSpec>& bots,
                          int matches, std::uint64_t seed, const std::array<int, kArchiveDims>& dims);
std::uint64_t match_seed(std::uint64_t run_seed, int bot_index, int match_index);

double fitness_of(const Evaluation& e, const EvoConfig& c);

struct Elite {
  int id = 0;
  Genome genome;
  Evaluation eval;
  double fitness = 0;
  std::array<int, kArchiveDims> cell{};
  int born = 0;  // 第幾次評估產生
};

class Archive {
 public:
  explicit Archive(DescriptorSpace space) : space_(space), cells_(static_cast<std::size_t>(space.total_cells())) {}
  // 格子為空 → 放入;已有人 → fitness 較高者留下。回傳是否放入。
  bool try_insert(const Elite& e);
  const std::optional<Elite>& at(const std::array<int, kArchiveDims>& c) const {
    return cells_[static_cast<std::size_t>(space_.flat_index(c))];
  }
  std::vector<const Elite*> elites() const;
  int filled() const;
  double coverage() const { return static_cast<double>(filled()) / space_.total_cells(); }
  const DescriptorSpace& space() const { return space_; }
  void reset(DescriptorSpace space);

 private:
  DescriptorSpace space_;
  std::vector<std::optional<Elite>> cells_;
};

struct HistoryRow {
  int evaluations = 0;
  int filled = 0;
  double coverage = 0;
  double max_fitness = 0;
  double mean_fitness = 0;
  double max_win_rate = 0;
  double qd_score = 0;
  int in_band = 0;
};

struct ArchiveMetrics {
  int filled = 0;
  double coverage = 0;
  double max_fitness = 0;
  double max_win_rate = 0;
  double min_win_rate = 0;
  double mean_win_rate = 0;
  double win_rate_variance = 0;
  int in_band = 0;
  std::array<double, kMaxStats> stat_mean{};   // 各數值平均點數
  std::array<double, kMaxStats> stat_share{};  // 各數值佔總點數比例(使用率)
  std::array<std::vector<int>, kMaxStats> stat_histogram;  // 點數分布
  double mean_rules = 0;        // 平均規則數
  int total_rules = 0;          // archive 內所有 elite 的規則總數
  int dead_rules = 0;           // 從未觸發的規則數
  std::vector<double> desc_mean;  // 所有描述子在 elite 間的平均
  int best_elite_id = -1;
};

ArchiveMetrics compute_metrics(const Archive& a, const EvoConfig& c);
json::Value to_json(const ArchiveMetrics& m, const EvoConfig& c);

struct CoevolutionEvent {
  int evaluations = 0;
  std::vector<Allocation> before, after;
  std::vector<double> bot_win_rate_before, bot_win_rate_after;
};

struct RunResult {
  Archive archive;
  std::vector<HistoryRow> history;
  std::vector<BotSpec> final_bots;
  std::vector<CoevolutionEvent> coevolution;
  ArchiveMetrics metrics;
  int evaluations = 0;
};

using ProgressFn = std::function<void(int done, int total, const Archive&)>;

RunResult run_map_elites(const EvoConfig& c, const ProgressFn& progress = {});

// 實際使用的設定(描述子範圍可能經過校準)
EvoConfig effective_config(const EvoConfig& c, const RunResult& r);

int resolve_threads(int requested);

// 平行執行 n 個工作(各工作需獨立、結果寫入各自位置)
void parallel_for(int n, int threads, const std::function<void(int)>& fn);

}  // namespace mohny
