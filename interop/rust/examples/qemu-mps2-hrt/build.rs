fn main() {
    // the schedulability analysis exists for the monotonic strategies only
    println!("cargo:rustc-check-cfg=cfg(monotonic)");
    println!("cargo:rerun-if-env-changed=STK_STRATEGY");
    let strategy = std::env::var("STK_STRATEGY").unwrap_or_default();
    if matches!(strategy.as_str(), "rm" | "dm") {
        println!("cargo:rustc-cfg=monotonic");
    }
    println!(
        "cargo:rustc-link-search={}",
        std::env::var("CARGO_MANIFEST_DIR").unwrap()
    );
    println!("cargo:rerun-if-changed=memory.x");
}
