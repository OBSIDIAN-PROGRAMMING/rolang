// Equivalent digit-run search ("[0-9]+") over std only: walk the text
// collecting maximal ASCII digit runs, mirroring regex_find semantics.
fn main(){
  let mut text = String::new();
  for _ in 0..150 { text.push_str("abc123def456ghi789jkl012"); }
  let bytes = text.as_bytes();
  let mut total: i64 = 0; let mut lens: i64 = 0;
  for _ in 0..3000 {
    let mut i = 0;
    while i < bytes.len() {
      if bytes[i].is_ascii_digit() {
        let start = i;
        while i < bytes.len() && bytes[i].is_ascii_digit() { i += 1; }
        total += 1; lens += (i-start) as i64;
      } else { i += 1; }
    }
  }
  println!("total={} lens={}", total, lens);
}
