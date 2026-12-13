//! memory.x をリンカが見つけられる場所に置き、リンカスクリプトを指定する。
//! vial.json（Vial のアプリに見せるキーの並び）を、空白を除いて xz で圧縮し、OUT_DIR/vial_def.bin に書く
//! （main.rs が include_bytes! で埋め込む）。

use std::path::PathBuf;
use std::{env, fs};

fn main() {
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    fs::copy("memory.x", out.join("memory.x")).unwrap();
    println!("cargo:rustc-link-search={}", out.display());
    println!("cargo:rerun-if-changed=memory.x");
    println!("cargo:rustc-link-arg-bins=--nmagic");
    println!("cargo:rustc-link-arg-bins=-Tlink.x");

    let json = fs::read_to_string("vial.json").expect("vial.json");
    let value: serde_json::Value = serde_json::from_str(&json).expect("vial.json is not valid JSON");
    let compact = serde_json::to_vec(&value).unwrap();
    let mut xz = Vec::new();
    lzma_rs::xz_compress(&mut compact.as_slice(), &mut xz).unwrap();
    fs::write(out.join("vial_def.bin"), xz).unwrap();
    println!("cargo:rerun-if-changed=vial.json");

    write_led_layout(&value, &out.join("led_layout.rs"));
}

/// 物理キー（マトリクスの 7 行 × 6 列）の位置を、vial.json のキーの並び（KLE の形）から求めて、
/// OUT_DIR/led_layout.rs に `LED_POS: [(u8, u8); 42]`（マトリクスの順、0〜255）として書く（rgb.rs の光り方が使う）。
/// 横の 12 キー分を 0〜255 にし、縦も同じ縮尺にする（光り方の円がつぶれないように）。各キーの中心を使う
fn write_led_layout(value: &serde_json::Value, path: &std::path::Path) {
    const ROWS: usize = 7;
    const COLS: usize = 6;
    let rows = value["layouts"]["keymap"].as_array().expect("vial.json: layouts.keymap");
    let mut centers: Vec<Option<(f64, f64)>> = vec![None; ROWS * COLS];
    let mut y = 0.0;
    for row in rows {
        let mut x = 0.0;
        let (mut w, mut h) = (1.0, 1.0);
        let mut decal = false;
        for item in row.as_array().expect("vial.json: a keymap row") {
            if let Some(props) = item.as_object() {
                x += props.get("x").and_then(|v| v.as_f64()).unwrap_or(0.0);
                y += props.get("y").and_then(|v| v.as_f64()).unwrap_or(0.0);
                w = props.get("w").and_then(|v| v.as_f64()).unwrap_or(w);
                h = props.get("h").and_then(|v| v.as_f64()).unwrap_or(h);
                decal = props.get("d").and_then(|v| v.as_bool()).unwrap_or(decal);
                continue;
            }
            let label = item.as_str().expect("vial.json: a key label");
            if !decal {
                let mut rc = label.split(',').map(|s| s.trim().parse::<usize>());
                if let (Some(Ok(r)), Some(Ok(c))) = (rc.next(), rc.next()) {
                    if r < ROWS && c < COLS {
                        centers[r * COLS + c] = Some((x + w / 2.0, y + h / 2.0));
                    }
                }
            }
            x += w;
            (w, h, decal) = (1.0, 1.0, false);
        }
        y += 1.0;
    }
    let keys: Vec<(f64, f64)> = centers
        .iter()
        .enumerate()
        .map(|(i, c)| c.unwrap_or_else(|| panic!("vial.json has no key {},{}", i / COLS, i % COLS)))
        .collect();
    let min_x = keys.iter().map(|k| k.0).fold(f64::MAX, f64::min);
    let max_x = keys.iter().map(|k| k.0).fold(f64::MIN, f64::max);
    let min_y = keys.iter().map(|k| k.1).fold(f64::MAX, f64::min);
    let scale = 255.0 / (max_x - min_x);
    let mut src = String::from("/// 物理キーの位置（マトリクスの 行 × 6 ＋ 列の順、0〜255）。build.rs が vial.json から作る\n");
    src.push_str(&format!("pub const LED_POS: [(u8, u8); {}] = [\n", ROWS * COLS));
    for (kx, ky) in keys {
        let px = ((kx - min_x) * scale).round().clamp(0.0, 255.0) as u8;
        let py = ((ky - min_y) * scale).round().clamp(0.0, 255.0) as u8;
        src.push_str(&format!("    ({px}, {py}),\n"));
    }
    src.push_str("];\n");
    fs::write(path, src).unwrap();
}
