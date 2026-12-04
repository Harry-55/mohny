# mohny:MAP-Elites 敵人演化 POC

依 `規則書 v0.2 MAP-Elites 敵人演化 POC .md` 實作(v0.1 規則書保留作為歷史紀錄)。目標是離線演化出行為多樣、對玩家 bot 群勝率落在 40~60% 的敵人庫,並提供網頁介面:檢視結果(可旋轉的 heat cube、自動產生的 elite 描述與流派分析)、自動平衡每點換算、重播戰鬥、設計玩家 bot、實際試玩。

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
./build/mohny balance --config configs/balance.json --out out/bal     # 階段一平衡外層迴圈(預設方法 equalize:自動拉平每點價值)
./build/mohny info                                                    # 內建 bot、DSL、基因規則、描述子、預設設定
echo '{"enemy":{"allocation":[4,20,8,8]},"player":"archer","seed":"5"}' | ./build/mohny battle
echo '{"matches":20}' | ./build/mohny matchups                        # 內建 bot 的克制矩陣
echo '{"samples":300}' | ./build/mohny point-values                   # 每點價值:每項配點每 1 點換到多少勝率
```

`battle`、`evaluate`、`matchups`、`point-values`、`play-start`、`step`、`validate-bot`、`validate-behavior` 從 stdin 讀 JSON、輸出 JSON(格式見 `sim/src/main.cpp` 開頭註解)。敵人一律寫成 `{"allocation": {...}, "behavior": {"rules": [...]}}`;`behavior` 省略時為「一律靠近並攻擊」。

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
| `report.md` | 中文分析報告:概況、自動分出的流派(特徵、代表 elite)、每個 elite 的標籤與描述 |
| `heatcube.html` | 獨立網頁(資料內嵌):三軸為三個描述子的立方體,每格顏色代表 fitness(或勝率),空格透明;可拖曳旋轉,附二維切片 |
| `archive.json` | 完整 archive:設定(含校準後的分格範圍)、bot 群、每個 elite(配點、行為模式、各規則觸發次數、死規則、fitness、勝率、6 個描述子、對各 bot 勝率、標籤、描述、所屬流派)、流派分析(`analysis`)、各場評估種子、指標、歷史 |
| `archive.csv` | 每列一個 elite(含規則數、死規則數、行為模式摘要、流派、標籤與描述) |
| `history.csv` | 覆蓋率、最高/平均 fitness、QD 分數(所有 elite 的 fitness 總和,兼顧品質與多樣性)隨評估次數的變化 |
| `summary.json` | 指標(含死規則統計)與最佳 elite |
| `balance_log.csv`、`balance.json`、`versions/vN/`、`best/` | (平衡)每次外層迭代的參數、指標與每點價值,保存的版本,最佳結果,以及「換算無法修正的項目」(`unfixable`) |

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
| §6 階段一平衡外層迴圈(調整換算比例) | `sim/src/balance.cpp`、網頁「換算平衡」 |
| §6 階段二 fitness = −\|勝率 − 0.5\| | `"phase": 2` 或 `"fitness": "band"` |
| §6 階段二「檢查 archive 是否分離出不同流派」 | `sim/src/describe.cpp`(elite 描述、流派分群、`report.md`) |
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
- **每點價值**:在合法配點中均勻抽樣 `value_samples` 個(預設 300),以固定行為(預設「靠近並攻擊」)對 bot 群各打 M 場,做無截距線性迴歸「勝率 ≈ Σ β_i × 點數_i」。因為 Σ 點數 = P,β_i − β_j 就是「把 1 點從 j 移到 i」的平均勝率變化;落差 = 最高 β − 最低 β。抽樣配點只取決於種子,換算改變時沿用同一批(共同亂數)。300 個樣本時每項標準誤約 ±0.15%。
- **平衡評分**:分數 = 勝率變異數 + 懲罰權重 × max(0, 最高勝率 − 門檻) + 覆蓋率權重 × (1 − 覆蓋率) + `value_weight`(預設 10)× 每點價值落差,越低越好。變異數降到上一個版本的 `save_ratio` 倍以下時保存新版本。
- **平衡方法**:
  - `equalize`(預設,網頁「每點拉平」):每次從目前最佳點出發,每點價值高於目標的項目換算調低、低於目標的調高(對數尺度,單步最多 ±`step`,夾在 `tune` 範圍內);分數沒有改善時步長減半。目標 = 每點價值的平均,但排除「已到範圍邊界且還需要往外推」的項目,避免它把其他項目一起拉偏。停止條件:落差 ≤ `value_tolerance`(預設 0.003)、可調項目都已拉平、步長 < 0.02、連續 `patience` 次沒有改善,或全部項目都到邊界。只能調每點換算。
  - `hill_climb` / `random`:對 `tune` 所有參數做對數尺度擾動或均勻取樣,可調 `base_range` 等基礎值、`defend_multiplier`、`min_damage`;勝率變異數達到 `target_variance` 時停止。
- **預設調整項目**:射程、血量、敏捷(啟用防禦時加上防禦力)。攻擊力固定當單位:血量與攻擊力同時等比例縮放時勝負完全相同(例如血量 2.5/點 + 攻擊 1/點 與 血量 5/點 + 攻擊 2/點 結果一致),只有兩者的比例有意義,同時調兩者是多餘的維度。
- **換算無法修正的項目**:平衡結束時,每點價值與目標相差超過容忍值一半的項目會列出原因:換算已到下限仍偏強/已到上限仍偏弱(需改規則或放寬範圍)、不在調整清單中,或尚未收斂。
- **目前換算**:後端在 SQLite `settings` 表保存一組「目前換算」(網頁「換算平衡」頁編輯,或從平衡結果一鍵套用)。之後的 `/api/info` 預設值、戰鬥、評估、克制矩陣、試玩、bot 驗證,在請求沒指定規則時都使用它;CLI 本身的預設值不變。
- **Elite 描述與流派**:全部由規則式模板產生,結果只取決於 archive。標籤分四類:配點型(佔比 ≥ 均分 1.4 倍的前兩項,否則「均衡配點」)、交戰距離(平均距離 ≤1.8 貼身、≤3.5 近距、≤6 中距,其餘遠距)、節奏(平手 ≥30% 拖延平手、回合 ≤ 上限 20% 速戰速決、≥70% 持久戰)、行動傾向(防禦 ≥25% 龜防、遠離規則 ≥20% 且攻擊 ≥20% 風箏、移動 ≥60% 游走、攻擊 ≥60% 猛攻)。描述列出配點與實際數值、觸發 ≥5% 回合的規則、戰鬥特徵、勝率 ≥70% 的擅長 bot 與 ≤30% 的苦手 bot。流派以配點比例、5 個行為描述子(不含最大單回合傷害)與對各 bot 勝率(權重 0.7)標準化後做 k-means(k-means++,固定種子,4 次重啟取最佳),k 在 2~min(6, elite 數 ÷ 4) 間取平均輪廓係數最高者;輪廓係數都低於 0.1 或 elite 少於 8 個時視為單一流派。流派以成員最常見的標籤命名,特徵列出與整體相比標準化差 ≥ 0.5 的前 4 項,代表 elite 為流派內 fitness 最高者。
- **可重現性**:第 (bot b, 場次 m) 場的種子是 `match_seed(run_seed, b, m)`,所有敵人共用同一組種子(共同亂數,降低比較時的雜訊)。結果與執行緒數無關,網頁上的重播與演化中的那場戰鬥完全一致。

## 模擬觀察(預設規則,供修訂規則書參考)

- **預期克制只部分成立**(`echo '{"matches":30}' | ./build/mohny matchups`):戰士剋玻璃大砲、弓手剋坦克、坦克剋刺客成立;但刺客對玻璃大砲勝率約 0%、弓手對戰士約 0%,戰士對其他五種都在 96% 以上。目前的 bot 群缺少能剋戰士的類型。
- **每點價值失衡**(`echo '{"samples":300}' | ./build/mohny point-values`):預設換算下,每 1 點的勝率貢獻約為攻擊力 +2.0%、血量 +2.0%、攻擊距離 +0.7%、敏捷 −0.4%(加點反而變弱)。用 `configs/balance.json` 自動平衡後,落差由 2.43% 降到 1.94%(射程 0.82/點、血量 1.73/點、敏捷 1.5/點),但敏捷到上限 1.5 仍明顯偏弱,攻擊力仍偏強:這部分是規則結構造成的(例如移動與先手的結算方式),換算無法修正。
- **階段一最高勝率始終約 100%**:不論換算怎麼調,MAP-Elites 總能找到幾乎全勝內建 bot 群的配點,所以「最高勝率門檻」懲罰在每次迭代都成立。
- **階段二的平手漏洞**:平手計 0.5 勝,正好命中 −|勝率 − 0.5| 的最佳值,所以「一律遠離、拖滿 50 回合」的敵人 fitness = 0(最佳),會佔據 archive 的高回合數區域。若要避免,可考慮讓平手不計入勝率區間、對平手加罰,或縮短回合上限。用 `configs/phase2.json` 執行時,自動分析會把它們分成獨立流派「高機動・遠距・拖延平手」,佔落在 40~60% 區間的 111 個 elite 中的 45 個。
