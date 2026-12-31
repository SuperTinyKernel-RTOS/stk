fn main() {
    // selects src/platform.rs in the shared self-test sources
    println!("cargo:rustc-check-cfg=cfg(discovery)");
    println!("cargo:rustc-cfg=discovery");
    println!(
        "cargo:rustc-link-search={}",
        std::env::var("CARGO_MANIFEST_DIR").unwrap()
    );
    println!("cargo:rerun-if-changed=memory.x");
}
