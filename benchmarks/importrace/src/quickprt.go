package main
import "fmt"
func main(){
  parts:=make([]string,0,300000)
  for i:=0;i<300000;i++ { parts=append(parts, fmt.Sprintf("%08d|%x|%.2f|%d", i, i, float64(i)*0.5, i)) }
  t:=0
  for _,p:=range parts { t+=len(p) }
  fmt.Printf("t=%d\n", t)
}
