// Export the symbols NVIDIA Optimus / AMD PowerXpress read to pick the dedicated GPU on hybrid laptops.
fn main() {
    println!("cargo:rustc-link-arg-bins=/EXPORT:NvOptimusEnablement,DATA");
    println!("cargo:rustc-link-arg-bins=/EXPORT:AmdPowerXpressRequestHighPerformance,DATA");
}
