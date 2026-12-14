fn main(){
  let dir = std::env::args().nth(1).unwrap();
  let mut names: Vec<String> = Vec::new();
  for e in std::fs::read_dir(&dir).unwrap() {
    let e = e.unwrap();
    names.push(e.file_name().to_string_lossy().into_owned());
  }
  let mut t: i64 = 0;
  for _rep in 0..8 {
  for n in &names {
    let data = std::fs::read(format!("{}/{}", dir, n)).unwrap_or_default();
    t += data.len() as i64;
  }
  }
  println!("t={} n={}", t, names.len());
}
