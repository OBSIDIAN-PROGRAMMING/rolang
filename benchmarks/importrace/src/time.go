package main
import ( "fmt"; "time" )
func main(){
  parts:=make([]string,0,800000)
  ts:=time.Unix(1700000000,0).UTC()
  for i:=0;i<800000;i++ { parts=append(parts, ts.Format("2006-01-02 15:04:05")) }
  t:=0
  for _,p:=range parts { t+=len(p) }
  fmt.Printf("t=%d\n", t)
}
