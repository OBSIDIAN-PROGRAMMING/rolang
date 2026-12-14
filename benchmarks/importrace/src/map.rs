use std::collections::HashMap;
fn main(){
  let mut keys: Vec<String> = Vec::with_capacity(300000);
  for i in 0..300000i64 { keys.push(format!("key{}", i)); }
  let mut m: HashMap<String,i64> = HashMap::with_capacity(300000);
  for (i,k) in keys.iter().enumerate() { m.insert(k.clone(), i as i64); }
  let mut s: i64 = 0;
  for k in &keys { s += m.get(k).copied().unwrap_or(-1); }
  println!("s={}", s);
}
