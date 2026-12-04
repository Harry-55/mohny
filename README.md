# mohny:MAP-Elites 敵人演化 POC

依 `規則書 v0.2 MAP-Elites 敵人演化 POC .md` 實作(v0.1 規則書保留作為歷史紀錄)。目標是離線演化出行為多樣、對玩家 bot 群勝率落在 40~60% 的敵人庫,並提供網頁介面:檢視結果(可旋轉的 heat cube)、重播戰鬥、設計玩家 bot、實際試玩。

```
sim/      C++20 模擬核心 + 敵人基因 + MAP-Elites + 平衡外層迴圈 + CLI(無外部相依)
  assets/ heat cube 網頁樣板(建置時嵌入執行檔)
server/   Python 標準函式庫後端(HTTP + SQLite),呼叫 C++ CLI
web/      原生 ES 模組前端(無建置步驟)
configs/  範例設定:phase1.json、phase2.json、defense.json、balance.json
```

## 快速開始

需求:g++(支援 C++20)、CMake ≥ 3.20、Python ≥ 3.10。

```bash
cmake -S . -B build -G Ninja      # 或省略 -G Ninja 用 make
cmake --build build
./build/mohny_tests               # C++ 單元測試
python3 -m unittest discover -s server -v   # 後端整合測試(需先建置)

python3 server/app.py             # http://127.0.0.1:8000/
```

資料存在 `data/`(SQLite `mohny.db` + 每次執行的輸出 `data/runs/<id>/`)。

## 命令列

```bash
./build/mohny evolve  --config configs/phase1.json  --out out/p1      # 只演化配點,行為固定為「靠近並攻擊」
./build/mohny evolve  --config configs/phase2.json  --out out/p2      # 演化配點 + 行為模式,fitness = −|勝率 − 0.5|
./build/mohny evolve  --config configs/defense.json --out out/def     # 防禦力為第五項配點(P = 50)
./build/mohny balance --config configs/balance.json --out out/bal     # 階段一平衡外層迴圈
./build/mohny info                                                    # 內建 bot、DSL、基因規則、描述子、預設設定
echo '{"enemy":{"allocation":[4,20,8,8]},"player":"archer","seed":"5"}' | ./build/mohny battle
echo '{"matches":20}' | ./build/mohny matchups                        # 內建 bot 的克制矩陣
```

`battle`、`evaluate`、`matchups`、`play-start`、`step`、`validate-bot`、`validate-behavior` 從 stdin 讀 JSON、輸出 JSON(格式見 `sim/src/main.cpp` 開頭註解)。敵人一律寫成 `{"allocation": {...}, "behavior": {"rules": [...]}}`;`behavior` 省略時為「一律靠近並攻擊」。

### 演化設定重點

```jsonc
{
  "genes": ["allocation", "behavior"],     // 演化範圍;"skills" 尚未設計,會回報錯誤
  "max_rules": 6,                          // 行為模式規則數上限
  "enemy_behavior": {"rules": []},         // 不演化行為時使用的固定行為
  "descriptors": {
    "names": ["turns", "avg_distance", "attack_ratio"],  // 從 6 個描述子中選 3 個當 archive 維度
    "bins": 6,
    "calibrate": true                      // 用初始族群第 2~98 百分位決定分格範圍
  },
  "rules": {"defense_stat": true, "total_points": 50, "per_point": {"def": 0.5}, "min_damage": 1}
}
```

可選的描述子(皆以敵人觀點計算):`turns` 遊戲時間、`avg_distance` 平均雙方距離、`max_turn_damage` 最大單回合傷害、`attack_ratio` / `move_ratio` / `defend_ratio` 攻擊/移動/防禦行動比例。

### 每次執行的輸出

| 檔案 | 內容 |
| --- | --- |
| `heatcube.html` | 獨立網頁(資料內嵌):三軸為三個描述子的立方體,每格顏色代表 fitness(或勝率),空格透明;可拖曳旋轉,附二維切片 |
| `archive.json` | 完整 archive:設定(含校準後的分格範圍)、bot 群、每個 elite(配點、行為模式、各規則觸發次數、死規則、fitness、勝率、6 個描述子、對各 bot 勝率)、各場評估種子、指標、歷史 |
| `archive.csv` | 每列一個 elite(含規則數、死規則數與行為模式摘要) |
| `history.csv` | 覆蓋率、最高/平均 fitness、QD 分數(所有 elite 的 fitness 總和,兼顧品質與多樣性)隨評估次數的變化 |
| `summary.json` | 指標(含死規則統計)與最佳 elite |
| `balance_log.csv`、`balance.json`、`versions/vN/`、`best/` | (平衡)每次外層迭代的參數與指標、保存的版本、最佳結果 |

## 規則書的對應

| 規則書 v0.2 | 實作位置 |
| --- | --- |
| §2 遊戲環境、回合結算 | `sim/src/game.cpp` `resolve_turn` |
| §3 配點與換算(含基礎值、防禦力選項) | `sim/src/rules.cpp` |
| §3 玩家 bot 範例(戰士/弓手/坦克/玻璃大砲/刺客/新手) | `sim/src/policy.cpp` `builtin_bots` |
| §3 基因結構、行為模式編碼、突變、死規則 | `sim/src/genome.cpp`、`battle.cpp`(觸發次數) |
| §3 預期克制(待模擬驗證) | `mohny matchups`、網頁「Bot 設計 → 克制矩陣」 |
| §4 行為描述子、依實測分布設定範圍 | `sim/src/battle.cpp` `descriptor_defs`、`evolution.cpp` 校準 |
| §5 MAP-Elites 流程、協同演化 | `sim/src/evolution.cpp` `run_map_elites` |
| §6 階段一平衡外層迴圈 | `sim/src/balance.cpp` |
| §6 階段二 fitness = −\|勝率 − 0.5\| | `"phase": 2` 或 `"fitness": "band"` |
| §6 演化範圍分階段 | `"genes"` |
| §7 成本、雜訊、種子、輸出(heat cube) | 共同亂數種子、`batch_size`/`threads` 平行、`report.cpp`、`sim/assets/heatcube.html` |
| §8 網頁、後端、重播、bot 設計、試玩 | `server/app.py`、`web/` |

