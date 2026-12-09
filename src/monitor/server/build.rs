// The SPA built by `dx` is embedded from AGENT_TRACE_DASHBOARD_DIST (set by
// the Makefile); without it, a placeholder page is embedded.
fn main() {
    println!("cargo:rerun-if-env-changed=AGENT_TRACE_DASHBOARD_DIST");
    if std::env::var_os("AGENT_TRACE_DASHBOARD_DIST").is_none() {
        let dir = concat!(env!("CARGO_MANIFEST_DIR"), "/placeholder");
        println!("cargo:rustc-env=AGENT_TRACE_DASHBOARD_DIST={dir}");
    }
}
