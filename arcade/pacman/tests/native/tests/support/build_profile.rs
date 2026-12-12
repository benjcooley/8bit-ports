//! Match the whole-program compiler's default for replayed images.
//! Explicit modes let the test targets compare exactly the same workloads.
use eightbit_c::{c99::ir::Program, profile::Profile};

pub fn select(source: &str, cpu: &str, program: &Program, optimized: bool) -> (bool, Profile) {
    let selected = match std::env::var("EIGHTBIT_PROFILE").as_deref() {
        Ok("0") => None,
        Ok("1") if optimized => Some(Profile::from_source(source, cpu, program).unwrap()),
        _ if optimized => Profile::discover(source, cpu, program).unwrap(),
        _ => None,
    };
    let outline = selected.is_some() || std::env::var("EIGHTBIT_OUTLINE").as_deref() == Ok("1");
    (outline, selected.unwrap_or_default())
}
