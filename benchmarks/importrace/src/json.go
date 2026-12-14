package main
import ( "encoding/json"; "fmt" )
func main(){
  arr:=make([]int64,200)
  for i:=range arr { arr[i]=int64(i*7%1000) }
  parts:=make([]string,0,30000)
  for i:=0;i<30000;i++ { b,_:=json.Marshal(arr); parts=append(parts,string(b)) }
  var t int64
  for _,p:=range parts { t+=int64(len(p)) }
  var data []int64
  json.Unmarshal([]byte(parts[123]), &data)
  fmt.Printf("t=%d v=%d\n", t, data[3])
}
