//! Builds the STK core, the port of the target architecture and the C++ glue of the Rust interface.
use std::{env, fmt::Write as _, fs, path::PathBuf};

fn var(name: &str) -> Option<String> {
    println!("cargo:rerun-if-env-changed={name}");
    env::var(name).ok().filter(|v| !v.is_empty())
}

fn feature(name: &str) -> bool {
    let name = name.to_uppercase().replace('-', "_");
    env::var_os(format!("CARGO_FEATURE_{name}")).is_some()
}

/// Splits a list of directories. `;` works on every host, so that one `.cargo/config.toml` can serve all of
/// them; without it the list is in the syntax of the host's `PATH`.
fn split_list(list: &str) -> Vec<PathBuf> {
    let dirs: Vec<PathBuf> = if list.contains(';') {
        list.split(';').map(PathBuf::from).collect()
    } else {
        env::split_paths(list).collect()
    };
    dirs.into_iter()
        .filter(|d| !d.as_os_str().is_empty())
        .collect()
}

fn strategy(name: &str) -> &'static str {
    match name {
        "rr" => "stk::sched::SwitchStrategyRR",
        "swrr" => "stk::sched::SwitchStrategySWRR",
        "fp32" => "stk::sched::SwitchStrategyFP32",
        "fp64" => "stk::sched::SwitchStrategyFP64",
        "rm" => "stk::sched::SwitchStrategyRM",
        "dm" => "stk::sched::SwitchStrategyDM",
        "edf" => "stk::sched::SwitchStrategyEDF",
        "pt32" => "stk::sched::SwitchStrategyPT32",
        "pt32_ts" => "stk::sched::SwitchStrategyPT32_TS",
        _ => panic!(
            "STK_STRATEGY={name}: expected rr, swrr, fp32, fp64, rm, dm, edf, pt32 or pt32_ts"
        ),
    }
}