## 規則書未定、由實作補上的部分

這些都可在設定中修改,需要時再回頭調整規則書:

- **防禦力**(§9 待定):預設暫時固定為 0(`rules.base.def`)。設 `rules.defense_stat: true` 時成為第五項配點,每點 `per_point.def`(預設 0.5),此時 P 需自行調整(例如 50,見 `configs/defense.json`)。單次傷害下限 `min_damage` 預設 1。防禦屬性開啟時,內建 bot 以「規則書的四項配點 + 防禦 10 點」(共 50)為基準,等比例縮放到 P。
- **換算**:每項數值 = 基礎值 + 點數 × 每點換算。基礎值預設為射程 1、敏捷 1,其他 0,全部可在 `rules.base` 修改,也可由平衡迴圈調整(`base_range` 等)。
- **同時決策與結算**:雙方依回合開始時的狀態決策,再依敏捷先後結算。後手的攻擊以結算當下的距離判定,所以先手移開會讓後手的攻擊落空;移動目標被佔或超出敏捷則該次移動無效;先手擊倒對手時,後手不再行動。「防禦」對整個回合生效,後手防禦也算。
- **動作可用性**:只有「攻擊」會不可用(對手不在射程內),此時跳到下一條規則。靠近、遠離、防禦永遠可用。玩家 bot 的 DSL 也採用相同的跳過規則。預設動作「靠近並攻擊」= 在射程內就攻擊,否則靠近。
- **條件變數**:`dist_ratio` = min(1, 距離 ÷ 我的射程);`in_opp_range` 為 1/0,與門檻比較。技能是否就緒等技能相關變數暫不提供。
- **行為模式突變**:除了規則書列的五種(門檻 + N(0, 0.1)、翻轉方向、換變數或動作、交換順序、整條重新隨機),另加「新增一條」「刪除一條」,讓規則數可以在 0~6 之間變化。初始族群的規則數在 0~上限間均勻隨機。同時演化配點與行為時,每次突變以 50% 機率擇一。
- **行動比例描述子**:每回合依敵人選的行動分類(攻擊 / 移動〔含原地〕/ 防禦),除以回合數,再對 M 場與所有 bot 平均。
- **描述子範圍**:回合 [1, 回合上限]、平均距離 [1, 8](規則書實測)、最大單回合傷害 [0, 最大可能攻擊力]、行動比例 [0, 1]。`descriptors.calibrate` 開啟時,改以初始族群的第 2~98 百分位決定,超出範圍者放在邊界格。可用 `descriptors.lo/hi` 覆寫。
- **規則觸發與死規則**:評估時累計每條規則在全部 (bot 數 × M) 場中的觸發次數;次數為 0 者為死規則。最後一格是預設動作。
- **克制矩陣**:每一對 bot 用同一組種子,兩邊各當一次玩家方(出生點不對稱)再平均,平手計 0.5;矩陣互補(A 對 B + B 對 A = 1),鏡像對戰定為 0.5。
- **玩家 bot**:「靠近到射程邊緣」為 DSL 的 `kite`(移到不超過自己射程的最遠可達格);新手在合法行動中隨機選擇(對手不在射程內時不會選攻擊)。P 改變時,內建 bot 的配點等比例縮放。
- **協同演化**:每 K 次評估,每個 bot 以爬山法嘗試突變配點,保留對 archive 菁英勝率較高者,然後重新評估並重建 archive。
- **平衡評分**:分數 = 勝率變異數 + 懲罰權重 × max(0, 最高勝率 − 門檻) + 覆蓋率權重 × (1 − 覆蓋率),越低越好。變異數降到上一個版本的 `save_ratio` 倍以下時保存新版本;連續 `patience` 次沒有改善、或變異數達到 `target_variance` 時停止。可調參數:`range`/`hp`/`atk`/`agi`/`def`(每點換算)、`base_range` 等(基礎值)、`defend_multiplier`、`min_damage`。
- **可重現性**:第 (bot b, 場次 m) 場的種子是 `match_seed(run_seed, b, m)`,所有敵人共用同一組種子(共同亂數,降低比較時的雜訊)。結果與執行緒數無關,網頁上的重播與演化中的那場戰鬥完全一致。

## 模擬觀察(預設規則,供修訂規則書參考)

- **預期克制只部分成立**(`echo '{"matches":30}' | ./build/mohny matchups`):戰士剋玻璃大砲、弓手剋坦克、坦克剋刺客成立;但刺客對玻璃大砲勝率約 0%、弓手對戰士約 0%,戰士對其他五種都在 96% 以上。目前的 bot 群缺少能剋戰士的類型。
- **階段二的平手漏洞**:平手計 0.5 勝,正好命中 −|勝率 − 0.5| 的最佳值,所以「一律遠離、拖滿 50 回合」的敵人 fitness = 0(最佳),會佔據 archive 的高回合數區域。若要避免,可考慮讓平手不計入勝率區間、對平手加罰,或縮短回合上限。
