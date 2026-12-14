fn main(){
  let argv: Vec<String> = std::env::args().collect();
  let mut target = "";
  let mut env = "staging";
  let mut force = false;
  if argv.len()>2 && argv[1]=="push" { target = &argv[2]; }
  let mut i = 3;
  while i < argv.len() {
    if argv[i]=="--force" { force=true; }
    else if argv[i]=="--env" && i+1<argv.len() { i+=1; env=&argv[i]; }
    else if let Some(v)=argv[i].strip_prefix("--env=") { env=v; }
    i+=1;
  }
  println!("{} {} {}", target, env, force);
}
