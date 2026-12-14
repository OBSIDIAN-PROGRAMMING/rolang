package main
import "fmt"
var pins [64]int64
var analogv [64]int64
func led(p int, on bool){ if on { pins[p]=1 } else { pins[p]=0 } }
func analogRead(p int) int64 { return analogv[p] }
func main(){
  var s int64
  for i:=0;i<2000000;i++ {
    analogv[34]=3000
    led(2,true)
    s+=analogRead(34)
    led(2,false)
  }
  fmt.Printf("s=%d\n", s)
}
