# plate

スイッチプレート。基板と同じ FR-4（1.2 mm）で、KiCad の基板として作る。

| ファイル | 内容 |
|---|---|
| `make_plate.py` | プレートを作るスクリプト。寸法は先頭の定数にある |
| `skjar-plate.kicad_pcb` | `make_plate.py` が作るプレート（手で直さない。作り直すと上書きされる） |
| `skjar-plate.step` | 上の基板から書き出した形（ケースの検討用）。厚み 1.2 mm |

KiCad の STEP は板を芯材（core）の厚みだけで作る（銅とレジストを含めない）。そのため `make_plate.py` は、写したスタックアップの芯材を 1.2 mm（`THICKNESS`）にする。KiCad 上の板の合計は 1.29 mm になるが、注文するときの厚みは 1.2 mm を指定する。

## 形

- **大きさ：** 228.6 × 76.2 mm（12u × 4u）。左右と手前の縁は基板の外形と同じ。奥の縁は、いちばん奥のキーの中心から 9.525 mm 奥（y 85.725）。角の半径は基板の手前の角と同じ。
- **スイッチの穴：** 14.1 × 14.1 mm、角の半径 0.5 mm。ユーザーの Blað のプレート（`blad_switch_plate.kicad_pcb`、製作済み）と同じ寸法。
- **留め方（2026-11-29 から）：** プレートはスイッチだけで保持する（ねじで基板と一緒に締めない）。ねじの穴はない（2026-11-30 から、基板はケースの底から、基板の裏の SMT スタッドに留める。上からのねじがないので、11-29〜30 に開けていた、ねじの頭が通る穴と H6・H8 の切り欠きはやめた）。
- **スタビライザーのあるキー：** ライブラリの `Skjar:CPG1353G24D01_<幅>U_Plate` を置く（スイッチの穴・スタビライザーの穴・ワイヤーの溝が 1 つの輪郭）。ワイヤーの側が奥を向く。基板の `STAB<番号>` と同じ向き（180°）だと輪郭が手前の縁を 0.4 mm はみ出すので、スクリプトが 180° 回す（基板側のスタビライザーの穴は上下対称なので、基板は変えなくてよい）。

座標は基板（`hardware/pcb/skjar.kicad_pcb`）と同じなので、重ねて読み込めば位置が合う。

## 作り直し方

基板を保存してから流す。キーの位置（`SW5xx`）、スタビライザー（`STAB<番号>`）、外形（Edge.Cuts）を基板から読む。

```bash
"C:/Program Files/KiCad/10.0/bin/python.exe" hardware/plate/make_plate.py
```

```bash
"C:/Program Files/KiCad/10.0/bin/kicad-cli.exe" pcb export step --force -o hardware/plate/skjar-plate.step hardware/plate/skjar-plate.kicad_pcb
```
