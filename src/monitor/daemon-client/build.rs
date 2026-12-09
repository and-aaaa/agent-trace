// Generates the CON-daemon-api client (and, with the test-support feature,
// the server) from proto/ at build time. Uses the system protoc.
fn main() -> Result<(), Box<dyn std::error::Error>> {
    let proto_root = concat!(env!("CARGO_MANIFEST_DIR"), "/../../proto");
    let daemon_proto = format!("{proto_root}/agenttrace/v1/daemon.proto");
    println!("cargo:rerun-if-changed={daemon_proto}");
    let with_server = std::env::var_os("CARGO_FEATURE_TEST_SUPPORT").is_some();
    tonic_prost_build::configure()
        .build_server(with_server)
        .compile_protos(&[daemon_proto], &[proto_root.to_string()])?;
    Ok(())
}
