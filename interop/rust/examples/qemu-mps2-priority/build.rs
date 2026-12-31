fn main() {
    // what a weight means depends on the strategy
    println!("cargo:rustc-check-cfg=cfg(preemption_threshold, weighted_share)");
    println!("cargo:rerun-if-env-changed=STK_STRATEGY");
    let strategy = std::env::var("STK_STRATEGY").unwrap_or_default();
    if strategy.starts_with("pt32") {
        println!("cargo:rustc-cfg=preemption_threshold");
    }
    if strategy == "swrr" {
        println!("cargo:rustc-cfg=weighted_share");
    }
    println!(
        "cargo:rustc-link-search={}",
        std::env::var("CARGO_MANIFEST_DIR").unwrap()
    );
    println!("cargo:rerun-if-changed=memory.x");
}
