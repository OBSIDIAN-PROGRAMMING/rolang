use std::process::Command;
fn main() {
    let out = Command::new("nmap").args(["-p", "22,80,443", "--open", "-T4", "127.0.0.1"]).output().unwrap();
    let s = String::from_utf8_lossy(&out.stdout);
    println!("p22={} p80={} p443={} len={}",
        s.contains("22/tcp"), s.contains("80/tcp"), s.contains("443/tcp"), !s.is_empty());
}
