package main
import "fmt"
func main(){
  keys:=make([]string,0,300000)
  for i:=0;i<300000;i++ { keys=append(keys, fmt.Sprintf("key%d", i)) }
  m:=make(map[string]int64, 300000)
  for i,k:=range keys { m[k]=int64(i) }
  var s int64
  for _,k:=range keys { s+=m[k] }
  fmt.Printf("s=%d\n", s)
}
