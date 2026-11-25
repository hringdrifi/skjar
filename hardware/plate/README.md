# plate

スイッチプレート。基板と同じ FR-4（1.2 mm）で、KiCad の基板として作る。

| ファイル | 内容 |
|---|---|
| `make_plate.py` | プレートを作るスクリプト。寸法は先頭の定数にある |
| `skjar-plate.kicad_pcb` | `make_plate.py` が作るプレート（手で直さない。作り直すと上書きされる） |
| `skjar-plate.step` | 上の基板から書き出した形（ケースの検討用） |

## 形

- **大きさ：** 228.6 × 76.2 mm（12u × 4u）。左右と手前の縁は基板の外形と同じ。奥の縁は、いちばん奥のキーの中心から 9.525 mm 奥（y 85.725）。角の半径は基板の手前の角と同じ。
- **スイッチの穴：** 14.1 × 14.1 mm、角の半径 0.5 mm。ユーザーの Blað のプレート（`blad_switch_plate.kicad_pcb`、製作済み）と同じ寸法。
- **スタビライザーのあるキー：** ライブラリの `Skjar:CPG1353G24D01_<幅>U_Plate` を置く（スイッチの穴・スタビライザーの穴・ワイヤーの溝が 1 つの輪郭）。ワイヤーの側が奥を向く。基板の `STAB<番号>` と同じ向き（180°）だと輪郭が手前の縁を 0.4 mm はみ出すので、スクリプトが 180° 回す（基板側のスタビライザーの穴は上下対称なので、基板は変えなくてよい）。
- **ねじ穴：** 基板の取り付け穴 `H<番号>` のうち、プレートの下にあるものと同じ位置に Ø2.2 mm（`MountingHole:MountingHole_2.2mm_M2`、Blað と同じ）。隣のスイッチの穴との間の肉は約 1.4 mm。

座標は基板（`hardware/pcb/skjar.kicad_pcb`）と同じなので、重ねて読み込めば位置が合う。

## 作り直し方

基板を保存してから流す。キーの位置（`SW5xx`）、スタビライザー（`STAB<番号>`）、取り付け穴（`H<番号>`）、外形（Edge.Cuts）を基板から読む。

```bash
"C:/Program Files/KiCad/10.0/bin/python.exe" hardware/plate/make_plate.py
```

```bash
"C:/Program Files/KiCad/10.0/bin/kicad-cli.exe" pcb export step --force -o hardware/plate/skjar-plate.step hardware/plate/skjar-plate.kicad_pcb
```