fn main() {
    let here = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    let root = var("STK_ROOT")
        .map(PathBuf::from)
        .unwrap_or_else(|| here.join("../.."));
    let arch = env::var("CARGO_CFG_TARGET_ARCH").unwrap();
    let os = env::var("CARGO_CFG_TARGET_OS").unwrap();

    let port = match (arch.as_str(), os.as_str()) {
        ("arm", "none") => "arm/cortex-m",
        ("riscv32" | "riscv64", "none") => "risc-v",
        ("x86" | "x86_64", "windows") => "x86/win32",
        _ => panic!(
            "STK has no port for {arch}-{os}: build with --target (Cortex-M, RISC-V or Windows)"
        ),
    };

    assert!(
        !feature("mpu") || port == "arm/cortex-m",
        "the mpu features support Arm Cortex-M only"
    );
    println!("cargo:rustc-check-cfg=cfg(stk_armv8m)");

    let mut startup = String::new();
    if port == "arm/cortex-m" {
        // optional linker fragment for firmware based on cortex-m-rt
        let mut script = fs::read_to_string(here.join("stk-cortex-m-rt.x")).unwrap();
        if feature("external-tick") {
            // there is no STK SysTick handler, the vector belongs to the application
            script = script
                .replace("SysTick = SysTick_Handler;\n", "")
                .replace("SysTick_Handler ", "");
        }
        startup = script;
        println!("cargo:rustc-link-search={}", out.display());
        for name in ["stk-cortex-m-rt.x", "stk-mpu.x"] {
            println!("cargo:rerun-if-changed={}", here.join(name).display());
        }
        if feature("mpu") {
            fs::copy(here.join("stk-mpu.x"), out.join("stk-mpu.x")).unwrap();
        }
    }

    let config_dir =
        var("STK_CONFIG_DIR").expect("STK_CONFIG_DIR must name the directory of your stk_config.h");
    let max_tasks = var("STK_MAX_TASKS").unwrap_or_else(|| "8".into());
    let strategy_name = var("STK_STRATEGY").unwrap_or_else(|| "rr".into());
    assert!(
        !feature("timeslice") || strategy_name == "pt32_ts",
        "the timeslice feature requires STK_STRATEGY=pt32_ts"
    );
    let strategy = strategy(&strategy_name);
    // combinations which STK rejects at compile or at run time
    let deadline_driven = matches!(strategy_name.as_str(), "rm" | "dm" | "edf");
    if feature("hrt") {
        assert!(
            deadline_driven || strategy_name == "rr",
            "the hrt feature does not work with weighted strategies, use STK_STRATEGY=rr, rm, dm or edf"
        );
        assert!(
            !feature("tickless") && !feature("timeslice"),
            "the hrt feature does not work with tickless or timeslice"
        );
    } else {
        assert!(
            !deadline_driven,
            "STK_STRATEGY={strategy_name} needs the hrt feature"
        );
    }
    let schedulability = feature("hrt") && matches!(strategy_name.as_str(), "rm" | "dm");
    println!("cargo:rustc-check-cfg=cfg(stk_schedulability)");
    if schedulability {
        println!("cargo:rustc-cfg=stk_schedulability");
    }
    // which parts of the API the strategy supports
    println!("cargo:rustc-check-cfg=cfg(stk_weight_api, stk_preemption_threshold)");
    if matches!(
        strategy_name.as_str(),
        "swrr" | "fp32" | "fp64" | "pt32" | "pt32_ts"
    ) {
        println!("cargo:rustc-cfg=stk_weight_api");
    }
    if matches!(strategy_name.as_str(), "pt32" | "pt32_ts") {
        println!("cargo:rustc-cfg=stk_preemption_threshold");
    }

    let mut mode = vec![if feature("dynamic") {
        "stk::KERNEL_DYNAMIC"
    } else {
        "stk::KERNEL_STATIC"
    }];
    for (name, flag) in [
        ("hrt", "stk::KERNEL_HRT"),
        ("sync", "stk::KERNEL_SYNC"),
        ("tickless", "stk::KERNEL_TICKLESS"),
        ("timeslice", "stk::KERNEL_TIMESLICE"),
        ("telemetry", "stk::KERNEL_TELEMETRY"),
    ] {
        if feature(name) {
            mode.push(flag);
        }
    }

    let configure = |b: &mut cc::Build| {
        b.cpp(true)
            .cpp_link_stdlib(None)
            .std("c++11")
            .include(&config_dir)
            .include(root.join("stk/include"))
            .flag("-fno-exceptions")
            .flag("-fno-rtti")
            .flag("-fno-threadsafe-statics")
            .flag("-fno-use-cxa-atexit")
            .flag("-ffunction-sections")
            .flag("-fdata-sections")
            .define(
                "STK_RS_MODE",
                Some(format!("({})", mode.join("|")).as_str()),
            )
            .define("STK_RS_STRATEGY", Some(strategy))
            .define("STK_RS_MAX_TASKS", Some(max_tasks.as_str()))
            .define(
                "STK_RS_HAS_SYNC",
                Some(if feature("sync") { "1" } else { "0" }),
            );
        b.define(
            "STK_RS_SCHEDULABILITY",
            Some(if schedulability { "1" } else { "0" }),
        );
        b.define(
            "STK_RS_HAS_TLS",
            Some(if feature("tls") { "1" } else { "0" }),
        );
        if feature("tls") {
            b.define("STK_TLS", Some("1"));
        }
        for (name, define) in [
            ("tickless", "STK_RS_TICKLESS"),
            ("external-tick", "STK_RS_EXTERNAL_TICK"),
        ] {
            b.define(define, Some(if feature(name) { "1" } else { "0" }));
        }
        if feature("external-tick") {
            b.define("STK_EXTERNAL_TICK", Some("1"));
        }
        for (name, rs, stk) in [
            ("mpu", "STK_RS_MPU", "STK_MPU"),
            (
                "mpu-stack-guard",
                "STK_RS_MPU_STACK_GUARD",
                "STK_MPU_STACK_GUARD",
            ),
        ] {
            b.define(rs, Some(if feature(name) { "1" } else { "0" }));
            if feature(name) {
                b.define(stk, Some("1"));
            }
        }
        if let Some(paths) = var("STK_INCLUDE_DIRS") {
            for p in split_list(&paths) {
                b.include(p);
            }
        }
        // STK_ASSERT is a Rust panic in every profile: the soundness of the safe API relies on these checks
        b.define("_STK_ASSERT_REDIRECT", None)
            .define("STK_ASSERT_HANDLER", Some("stk_rs_assert_handler"));
    };

    // Sizes of the C++ objects which Rust allocates: compile to assembly and read the constants back.
    let mut probe = cc::Build::new();
    configure(&mut probe);
    probe.file(here.join("cpp/stk_rs_layout.cpp"));
    let mut cmd = probe.get_compiler().to_command();
    let asm = out.join("stk_rs_layout.s");
    cmd.arg("-fno-lto")
        .arg("-S")
        .arg(here.join("cpp/stk_rs_layout.cpp"))
        .arg("-o")
        .arg(&asm);
    assert!(
        cmd.status()
            .expect("failed to run the C++ compiler")
            .success(),
        "STK layout probe failed"
    );

    let mut layout = String::new();
    for line in fs::read_to_string(&asm).unwrap().lines() {
        if let Some(rest) = line
            .trim()
            .strip_prefix(".ascii")
            .and_then(|l| l.trim().strip_prefix("\"->"))
        {
            let rest = rest.trim_end_matches('"');
            let mut it = rest.split_whitespace();
            let (name, value) = (it.next().unwrap(), it.next().unwrap());
            let value: usize = value.trim_start_matches(['#', '$']).parse().unwrap();
            writeln!(layout, "pub const {name}: usize = {value};").unwrap();
        }
    }
    if layout.contains("MPU_ARMV8M: usize = 1;") {
        println!("cargo:rustc-cfg=stk_armv8m");
    }
    if port == "arm/cortex-m" {
        // the MemManage handler of STK exists only if stk_config.h asks for it
        if layout.contains("MPU_MEMMANAGE: usize = 1;") {
            startup.push_str("EXTERN(MemManage_Handler);\nMemoryManagement = MemManage_Handler;\n");
        }
        fs::write(out.join("stk-cortex-m-rt.x"), startup).unwrap();
    }
    if let Some(align) = layout
        .lines()
        .find_map(|l| l.strip_prefix("pub const TIMER_HOST_ALIGN: usize = "))
    {
        let align: usize = align.trim_end_matches(';').parse().unwrap();
        writeln!(
            layout,
            "#[repr(align({align}))]\npub struct TimerHostAlign;"
        )
        .unwrap();
    }
    fs::write(out.join("layout.rs"), layout).unwrap();

    let mut build = cc::Build::new();
    configure(&mut build);
    for dir in [root.join("stk/src"), root.join("stk/src/arch").join(port)] {
        for entry in fs::read_dir(&dir).unwrap_or_else(|e| panic!("{}: {e}", dir.display())) {
            let path = entry.unwrap().path();
            if path.extension().is_some_and(|e| e == "cpp") {
                build.file(path);
            }
        }
    }
    build
        .file(here.join("cpp/stk_rs.cpp"))
        .compile("stk_rs_cpp");

    for path in [
        here.join("cpp"),
        root.join("stk/include"),
        root.join("stk/src"),
        PathBuf::from(&config_dir),
    ] {
        println!("cargo:rerun-if-changed={}", path.display());
    }
}
