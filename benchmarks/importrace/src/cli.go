package main
import ( "fmt"; "os"; "strings" )
func main(){
  target:=""; env:="staging"; force:=false
  if len(os.Args)>2 && os.Args[1]=="push" { target=os.Args[2] }
  for i:=3;i<len(os.Args);i++ {
    if os.Args[i]=="--force" { force=true } else if os.Args[i]=="--env" && i+1<len(os.Args) { i++; env=os.Args[i] } else if strings.HasPrefix(os.Args[i],"--env=") { env=os.Args[i][6:] }
  }
  fmt.Printf("%s %s %v\n", target, env, force)
}
