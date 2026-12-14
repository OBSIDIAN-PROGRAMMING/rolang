use std::process::Command;
fn main(){
  let mut s: i64 = 0;
  for _ in 0..500 {
    let st = Command::new("/bin/true").status().unwrap();
    s += st.code().unwrap_or(0) as i64;
  }
  println!("s={}", s);
}
