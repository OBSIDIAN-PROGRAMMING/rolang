package main
import ( "fmt"; "os/exec" )
func main(){
  var s int64
  for i:=0;i<500;i++ { err:=exec.Command("/bin/true").Run(); if err==nil { s+=0 } }
  fmt.Printf("s=%d\n", s)
}
