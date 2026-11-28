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
}
